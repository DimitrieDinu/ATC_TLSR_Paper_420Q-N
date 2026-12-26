#include "epd_panel_io.h"
#include "tl_common.h"
#include "drivers.h"
#include "drivers/8258/spi.h"
#include "drivers/8258/register.h"

/* Hardware SPI follows recovered factory startup: master divider 2, Mode 0,
 * pin group B6/B7/D2/D7, shared PB6 data. PB7 MUST immediately return
 * to GPIO D/C; SPI's normal PB7 MOSI is incompatible with this panel.
 *
 * One-shot operations restore GPIO bitbang configuration on every exit.
 * Never touches PB5, PA1 output-enable, PA7/SWire, or unknown rails.
 */
#define SPI_FAIL 0x20U
#define HW_TIMEOUT_TICKS (16U * 1000U * 10U) /* system timer is fixed 16 MHz: 10 ms */
#define HW_CS GPIO_PD2
#define HW_DC GPIO_PB7
#define HW_CLK GPIO_PD7
#define HW_SDA GPIO_PB6

static uint8_t hw_wait(void)
{
    uint32_t start = clock_time();
    while (reg_spi_ctrl & FLD_SPI_BUSY) {
        if ((uint32_t)(clock_time() - start) > HW_TIMEOUT_TICKS) {
            return SPI_FAIL;
        }
    }
    return 0U;
}

static uint8_t hw_session_active;

static void hw_begin(void)
{
    gpio_write(HW_CS, 1);
    gpio_write(HW_DC, 0);
    spi_master_init(2, SPI_MODE0);
    spi_master_gpio_set(SPI_GPIO_GROUP_B6B7D2D7);
    spi_set_share_mode_en();
    /* Restore D/C: SDK temporarily assigns PB7 as SPI SDO. */
    gpio_write(HW_DC, 0);
    gpio_set_func(HW_DC, AS_GPIO);
    gpio_set_input_en(HW_DC, 1);
    gpio_set_output_en(HW_DC, 1);
    gpio_write(HW_CS, 1);
    reg_spi_ctrl &= (uint8_t)~(FLD_SPI_DATA_OUT_DIS | FLD_SPI_RD);
}

static void hw_end(void)
{
    gpio_write(HW_CS, 1);
    reg_spi_ctrl &= (uint8_t)~(FLD_SPI_SHARE_MODE | FLD_SPI_DATA_OUT_DIS | FLD_SPI_RD);
    reg_spi_sp &= (uint8_t)~FLD_SPI_ENABLE;
    /* Restore the exact ownership mode expected by the existing SW-SPI HAL. */
    gpio_write(HW_CLK, 0);
    gpio_set_func(HW_CLK, AS_GPIO);
    gpio_set_input_en(HW_CLK, 1);
    gpio_set_output_en(HW_CLK, 1);
    gpio_write(HW_SDA, 0);
    gpio_set_func(HW_SDA, AS_GPIO);
    gpio_set_input_en(HW_SDA, 1);
    gpio_set_output_en(HW_SDA, 1);
    gpio_write(HW_DC, 0);
    gpio_set_func(HW_DC, AS_GPIO);
    gpio_set_input_en(HW_DC, 1);
    gpio_set_output_en(HW_DC, 1);
    /* spi_masterCSpin_select() disabled PD2 input buffer; restore SW-SPI ownership. */
    gpio_write(HW_CS, 1);
    gpio_set_func(HW_CS, AS_GPIO);
    gpio_set_input_en(HW_CS, 1);
    gpio_set_output_en(HW_CS, 1);
}

static uint8_t hw_write_byte(uint8_t byte)
{
    uint8_t status;
    reg_spi_ctrl &= (uint8_t)~(FLD_SPI_DATA_OUT_DIS | FLD_SPI_RD);
    reg_spi_data = byte;
    status = hw_wait();
    return status;
}

static uint8_t hw_read_byte(uint8_t *value)
{
    uint8_t status;
    /* After the transaction's one dummy read, each data-register read
     * clocks exactly one response byte (Telink SDK spi_read convention). */
    *value = reg_spi_data;
    status = hw_wait();
    return status;
}

void epd_panel_hwspi_init_session(void)
{
    if (hw_session_active) return;
    hw_begin();
    hw_session_active = 1U;
}

void epd_panel_hwspi_end_session(void)
{
    if (!hw_session_active) return;
    hw_end();
    hw_session_active = 0U;
}

uint8_t epd_panel_hwspi_write_frame(uint8_t dc, const uint8_t *data, uint8_t len)
{
    uint8_t i, status = 0U;
    if (dc > 1U || data == 0 || len == 0U || len > 17U) return SPI_FAIL;
    if (!hw_session_active) hw_begin();
    gpio_write(HW_DC, dc);
    gpio_write(HW_CS, 0);
    for (i = 0U; i < len; ++i) {
        status = hw_write_byte(data[i]);
        if (status) break;
    }
    /* Always deassert CS when idle, even during a persistent session. */
    gpio_write(HW_CS, 1);
    if (!hw_session_active) hw_end();
    return status;
}

uint8_t epd_panel_hwspi_read_frame(uint8_t command, uint8_t len,
                                    uint8_t split_cs, uint8_t *out)
{
    uint8_t i, status = 0U;
    if (out == 0 || len == 0U || len > 8U || split_cs > 1U) return SPI_FAIL;
    if (!hw_session_active) hw_begin();
    gpio_write(HW_DC, 0);
    gpio_write(HW_CS, 0);
    status = hw_write_byte(command);
    if (status == 0U) {
        if (split_cs) gpio_write(HW_CS, 1);
        gpio_write(HW_DC, 1);
        if (split_cs) gpio_write(HW_CS, 0);
        reg_spi_ctrl |= (FLD_SPI_DATA_OUT_DIS | FLD_SPI_RD);
        /* Prime the hardware receive pipeline once, not once per byte. */
        (void)reg_spi_data;
        status = hw_wait();
        if (status == 0U) {
            for (i = 0U; i < len; ++i) {
                status = hw_read_byte(&out[i]);
                if (status != 0U) break;
            }
        }
    }
    /* Always deassert CS and return SPI ctrl to idle write-ready state. */
    gpio_write(HW_CS, 1);
    reg_spi_ctrl &= (uint8_t)~(FLD_SPI_DATA_OUT_DIS | FLD_SPI_RD);
    if (!hw_session_active) hw_end();
    return status;
}
