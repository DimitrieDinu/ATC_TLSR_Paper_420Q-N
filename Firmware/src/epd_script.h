#pragma once

#include <stdint.h>
#include "epd_diag.h"

/* Script protocol version & limits */
#define EPD_SCR_VERSION               0x01U
#define EPD_SCR_BUF_CAP               512U
#define EPD_SCR_MAX_INST              64U
#define EPD_SCR_MAX_APPEND            15U   /* 20 - 5 header bytes */
#define EPD_SCR_MAX_SPI_PER_INST      16U
#define EPD_SCR_MAX_SPI_PER_TICK      4U
#define EPD_SCR_MAX_DELAY_MS          2000U
#define EPD_SCR_MAX_BUSY_TIMEOUT_MS   25000U
#define EPD_SCR_GLOBAL_TIMEOUT_MS     45000U
#define EPD_SCR_ARM_TIMEOUT_MS        10000U
#define EPD_SCR_IO_TRACE_CAP          16U
#define EPD_SCR_REG_TRACE_CAP         16U
#define EPD_SCR_REG_TRACE_VERSION     0x01U

/* Capability flags (C0 byte 11) */
#define EPD_SCR_CAP_DRY_RUN           0x01U
#define EPD_SCR_CAP_CRC16             0x02U
#define EPD_SCR_CAP_EXPLICIT_ARM      0x04U
#define EPD_SCR_CAP_PB5_SCRIPT        0x08U
#define EPD_SCR_CAP_INLINE_READ       0x10U
#define EPD_SCR_CAP_READ_OBSERVE      0x20U
#define EPD_SCR_CAP_SPI_BACKEND       0x40U
#define EPD_SCR_CAP_IO_TRACE          0x80U

/* Script status flags (C5 byte 10) */
#define EPD_SCR_FLAG_BUSY_SIMULATED   0x01U
#define EPD_SCR_FLAG_PHYS_ARMED       0x02U
#define EPD_SCR_FLAG_CS_LOW           0x04U
#define EPD_SCR_FLAG_LAST_BUSY_HIGH   0x08U
#define EPD_SCR_FLAG_HW_SPI_SELECTED  0x10U

/* Bytecode opcodes */
#define EPD_SCR_OP_SPI_CMD            0x01U
#define EPD_SCR_OP_SPI_DATA           0x02U
#define EPD_SCR_OP_DELAY_MS           0x03U
#define EPD_SCR_OP_SET_RESET          0x04U
#define EPD_SCR_OP_WAIT_BUSY          0x05U
#define EPD_SCR_OP_CS_BEGIN           0x06U
#define EPD_SCR_OP_CS_END             0x07U
#define EPD_SCR_OP_SET_PB5            0x08U  /* 0=float, 1=drive LOW; opt-in */
#define EPD_SCR_OP_SPI_READ           0x09U  /* RX_LEN DC HAS_CMD CMD CS_FRAMING */
#define EPD_SCR_OP_SET_SPI_BACKEND    0x0AU  /* 0=SW (default), 1=HW shared PB6 */
#define EPD_SCR_OP_SAMPLE_IO          0x0BU  /* one-byte user tag, 00..FB */
#define EPD_SCR_OP_FACTORY_SPI_SETUP  0x0CU  /* 01=init before RESET, 00=stop */
#define EPD_SCR_OP_SAMPLE_GPIO_REGS   0x0DU  /* TAG(00..FB), PIN_MASK(01..7F) */
#define EPD_SCR_SPI_SOFTWARE          0U
#define EPD_SCR_SPI_HARDWARE          1U
#define EPD_SCR_OP_END                0xFFU

