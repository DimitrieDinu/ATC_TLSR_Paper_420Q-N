#pragma once

#include <stdint.h>

/* EPD/SPI diagnostic protocol versions */
#define EPD_DIAG_VERSION              0x01U
#define EPD_TX_VERSION                0x01U

/* Phase 2 bounded limits (20-byte ATT payload buffer) */
#define EPD_DIAG_MAX_DATA_LEN         17U  /* 20 - 3 header bytes (cmd, type, len) */
#define EPD_DIAG_MAX_READ_LEN         8U   /* Max bytes per 0x27 SPI readback request */
#define EPD_DIAG_READ_CS_CONTINUOUS    0U   /* Keep CS asserted across command/read */
#define EPD_DIAG_READ_CS_SPLIT         1U   /* Release CS after command, then read */
#define EPD_DIAG_MAX_BYTES_PER_TICK   4U   /* Max bytes clocked per main_loop() call */
#define EPD_DIAG_QUEUE_CAP            4U   /* Max queued CS-framed transactions */

/* Phase 3 staged transaction limits
 * RAM budget in retained SRAM: 256 B payload + 16 * 4 B segment table = 320 B
 * (~1% of TLSR8359/8258 32 KB retention SRAM). */
#define EPD_TX_BUF_CAP                256U
#define EPD_TX_MAX_SEGMENTS           16U
#define EPD_TX_MAX_APPEND             16U  /* 20 - 4 header bytes (cmd, tx_id, type, len) */
#define EPD_TX_STAGE_TIMEOUT_MS       60000U

/* Phase 3 transaction execution modes */
#define EPD_TX_MODE_PHYSICAL          0U
#define EPD_TX_MODE_DRY_RUN           1U

/* Phase 3 capability flags (appended byte 10 of B0 response) */
#define EPD_TX_CAP_DRY_RUN            0x01U

/* Software SPI timing limits (half-bit delay in microseconds, Mode 0 MSB-first) */
#define EPD_SPI_HALF_BIT_DEFAULT_US   5U
#define EPD_SPI_HALF_BIT_MIN_US       2U
#define EPD_SPI_HALF_BIT_MAX_US       50U

/* Capability flags */
#define EPD_DIAG_CAP_SW_SPI_MODE0_MSB 0x01U

/* Transfer types (D/C pin level) */
#define EPD_DIAG_TYPE_CMD             0U   /* D/C = LOW  */
#define EPD_DIAG_TYPE_DATA            1U   /* D/C = HIGH */

/* Phase 2 controller state */
#define EPD_DIAG_STATE_IDLE           0U
#define EPD_DIAG_STATE_ACQUIRED       1U
#define EPD_DIAG_STATE_BUSY           2U
#define EPD_DIAG_STATE_ERROR          3U

/* Phase 3 transaction state */
#define EPD_TX_STATE_IDLE             0U
#define EPD_TX_STATE_STAGING          1U
#define EPD_TX_STATE_ACCEPTED         2U
#define EPD_TX_STATE_EXECUTING        3U
#define EPD_TX_STATE_COMPLETED        4U
#define EPD_TX_STATE_ABORTED          5U
#define EPD_TX_STATE_ERROR            6U

/* Read-only LED activity hints exported by epd_diag / epd_script */
#define EPD_LED_ACTIVITY_NONE         0U
#define EPD_LED_ACTIVITY_EXEC_PHYS    1U
#define EPD_LED_ACTIVITY_EXEC_DRY     2U
#define EPD_LED_ACTIVITY_DONE_PHYS    3U
#define EPD_LED_ACTIVITY_DONE_DRY     4U
#define EPD_LED_ACTIVITY_ERROR        5U
#define EPD_LED_ACTIVITY_EXEC_SCR_PHYS 6U
#define EPD_LED_ACTIVITY_DONE_SCR     7U
#define EPD_LED_ACTIVITY_SCR_ERROR    8U
#define EPD_LED_ACTIVITY_DONE_SCR_READ 9U

/* Phase 2 request opcodes */
#define EPD_DIAG_CMD_CAPS             0x20U
#define EPD_DIAG_CMD_ACQUIRE          0x21U
#define EPD_DIAG_CMD_QUEUE_SPI        0x22U
#define EPD_DIAG_CMD_READ_BUSY        0x23U
#define EPD_DIAG_CMD_SET_RESET        0x24U
#define EPD_DIAG_CMD_RELEASE          0x25U
#define EPD_DIAG_CMD_STATUS           0x26U
#define EPD_DIAG_CMD_READ_SPI         0x27U
#define EPD_DIAG_CMD_POWER_PB5        0x28U
#define EPD_DIAG_CMD_HARDWARE_SPI     0x29U

