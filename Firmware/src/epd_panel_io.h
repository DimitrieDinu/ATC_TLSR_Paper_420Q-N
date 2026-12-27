#pragma once
#include <stdint.h>

/* Portable panel I/O abstraction: no ATC, BLE, LUT or Telink SDK dependency.
 * A panel profile owns its own command sequence and may use either SPI backend.
 * No 437Q waveforms or timings are assumed.
 */
typedef struct {
    void *context;
    void (*power_low_or_float)(void *context, uint8_t enable);
    void (*reset)(void *context, uint8_t high);
    uint8_t (*ready)(void *context);
    void (*cs)(void *context, uint8_t high);
    void (*dc)(void *context, uint8_t high);
    uint8_t (*write)(void *context, uint8_t byte);
    uint8_t (*read)(void *context, uint8_t *value);
    void (*delay_ms)(void *context, uint16_t ms);
} epd_panel_io_t;

/* Telink 8258, one-shot hardware SPI: PB6 shared SDA, PD7 SCK, PD2 GPIO CS,
 * PB7 GPIO D/C. Factory divider 2, MODE0. Not invoked automatically.
 * These return 0 on success; 0x20 on SPI timeout/error.
 * Calls require GPIO ownership held by the diagnostic engine (0x21).
 */
/* Factory mode-1 pre-RESET peripheral init; keeps SPI configured while idle.
 * The script owner must clean up on completion/timeout/disconnect. */
void epd_panel_hwspi_init_session(void);
void epd_panel_hwspi_end_session(void);

uint8_t epd_panel_hwspi_write_frame(uint8_t dc, const uint8_t *data, uint8_t len);
uint8_t epd_panel_hwspi_read_frame(uint8_t command, uint8_t len,
                                    uint8_t split_cs, uint8_t *out);