/* BLE protocol opcodes (0x40..0x47 / 0xC0..0xC7) */
#define EPD_SCR_CMD_CAPS              0x40U
#define EPD_SCR_CMD_BEGIN             0x41U
#define EPD_SCR_CMD_APPEND            0x42U
#define EPD_SCR_CMD_VALIDATE          0x43U
#define EPD_SCR_CMD_RUN               0x44U
#define EPD_SCR_CMD_STATUS            0x45U
#define EPD_SCR_CMD_ABORT             0x46U
#define EPD_SCR_CMD_CLEAR             0x47U
#define EPD_SCR_CMD_READ_RESULT       0x48U
#define EPD_SCR_CMD_READ_OBSERVE      0x49U
#define EPD_SCR_CMD_READ_IO_TRACE     0x4AU
#define EPD_SCR_CMD_CLOCK_STATUS      0x4BU
#define EPD_SCR_CMD_EXT_CAPS          0x4CU  /* feature bits beyond C0's full byte */
#define EPD_SCR_CMD_READ_REG_TRACE    0x4DU  /* SID, INDEX -> CD versioned reg sample */

#define EPD_SCR_RSP_CAPS              0xC0U
#define EPD_SCR_RSP_BEGIN             0xC1U
#define EPD_SCR_RSP_APPEND            0xC2U
#define EPD_SCR_RSP_VALIDATE          0xC3U
#define EPD_SCR_RSP_RUN               0xC4U
#define EPD_SCR_RSP_STATUS            0xC5U
#define EPD_SCR_RSP_ABORT             0xC6U
#define EPD_SCR_RSP_CLEAR             0xC7U
#define EPD_SCR_RSP_READ_RESULT       0xC8U
#define EPD_SCR_RSP_READ_OBSERVE      0xC9U
#define EPD_SCR_RSP_READ_IO_TRACE     0xCAU
#define EPD_SCR_RSP_CLOCK_STATUS      0xCBU
#define EPD_SCR_RSP_EXT_CAPS          0xCCU
#define EPD_SCR_RSP_READ_REG_TRACE    0xCDU
#define EPD_SCR_EXT_CAP_FACTORY_SPI   0x01U
#define EPD_SCR_EXT_CAP_REG_TRACE     0x02U

/* Run / action sub-modes for opcode 0x44 */
#define EPD_SCR_MODE_DRY_RUN          0x00U
#define EPD_SCR_MODE_PHYSICAL         0x01U
#define EPD_SCR_MODE_ARM_PHYSICAL     0x02U

/* Script states */
#define EPD_SCR_STATE_EMPTY           0x00U
#define EPD_SCR_STATE_UPLOADING       0x01U
#define EPD_SCR_STATE_VALIDATED       0x02U
#define EPD_SCR_STATE_RUNNING         0x03U
#define EPD_SCR_STATE_WAITING         0x04U
#define EPD_SCR_STATE_COMPLETED       0x05U
#define EPD_SCR_STATE_ABORTED         0x06U
#define EPD_SCR_STATE_ERROR           0x07U

/* Script error codes (0x10..0x1F; no overlap with Phase 1-3.1) */
#define EPD_SCR_ERR_BUSY              0x10U
#define EPD_SCR_ERR_BAD_ID            0x11U
#define EPD_SCR_ERR_BAD_OFFSET        0x12U
#define EPD_SCR_ERR_NOT_VALIDATED     0x13U
#define EPD_SCR_ERR_NOT_ARMED         0x14U
#define EPD_SCR_ERR_CRC_MISMATCH      0x15U
#define EPD_SCR_ERR_UNKNOWN_OP        0x16U
#define EPD_SCR_ERR_TRUNCATED         0x17U
#define EPD_SCR_ERR_BAD_LENGTH        0x18U
#define EPD_SCR_ERR_CS_BALANCE        0x19U
#define EPD_SCR_ERR_CS_FORBIDDEN      0x1AU
#define EPD_SCR_ERR_MISSING_END       0x1BU
#define EPD_SCR_ERR_BUSY_TIMEOUT      0x1CU
#define EPD_SCR_ERR_GLOBAL_TIMEOUT    0x1DU
#define EPD_SCR_ERR_ABORTED           0x1EU
#define EPD_SCR_ERR_MAX_INST          0x1FU

typedef struct {
    uint16_t elapsed_ms;
    uint8_t tag;
    uint8_t levels; /* bit7: dry-run marker; bits 0..6 per HAL read_panel_pin_mask */
} epd_scr_io_sample_t;

typedef struct {
    uint16_t elapsed_ms;
    uint8_t tag;
    epd_panel_reg_snapshot_t reg;
} epd_scr_reg_sample_t;

