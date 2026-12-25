#include <stdint.h>
#include "tl_common.h"
#include "main.h"
#include "drivers.h"
#include "vendor/common/user_config.h"
#include "app_config.h"
#include "drivers/8258/gpio_8258.h"
#include "stack/ble/ble.h"
#include "vendor/common/blt_common.h"
#include "ota.h"

#include "ble.h"
#include "cmd_parser.h"
#include "epd_diag.h"
#include "epd_script.h"
#include "flash.h"
#include "gpio_diag.h"

RAM uint8_t ble_connected = 0;
RAM uint8_t ota_started = 0;
void ble_diag_reset(void);
extern int diag_notifications_enabled(void);
extern void diag_reset_subscription(void);
extern uint8_t my_tempVal[2];
extern uint8_t my_batVal[1];

RAM uint8_t blt_rxfifo_b[64 * 8] = {0};
RAM my_fifo_t blt_rxfifo = {
	64,
	8,
	0,
	0,
	blt_rxfifo_b,
};

RAM uint8_t blt_txfifo_b[40 * 16] = {0};
RAM my_fifo_t blt_txfifo = {
	40,
	16,
	0,
	0,
	blt_txfifo_b,
};

RAM uint8_t ble_name[] = {12, 0x09, '4', '2', '0', 'Q', '_', '0', '0', '0', '0', '0', '0'};

RAM uint8_t advertising_data[] = {
	/*Description*/ 16, 0x16, 0x1a, 0x18,
	/*MAC*/ 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	/*Temp*/ 0xaa, 0xaa,
	/*Humi*/ 0xbb,
	/*BatL*/ 0xcc,
	/*BatM*/ 0xdd, 0xdd,
	/*Counter*/ 0x00};

RAM uint8_t mac_public[6];

_attribute_ram_code_ void app_switch_to_indirect_adv(uint8_t e, uint8_t *p, int n)
{
	bls_ll_setAdvParam(ADVERTISING_INTERVAL, ADVERTISING_INTERVAL + 50, ADV_TYPE_CONNECTABLE_UNDIRECTED, OWN_ADDRESS_PUBLIC, 0, NULL, BLT_ENABLE_ADV_ALL, ADV_FP_NONE);
	bls_ll_setAdvEnable(1);
}

_attribute_ram_code_ void ble_disconnect_callback(uint8_t e, uint8_t *p, int n)
{
	ble_connected = 0;
	ota_started = 0;
	epd_script_on_disconnect();
	epd_diag_on_disconnect();
	ble_diag_reset();
	diag_reset_subscription();
	bls_ll_setAdvEnable(1);
}

_attribute_ram_code_ void user_set_rf_power(uint8_t e, uint8_t *p, int n)
{
	rf_set_power_level_index(RF_POWER_P3p01dBm);
}

_attribute_ram_code_ void ble_connect_callback(uint8_t e, uint8_t *p, int n)
{
	ble_connected = 1;
	ota_started = 0;
	ble_set_connection_speed(200);
	// UART is not initialized in the BLE-only build.
}

_attribute_ram_code_ void ble_set_connection_speed(uint16_t speed)
{
	bls_l2cap_requestConnParamUpdate(speed, speed + 2, 0, 2000);
}

_attribute_ram_code_ int otaWritePre(void *p)
{
	if (ota_started == 0)
	{
		ota_started = 1;
		ble_set_connection_speed(6);
	}
	return custom_otaWrite(p);
}

_attribute_ram_code_ int RxTxWrite(void *p)
{
	cmd_parser(p);
	return 0;
}

_attribute_ram_code_ void blt_pm_proc(void)
{
	bls_pm_setSuspendMask(SUSPEND_DISABLE);
}

void init_ble(void)
{
	////////////////// BLE stack initialization ////////////////////////////////////
	uint8_t mac_random_static[6];
	blc_initMacAddress(CFG_ADR_MAC, mac_public, mac_random_static);

	// Set the BLE Name to the last three MACs the first ones are always the same
	const char *hex_ascii = {"0123456789ABCDEF"};
	ble_name[7] = hex_ascii[mac_public[2] >> 4];
	ble_name[8] = hex_ascii[mac_public[2] & 0x0f];
	ble_name[9] = hex_ascii[mac_public[1] >> 4];
	ble_name[10] = hex_ascii[mac_public[1] & 0x0f];
	ble_name[11] = hex_ascii[mac_public[0] >> 4];
	ble_name[12] = hex_ascii[mac_public[0] & 0x0f];

	advertising_data[4] = mac_public[5];
	advertising_data[5] = mac_public[4];
	advertising_data[6] = mac_public[3];
	advertising_data[7] = mac_public[2];
	advertising_data[8] = mac_public[1];
	advertising_data[9] = mac_public[0];

	////// Controller Initialization  //////////
	blc_ll_initBasicMCU();					   // must
	blc_ll_initStandby_module(mac_public);	   // must
	blc_ll_initAdvertising_module(mac_public); // adv module: 		 must for BLE slave,
	blc_ll_initConnection_module();			   // connection module  must for BLE slave/master
	blc_ll_initSlaveRole_module();			   // slave module: 	 must for BLE slave,
	blc_ll_initPowerManagement_module();	   // pm module:      	 optional

	////// Host Initialization  //////////
	blc_gap_peripheral_init();
	extern void my_att_init();
	my_att_init(); // gatt initialization
	blc_l2cap_register_handler(blc_l2cap_packet_receive);
	blc_smp_setSecurityLevel(No_Security);

	///////////////////// USER application initialization ///////////////////
	bls_ll_setScanRspData((uint8_t *)ble_name, sizeof(ble_name));
	static const uint8_t diag_adv_flags[] = {2, 0x01, 0x06};
	bls_ll_setAdvData((uint8_t *)diag_adv_flags, sizeof(diag_adv_flags));
	bls_ll_setAdvParam(ADVERTISING_INTERVAL, ADVERTISING_INTERVAL + 50, ADV_TYPE_CONNECTABLE_UNDIRECTED, OWN_ADDRESS_PUBLIC, 0, NULL, BLT_ENABLE_ADV_ALL, ADV_FP_NONE);
	bls_ll_setAdvEnable(1);
	user_set_rf_power(0, 0, 0);
	bls_app_registerEventCallback(BLT_EV_FLAG_SUSPEND_EXIT, &user_set_rf_power);
	bls_app_registerEventCallback(BLT_EV_FLAG_CONNECT, &ble_connect_callback);
	bls_app_registerEventCallback(BLT_EV_FLAG_TERMINATE, &ble_disconnect_callback);

	///////////////////// Power Management initialization///////////////////
	blc_ll_initPowerManagement_module();
	bls_pm_setSuspendMask(SUSPEND_DISABLE);
	blc_pm_setDeepsleepRetentionThreshold(95, 95);
	blc_pm_setDeepsleepRetentionEarlyWakeupTiming(240);
	blc_pm_setDeepsleepRetentionType(DEEPSLEEP_MODE_RET_SRAM_LOW32K);
	blc_att_setRxMtuSize(250);
}

