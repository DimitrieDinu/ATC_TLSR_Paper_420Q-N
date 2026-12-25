#pragma once

#include <stdint.h>

/* GPIO diagnostic protocol version */
#define GPIO_DIAG_VERSION          0x01U

/* Exposed pin IDs (Hanshow 420Q-N) */
#define GPIO_DIAG_PIN_CLK          0U  /* PD7, input/output */
#define GPIO_DIAG_PIN_MOSI         1U  /* PB6, input/output */
#define GPIO_DIAG_PIN_DC           2U  /* PB7, input/output */
#define GPIO_DIAG_PIN_RESET        3U  /* PD4, input/output */
#define GPIO_DIAG_PIN_BUSY         4U  /* PA1, input only   */
#define GPIO_DIAG_PIN_CS           5U  /* PD2, input/output */
#define GPIO_DIAG_PIN_COUNT        6U

/* Bitmask of supported pin IDs (bits 0..5) */
#define GPIO_DIAG_PIN_MASK         0x003FU

/* Pin modes */
#define GPIO_DIAG_MODE_INPUT       0U
#define GPIO_DIAG_MODE_OUTPUT      1U

/* Request opcodes */
#define GPIO_DIAG_CMD_SET_MODE     0x10U
#define GPIO_DIAG_CMD_WRITE        0x11U
#define GPIO_DIAG_CMD_READ         0x12U
#define GPIO_DIAG_CMD_CAPS         0x13U

/* Response opcodes */
#define GPIO_DIAG_RSP_SET_MODE     0x90U
#define GPIO_DIAG_RSP_WRITE        0x91U
#define GPIO_DIAG_RSP_READ         0x92U
#define GPIO_DIAG_RSP_CAPS         0x93U
#define GPIO_DIAG_RSP_ERROR        0xFFU

/* Status / error codes */
#define GPIO_DIAG_OK               0x00U
#define GPIO_DIAG_ERR_INVALID_LEN  0x01U
#define GPIO_DIAG_ERR_INVALID_PIN  0x02U
#define GPIO_DIAG_ERR_FORBIDDEN    0x03U
#define GPIO_DIAG_ERR_INVALID_PARAM 0x04U
#define GPIO_DIAG_ERR_UNKNOWN_CMD  0x05U

/* Hardware abstraction for unit testing without Telink SDK headers */
typedef struct {
    void (*init_input)(uint8_t pin_id);
    void (*set_mode_input)(uint8_t pin_id);
    void (*set_mode_output_low)(uint8_t pin_id);
    void (*write_level)(uint8_t pin_id, uint8_t level);
    uint8_t (*read_level)(uint8_t pin_id);
} gpio_diag_hal_t;

/* Per-instance pin direction state */
typedef struct {
    uint8_t output_enabled[GPIO_DIAG_PIN_COUNT];
} gpio_diag_state_t;

/* Returns true if opcode belongs to the GPIO diagnostic range (0x10..0x13). */
uint8_t gpio_diag_is_command(uint8_t opcode);

/* Pure protocol + validation handler usable on both target and host tests. */
uint8_t gpio_diag_handle_command_with_hal(
    const uint8_t *req,
    uint16_t req_len,
    uint8_t *resp,
    uint8_t resp_max_len,
    gpio_diag_state_t *state,
    const gpio_diag_hal_t *hal);

/* Target-side initialization and command handler (uses Telink 8258 GPIO driver). */
void gpio_diag_init(void);
void gpio_diag_sync_all_inputs(void);
uint8_t gpio_diag_handle_command(
    const uint8_t *req,
    uint16_t req_len,
    uint8_t *resp,
    uint8_t resp_max_len);