typedef struct {
    uint8_t state;
    uint8_t script_id;
    uint8_t next_script_id;
    uint8_t run_mode;
    uint8_t spi_backend;       /* Script-controlled; SW by default each run */
    uint8_t has_crc;
    uint16_t expected_crc;
    uint16_t expected_len;
    uint16_t rx_len;

    uint8_t arm_active;
    uint8_t arm_script_id;
    uint32_t arm_start_tick;

    uint8_t cs_low;
    uint8_t implicit_cs;
    uint8_t spi_offset;
    uint8_t inst_done;
    uint8_t inst_total;
    uint8_t last_err;
    uint8_t wait_kind;        /* 0=none, 1=delay, 2=busy */
    uint8_t wait_expected;
    uint8_t dry_busy_sim;     /* Simulated BUSY input level in dry-run */
    uint8_t last_busy_level;
    uint8_t busy_was_simulated;
    uint16_t pc;
    uint16_t err_offset;
    uint16_t spi_bytes_sent;

    /* Phase 5D: bounded read result mailbox, queried after physical cleanup. */
    uint8_t read_valid;
    uint8_t read_len;
    uint8_t read_simulated;
    uint8_t read_buf[EPD_DIAG_MAX_READ_LEN];
    epd_diag_spi_read_observation_t read_observation;
    uint8_t read_has_observation;
    uint8_t read_framing;
    uint32_t run_start_tick;
    uint32_t wait_start_tick;
    uint32_t wait_timeout_ticks;
    uint8_t io_trace_count;
    uint8_t io_trace_overflow;
    uint8_t reg_trace_count;
    uint8_t reg_trace_overflow;
    uint8_t factory_spi_active;
    uint8_t run_has_started;
    epd_scr_io_sample_t io_trace[EPD_SCR_IO_TRACE_CAP];
    epd_scr_reg_sample_t reg_trace[EPD_SCR_REG_TRACE_CAP];

    /* Isolated dry-run counters */
    uint8_t dry_cs;
    uint8_t dry_dc;
    uint8_t dry_clk;
    uint8_t dry_mosi;
    uint8_t dry_reset;
    uint8_t dry_pb5;          /* simulated PB5 state; never touches hardware */
    uint32_t dry_cs_low_edges;
    uint32_t dry_cs_high_edges;
    uint32_t dry_dc_changes;

    /* Read-only LED activity reporting */
    uint8_t led_event;
    uint8_t led_event_seq;

    uint8_t buf[EPD_SCR_BUF_CAP];
} epd_script_ctx_t;

uint8_t epd_script_is_command(uint8_t opcode);
uint16_t epd_script_crc16(const uint8_t *data, uint16_t len);

/* Pure host-testable engine */
void epd_script_ctx_init(epd_script_ctx_t *ctx);
uint8_t epd_script_ctx_blocks_resources(const epd_script_ctx_t *ctx);
uint8_t epd_script_ctx_get_led_activity(const epd_script_ctx_t *ctx, uint8_t *event_seq);
uint8_t epd_script_handle_command_with_hal(
    const uint8_t *req,
    uint16_t req_len,
    uint8_t *resp,
    uint8_t resp_max_len,
    epd_script_ctx_t *ctx,
    epd_diag_ctx_t *diag_ctx,
    const epd_diag_hal_t *hal);
void epd_script_process_with_hal(
    epd_script_ctx_t *ctx,
    epd_diag_ctx_t *diag_ctx,
    const epd_diag_hal_t *hal);
void epd_script_on_disconnect_with_hal(
    epd_script_ctx_t *ctx,
    epd_diag_ctx_t *diag_ctx,
    const epd_diag_hal_t *hal);

/* Target-side API */
void epd_script_init(void);
uint8_t epd_script_blocks_resources(void);
uint8_t epd_script_get_led_activity(uint8_t *event_seq);
uint8_t epd_script_handle_command(
    const uint8_t *req,
    uint16_t req_len,
    uint8_t *resp,
    uint8_t resp_max_len);
void epd_script_process(void);
void epd_script_on_disconnect(void);