_attribute_ram_code_ bool ble_get_connected(void)
{
	return ble_connected;
}

_attribute_ram_code_ bool ble_get_ota_started(void)
{
	return ota_started;
}

_attribute_ram_code_ void set_adv_data(int16_t temp, uint8_t battery_level, uint16_t battery_mv)
{
	advertising_data[10] = temp >> 8;
	advertising_data[11] = temp & 0xff;

	advertising_data[13] = battery_level;

	advertising_data[14] = battery_mv >> 8;
	advertising_data[15] = battery_mv & 0xff;

	advertising_data[16]++;

	bls_ll_setAdvData((uint8_t *)advertising_data, sizeof(advertising_data));
}

_attribute_ram_code_ void ble_send_temp(int16_t temp)
{
	my_tempVal[0] = temp & 0xFF;
	my_tempVal[1] = temp >> 8;
	bls_att_pushNotifyData(TEMP_LEVEL_INPUT_DP_H, my_tempVal, 2);
}

_attribute_ram_code_ void ble_send_battery(uint8_t value)
{
	my_batVal[0] = value;
	bls_att_pushNotifyData(BATT_LEVEL_INPUT_DP_H, (uint8_t *)my_batVal, 1);
}

/*
 * Diagnostic transport, revision 4 (BLE + GPIO + Phase 2 SPI + Phase 3 TX).
 * Write 0x01 to RxTx (UUID 0x1f1f) -> notification [0x81, 'P','O','N','G'].
 * Write [0x02, bytes...] (up to 18 bytes) -> [0x82, same bytes...].
 * Write [0x10..0x13, ...] -> GPIO diagnostic response or [0xff, error_code].
 * Write [0x20..0x26, ...] -> Phase 2 EPD/SPI response or [0xff, error_code].
 * Write [0x30..0x36, ...] -> Phase 3 SPI transaction response or [0xff, error_code].
 * Invalid commands -> [0xff, error_code]. Responses require CCC notifications enabled.
 * One pending response at a time; async SPI jobs never overwrite diag_response.
 */
RAM uint8_t diag_response[20];
RAM uint8_t diag_response_len = 0;

_attribute_ram_code_ int diag_command_write(void *p)
{
    rf_packet_att_write_t *req = (rf_packet_att_write_t *)p;
    if (req->l2capLen < 4 || diag_response_len != 0) {
        return 0;
    }

    uint16_t len = req->l2capLen - 3;
    const uint8_t *data = &req->value;
    if (data[0] == 0x01 && len == 1) {
        diag_response[0] = 0x81;
        diag_response[1] = 'P';
        diag_response[2] = 'O';
        diag_response[3] = 'N';
        diag_response[4] = 'G';
        diag_response_len = 5;
    } else if (data[0] == 0x02 && len <= 19) {
        diag_response[0] = 0x82;
        for (uint16_t i = 1; i < len; ++i) {
            diag_response[i] = data[i];
        }
        diag_response_len = (uint8_t)len;
    } else if (gpio_diag_is_command(data[0])) {
        diag_response_len = gpio_diag_handle_command(
            data, len, diag_response, (uint8_t)sizeof(diag_response));
    } else if (epd_diag_is_command(data[0])) {
        diag_response_len = epd_diag_handle_command(
            data, len, diag_response, (uint8_t)sizeof(diag_response));
    } else if (epd_script_is_command(data[0])) {
        diag_response_len = epd_script_handle_command(
            data, len, diag_response, (uint8_t)sizeof(diag_response));
    } else {
        diag_response[0] = 0xff;
        diag_response[1] = GPIO_DIAG_ERR_UNKNOWN_CMD;
        diag_response_len = 2;
    }
    return 0;
}

void ble_diag_process(void)
{
    if (diag_response_len && ble_connected && diag_notifications_enabled()) {
        if (bls_att_pushNotifyData(RxTx_CMD_OUT_DP_H, diag_response, diag_response_len) == 0) {
            diag_response_len = 0;
        }
    }
}

void ble_diag_reset(void) { diag_response_len = 0; }