/* Phase 5B PB5 power-control operations and diagnostic states */
#define EPD_DIAG_PB5_OP_FLOAT         0x00U
#define EPD_DIAG_PB5_OP_DRIVE_LOW     0x01U
#define EPD_DIAG_PB5_OP_QUERY         0x02U

#define EPD_DIAG_PB5_STATE_FLOATING   0x00U
#define EPD_DIAG_PB5_STATE_DRIVEN_LOW 0x01U
#define EPD_DIAG_PB5_STATE_UNKNOWN    0x02U

/* Phase 3 request opcodes */
#define EPD_TX_CMD_CAPS               0x30U
#define EPD_TX_CMD_BEGIN              0x31U
#define EPD_TX_CMD_APPEND             0x32U
#define EPD_TX_CMD_COMMIT             0x33U
#define EPD_TX_CMD_STATUS             0x34U
#define EPD_TX_CMD_ABORT              0x35U
#define EPD_TX_CMD_SET_TIMING         0x36U

/* Phase 2 response opcodes */
#define EPD_DIAG_RSP_CAPS             0xA0U
#define EPD_DIAG_RSP_ACQUIRE          0xA1U
#define EPD_DIAG_RSP_QUEUE_SPI        0xA2U
#define EPD_DIAG_RSP_READ_BUSY        0xA3U
#define EPD_DIAG_RSP_SET_RESET        0xA4U
#define EPD_DIAG_RSP_RELEASE          0xA5U
#define EPD_DIAG_RSP_STATUS           0xA6U
#define EPD_DIAG_RSP_READ_SPI         0xA7U
#define EPD_DIAG_RSP_POWER_PB5        0xA8U
#define EPD_DIAG_RSP_HARDWARE_SPI     0xA9U

/* Phase 3 response opcodes */
#define EPD_TX_RSP_CAPS               0xB0U
#define EPD_TX_RSP_BEGIN              0xB1U
#define EPD_TX_RSP_APPEND             0xB2U
#define EPD_TX_RSP_COMMIT             0xB3U
#define EPD_TX_RSP_STATUS             0xB4U
#define EPD_TX_RSP_ABORT              0xB5U
#define EPD_TX_RSP_SET_TIMING         0xB6U

#define EPD_DIAG_RSP_ERROR            0xFFU

/* Status / error codes (0x00..0x05 shared with gpio_diag.h) */
#define EPD_DIAG_OK                   0x00U
#define EPD_DIAG_ERR_INVALID_LEN      0x01U
#define EPD_DIAG_ERR_INVALID_PIN      0x02U
#define EPD_DIAG_ERR_FORBIDDEN        0x03U
#define EPD_DIAG_ERR_INVALID_PARAM    0x04U
#define EPD_DIAG_ERR_UNKNOWN_CMD      0x05U
#define EPD_DIAG_ERR_ALREADY_ACQ      0x06U
#define EPD_DIAG_ERR_NOT_ACQ          0x07U
#define EPD_DIAG_ERR_QUEUE_FULL       0x08U
#define EPD_DIAG_ERR_TX_ACTIVE        0x09U
#define EPD_DIAG_ERR_TX_BUSY          0x0AU
#define EPD_DIAG_ERR_TX_BAD_ID        0x0BU
#define EPD_DIAG_ERR_TX_OVERFLOW      0x0CU
#define EPD_DIAG_ERR_TX_BAD_STATE     0x0DU
#define EPD_DIAG_ERR_TX_ABORTED       0x0EU
#define EPD_DIAG_ERR_TX_TIMEOUT       0x0FU
#define EPD_DIAG_ERR_READ_FAILED      0x20U

typedef struct {
    uint8_t job_id;
    uint8_t type;
    uint8_t len;
    uint8_t data[EPD_DIAG_MAX_DATA_LEN];
} epd_diag_job_t;

typedef struct {
    uint8_t type;
    uint8_t len;
    uint16_t offset;
} epd_tx_seg_t;

