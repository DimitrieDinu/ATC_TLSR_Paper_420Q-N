#include <stdint.h>
#include "tl_common.h"
#include "app.h"
#include "drivers.h"
#include "stack/ble/ble.h"
#include "ble.h"
#include "epd_diag.h"
#include "epd_script.h"
#include "gpio_diag.h"
#include "led.h"

// BLE-only diagnostic build: no EPD, NFC, I2C, UART or settings-flash initialization.
_attribute_ram_code_ void user_init_normal(void)
{
    random_generator_init();
    init_led();
    gpio_diag_init();
    epd_diag_init();
    epd_script_init();
    init_ble();
}

_attribute_ram_code_ void user_init_deepRetn(void)
{
    blc_ll_initBasicMCU();
    rf_set_power_level_index(RF_POWER_P3p01dBm);
    blc_ll_recoverDeepRetention();
}

_attribute_ram_code_ void main_loop(void)
{
    // Service the BLE stack every iteration. Never block here.
    blt_sdk_main_loop();
    epd_diag_process();
    epd_script_process();
    ble_diag_process();
    led_status_process();
}
