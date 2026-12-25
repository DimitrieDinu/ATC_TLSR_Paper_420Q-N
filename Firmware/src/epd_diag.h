#pragma once

#include <stdbool.h>
#include <stdint.h>

/* EPD/SPI diagnostic protocol version */
#define EPD_DIAG_VERSION            0x01U

/* Bounded limits compatible with the 20-byte ATT payload buffer */
#define EPD_DIAG_MAX_DATA_LEN       17U  /* 20 - 3 header bytes (cmd, type, len) */
#define EPD_DIAG_MAX_BYTES_PER_TICK 4U   /* Max bytes clocked per main_loop() call */
#define EPD_DIAG_QUEUE_CAP          4U   /* Max queued CS-framed transactions */

/* Capability flags */
#define EPD_DIAG_CAP_SW_SPI_MODE0_MSB 0x01U

/* Transfer types (D/C pin level) */
#define EPD_DIAG_TYPE_CMD           0U   /* D/C = LOW  */
#define EPD_DIAG_TYPE_DATA          1U   /* D/C = HIGH */

/* Controller state */
#define EPD_DIAG_STATE_IDLE         0U
#define EPD_DIAG_STATE_ACQUIRED     1U
#define EPD_DIAG_STATE_BUSY         2U
#define EPD_DIAG_STATE_ERROR        3U

/* Request opcodes */
#define EPD_DIAG_CMD_CAPS           0x20U
#define EPD_DIAG_CMD_ACQUIRE        0x21U
#define EPD_DIAG_CMD_QUEUE_SPI      0x22U
#define EPD_DIAG_CMD_READ_BUSY      0x23U
#define EPD_DIAG_CMD_SET_RESET      0x24U
#define EPD_DIAG_CMD_RELEASE        0x25U
#define EPD_DIAG_CMD_STATUS         0x26U

/* Response opcodes */
#define EPD_DIAG_RSP_CAPS           0xA0U
#define EPD_DIAG_RSP_ACQUIRE        0xA1U
#define EPD_DIAG_RSP_QUEUE_SPI      0xA2U
#define EPD_DIAG_RSP_READ_BUSY      0xA3U
#define EPD_DIAG_RSP_SET_RESET      0xA4U
#define EPD_DIAG_RSP_RELEASE        0xA5U
#define EPD_DIAG_RSP_STATUS         0xA6U
#define EPD_DIAG_RSP_ERROR          0xFFU

/* Status / error codes (0x00..0x05 shared with gpio_diag.h) */
#define EPD_DIAG_OK                 0x00U
#define EPD_DIAG_ERR_INVALID_LEN    0x01U
#define EPD_DIAG_ERR_INVALID_PIN    0x02U
#define EPD_DIAG_ERR_FORBIDDEN      0x03U
#define EPD_DIAG_ERR_INVALID_PARAM  0x04U
#define EPD_DIAG_ERR_UNKNOWN_CMD    0x05U
#define EPD_DIAG_ERR_ALREADY_ACQ    0x06U
#define EPD_DIAG_ERR_NOT_ACQ        0x07U
#define EPD_DIAG_ERR_QUEUE_FULL     0x08U

typedef struct {
    uint8_t job_id;
    uint8_t type;
    uint8_t len;
    uint8_t data[EPD_DIAG_MAX_DATA_LEN];
} epd_diag_job_t;

typedef struct {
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
} epd_diag_ctx_t;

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
} epd_diag_hal_t;

/* Returns true if opcode is in 0x20..0x26. */
bool epd_diag_is_command(uint8_t opcode);

/* Pure protocol + queue + software SPI engine (host-testable). */
void epd_diag_ctx_init(epd_diag_ctx_t *ctx);
bool epd_diag_ctx_is_acquired(const epd_diag_ctx_t *ctx);
uint8_t epd_diag_handle_command_with_hal(
    const uint8_t *req,
    uint16_t req_len,
    uint8_t *resp,
    uint8_t resp_max_len,
    epd_diag_ctx_t *ctx,
    const epd_diag_hal_t *hal);
void epd_diag_process_with_hal(epd_diag_ctx_t *ctx, const epd_diag_hal_t *hal);
void epd_diag_force_release_with_hal(epd_diag_ctx_t *ctx, const epd_diag_hal_t *hal);

/* Target-side API (uses Telink 8258 GPIO driver, software SPI mode 0). */
void epd_diag_init(void);
bool epd_diag_is_acquired(void);
uint8_t epd_diag_handle_command(
    const uint8_t *req,
    uint16_t req_len,
    uint8_t *resp,
    uint8_t resp_max_len);
void epd_diag_process(void);
void epd_diag_on_disconnect(void);