typedef struct {
    /* Phase 2 state */
    uint8_t state;
    uint8_t next_job_id;
    uint8_t last_status;
    uint8_t completed_jobs;
    uint8_t queue_head;
    uint8_t queue_tail;
    uint8_t queue_count;
    uint8_t active_started;
    uint8_t active_offset;
    epd_diag_job_t queue[EPD_DIAG_QUEUE_CAP];

    /* Phase 3 transaction state */
    uint8_t tx_state;
    uint8_t tx_mode;
    uint8_t tx_id;
    uint8_t tx_next_id;
    uint8_t tx_last_status;
    uint8_t tx_seg_count;
    uint8_t tx_cur_seg;
    uint8_t tx_seg_offset;
    uint8_t spi_half_bit_us;
    uint16_t tx_total_bytes;
    uint16_t tx_done_bytes;
    uint32_t tx_last_tick;
    epd_tx_seg_t tx_segs[EPD_TX_MAX_SEGMENTS];
    uint8_t tx_buf[EPD_TX_BUF_CAP];

    /* Isolated dry-run simulation state (zero physical pin access) */
    uint8_t dry_cs;
    uint8_t dry_dc;
    uint8_t dry_clk;
    uint8_t dry_mosi;
    uint32_t dry_bytes;
    uint32_t dry_dc_changes;
    uint32_t dry_cs_low_edges;
    uint32_t dry_cs_high_edges;

    /* Read-only LED activity reporting */
    uint8_t led_event;
    uint8_t led_event_seq;

    /* Phase 5B diagnostic PB5 power-control driver state */
    uint8_t pb5_state;
} epd_diag_ctx_t;

/* Read-only MCU GPIO register snapshot for the 7 approved 420Q EPD signals.
 * Pin index / bitmask order:
 *   bit 0: PA1 (BUSY)   bit 1: PD4 (RESET)  bit 2: PB5 (POWER)
 *   bit 3: PD2 (CS)     bit 4: PB7 (D/C)    bit 5: PB6 (SDA)
 *   bit 6: PD7 (SCK)    bit 7: reserved (must be 0; PA7/SWire never accessed)
 * All values are MCU register observations, NOT physical PCB voltages. */
#define EPD_REG_PIN_COUNT       7U
#define EPD_REG_PIN_MASK_ALL    0x7FU

#define EPD_REG_VALID_IN        0x01U
#define EPD_REG_VALID_OUT       0x02U
#define EPD_REG_VALID_OEN       0x04U
#define EPD_REG_VALID_IE        0x08U
#define EPD_REG_VALID_FUNC_MUX  0x10U
#define EPD_REG_VALID_PULL      0x20U
#define EPD_REG_VALID_SPI_MUX   0x40U
#define EPD_REG_VALID_SIMULATED 0x80U

typedef struct {
    uint8_t pin_mask;
    uint8_t in_mask;      /* Raw reg_gpio_in bit per pin */
    uint8_t out_mask;     /* Raw reg_gpio_out latch bit per pin */
    uint8_t oen_mask;     /* Raw reg_gpio_oen bit: 0=output enabled, 1=disabled */
    uint8_t ie_mask;      /* Raw IE bit: 1=input enabled (analog 0xBD for PB5..7) */
    uint8_t func_mask;    /* Raw reg_gpio_func bit: 1=AS_GPIO, 0=alt function */
    uint16_t mux_packed;  /* 2 bits/pin (bits 2*i+1:2*i) from 0x5A8..0x5AF */
    uint16_t pull_packed; /* 2 bits/pin (bits 2*i+1:2*i) from analog 0x0E..0x15 */
    uint8_t spi_mux;      /* bit0:0x0A[7], 1:0x09[5], 2:0x5B6[6], 3:0x5B6[7],
                           * bit4:0x5B7[2], 5:0x5B7[3], 6:0x5B7[6], 7:0x5B7[7] */
    uint8_t flags;        /* EPD_REG_VALID_* bits */
} epd_panel_reg_snapshot_t;

/* Hardware abstraction for software SPI + control lines (enables host tests). */
typedef struct {
    void (*acquire_pins_safe)(void);
    void (*release_pins_safe)(void);
    void (*set_cs)(uint8_t level);
    void (*set_dc)(uint8_t level);
    void (*set_clk)(uint8_t level);
    void (*set_mosi)(uint8_t level);
    void (*set_reset)(uint8_t level);
    uint8_t (*read_busy)(void);
    void (*delay_half_bit)(void);
    void (*delay_half_bit_us)(uint8_t us);
    uint32_t (*get_tick)(void);
    uint32_t ticks_per_ms;
    /* Phase 5A: bidirectional MOSI/SDA (PB6) hooks for software SPI readback. */
    void (*set_mosi_input)(void);
    void (*set_mosi_output)(uint8_t level);
    uint8_t (*read_mosi)(void);
    /* Phase 5B: opt-in PB5 EPD power-control hooks (never driven HIGH). */
    void (*set_pb5_floating)(void);
    void (*set_pb5_output_low)(void);
    /* Optional one-shot hardware-SPI backend; null in pure host fixtures. */
    uint8_t (*hw_spi_write)(uint8_t dc, const uint8_t *bytes, uint8_t count);
    uint8_t (*hw_spi_read)(uint8_t command, uint8_t count, uint8_t split_cs, uint8_t *out);
    /* Read-only 420Q panel pin levels, bit order: PA1 BUSY, PD4 RESET,
     * PB5 PWR, PD2 CS, PB7 DC, PB6 SDA, PD7 SCK. Never samples PA7. */
    uint8_t (*read_panel_pin_mask)(void);
    /* Explicit factory mode-1 hardware setup before RESET; script-controlled. */
    void (*factory_spi_init)(void);
    void (*factory_spi_release)(void);
    /* Read-only register-level telemetry for approved EPD signals; never writes. */
    void (*read_panel_pin_regs)(uint8_t pin_mask, epd_panel_reg_snapshot_t *out);
} epd_diag_hal_t;

/* Returns 1 if opcode is in 0x20..0x28 or 0x30..0x36. */
uint8_t epd_diag_is_command(uint8_t opcode);

/* Pure protocol + queue + transaction + software SPI engine (host-testable). */
void epd_diag_ctx_init(epd_diag_ctx_t *ctx);
uint8_t epd_diag_ctx_is_acquired(const epd_diag_ctx_t *ctx);
uint8_t epd_diag_ctx_tx_is_active(const epd_diag_ctx_t *ctx);
uint8_t epd_diag_ctx_blocks_gpio(const epd_diag_ctx_t *ctx);
uint8_t epd_diag_ctx_get_led_activity(const epd_diag_ctx_t *ctx, uint8_t *event_seq);
uint8_t epd_diag_handle_command_with_hal(
    const uint8_t *req,
    uint16_t req_len,
    uint8_t *resp,
    uint8_t resp_max_len,
    epd_diag_ctx_t *ctx,
    const epd_diag_hal_t *hal);
void epd_diag_process_with_hal(epd_diag_ctx_t *ctx, const epd_diag_hal_t *hal);
void epd_diag_force_release_with_hal(epd_diag_ctx_t *ctx, const epd_diag_hal_t *hal);

/* Shared software SPI single-byte writer (reused by epd_script.c). */
void epd_diag_spi_write_byte_phys(
    uint8_t byte,
    const epd_diag_ctx_t *ctx,
    const epd_diag_hal_t *hal);

/* Optional GPIO-level observations, captured during the actual SPI read, not
 * additional clocks or additional SPI transactions. */
typedef struct {
    uint8_t sda_before_clocks;
    uint8_t sda_after_clocks;
    uint8_t ones_count;
    uint8_t transitions;
} epd_diag_spi_read_observation_t;

uint8_t epd_diag_spi_read_frame_phys_observed(
    uint8_t has_cmd, uint8_t cmd_byte, uint8_t dc, uint8_t rx_len,
    uint8_t framing, uint8_t *out_buf, const epd_diag_ctx_t *ctx,
    const epd_diag_hal_t *hal, epd_diag_spi_read_observation_t *observation);

/* Shared software SPI bounded read frame (optional cmd byte + 1..8 rx bytes).
 * framing controls command/read CS boundary, and requires a command for split CS.
 * Guarantees CLK=0, CS=HIGH, D/C=LOW, and MOSI restored to output on completion. */
uint8_t epd_diag_spi_read_frame_phys(
    uint8_t has_cmd,
    uint8_t cmd_byte,
    uint8_t dc,
    uint8_t rx_len,
    uint8_t framing,
    uint8_t *out_buf,
    const epd_diag_ctx_t *ctx,
    const epd_diag_hal_t *hal);

/* Target-side API (uses Telink 8258 GPIO driver, software SPI mode 0). */
void epd_diag_init(void);
uint8_t epd_diag_is_acquired(void);
uint8_t epd_diag_blocks_gpio(void);
uint8_t epd_diag_get_led_activity(uint8_t *event_seq);
epd_diag_ctx_t *epd_diag_get_ctx(void);
const epd_diag_hal_t *epd_diag_get_hal(void);
uint8_t epd_diag_handle_command(
    const uint8_t *req,
    uint16_t req_len,
    uint8_t *resp,
    uint8_t resp_max_len);
void epd_diag_process(void);
void epd_diag_on_disconnect(void);
