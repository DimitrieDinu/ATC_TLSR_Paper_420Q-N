#include "gpio_diag.h"

#ifndef GPIO_DIAG_HOST_TEST
#include "tl_common.h"
#include "app_config.h"
#include "drivers.h"
#include "drivers/8258/gpio_8258.h"
#include "epd_diag.h"
#endif

typedef struct {
    uint8_t allow_output;
#ifndef GPIO_DIAG_HOST_TEST
    GPIO_PinTypeDef gpio;
#endif
} gpio_diag_pin_desc_t;

/*
 * Only the verified 420Q-N diagnostic pins are exposed.
 * PA7 (SWire), PB4/PD3 (LEDs), NFC pins, and PC5 (unverified EPD_ENABLE)
 * are intentionally excluded.
 */
static const gpio_diag_pin_desc_t gpio_diag_pins[GPIO_DIAG_PIN_COUNT] = {
    [GPIO_DIAG_PIN_CLK] = {
        .allow_output = 1U,
#ifndef GPIO_DIAG_HOST_TEST
        .gpio = GPIO_PD7,
#endif
    },
    [GPIO_DIAG_PIN_MOSI] = {
        .allow_output = 1U,
#ifndef GPIO_DIAG_HOST_TEST
        .gpio = GPIO_PB6,
#endif
    },
    [GPIO_DIAG_PIN_DC] = {
        .allow_output = 1U,
#ifndef GPIO_DIAG_HOST_TEST
        .gpio = GPIO_PB7,
#endif
    },
    [GPIO_DIAG_PIN_RESET] = {
        .allow_output = 1U,
#ifndef GPIO_DIAG_HOST_TEST
        .gpio = GPIO_PD4,
#endif
    },
    [GPIO_DIAG_PIN_BUSY] = {
        .allow_output = 0U, /* Input only */
#ifndef GPIO_DIAG_HOST_TEST
        .gpio = GPIO_PA1,
#endif
    },
    [GPIO_DIAG_PIN_CS] = {
        .allow_output = 1U,
#ifndef GPIO_DIAG_HOST_TEST
        .gpio = GPIO_PD2,
#endif
    },
};

static uint8_t gpio_diag_error(uint8_t *resp, uint8_t resp_max_len, uint8_t code)
{
    if (resp == 0 || resp_max_len < 2U) {
        return 0U;
    }
    resp[0] = GPIO_DIAG_RSP_ERROR;
    resp[1] = code;
    return 2U;
}

uint8_t gpio_diag_is_command(uint8_t opcode)
{
    return (opcode >= GPIO_DIAG_CMD_SET_MODE && opcode <= GPIO_DIAG_CMD_CAPS);
}

uint8_t gpio_diag_handle_command_with_hal(
    const uint8_t *req,
    uint16_t req_len,
    uint8_t *resp,
    uint8_t resp_max_len,
    gpio_diag_state_t *state,
    const gpio_diag_hal_t *hal)
{
    if (req == 0 || resp == 0 || state == 0 || hal == 0 || resp_max_len < 2U) {
        return 0U;
    }

    if (req_len == 0U) {
        return gpio_diag_error(resp, resp_max_len, GPIO_DIAG_ERR_INVALID_LEN);
    }

    uint8_t cmd = req[0];

    switch (cmd) {
    case GPIO_DIAG_CMD_SET_MODE: {
        if (req_len != 3U) {
            return gpio_diag_error(resp, resp_max_len, GPIO_DIAG_ERR_INVALID_LEN);
        }
        uint8_t pin_id = req[1];
        uint8_t mode = req[2];
        if (pin_id >= GPIO_DIAG_PIN_COUNT) {
            return gpio_diag_error(resp, resp_max_len, GPIO_DIAG_ERR_INVALID_PIN);
        }
        if (mode != GPIO_DIAG_MODE_INPUT && mode != GPIO_DIAG_MODE_OUTPUT) {
            return gpio_diag_error(resp, resp_max_len, GPIO_DIAG_ERR_INVALID_PARAM);
        }
        if (mode == GPIO_DIAG_MODE_OUTPUT && !gpio_diag_pins[pin_id].allow_output) {
            return gpio_diag_error(resp, resp_max_len, GPIO_DIAG_ERR_FORBIDDEN);
        }
        if (resp_max_len < 4U) {
            return 0U;
        }
        if (mode == GPIO_DIAG_MODE_INPUT) {
            hal->set_mode_input(pin_id);
            state->output_enabled[pin_id] = 0U;
        } else {
            hal->set_mode_output_low(pin_id);
            state->output_enabled[pin_id] = 1U;
        }
        resp[0] = GPIO_DIAG_RSP_SET_MODE;
        resp[1] = pin_id;
        resp[2] = mode;
        resp[3] = GPIO_DIAG_OK;
        return 4U;
    }

    case GPIO_DIAG_CMD_WRITE: {
        if (req_len != 3U) {
            return gpio_diag_error(resp, resp_max_len, GPIO_DIAG_ERR_INVALID_LEN);
        }
        uint8_t pin_id = req[1];
        uint8_t level = req[2];
        if (pin_id >= GPIO_DIAG_PIN_COUNT) {
            return gpio_diag_error(resp, resp_max_len, GPIO_DIAG_ERR_INVALID_PIN);
        }
        if (level != 0U && level != 1U) {
            return gpio_diag_error(resp, resp_max_len, GPIO_DIAG_ERR_INVALID_PARAM);
        }
        if (!gpio_diag_pins[pin_id].allow_output || !state->output_enabled[pin_id]) {
            return gpio_diag_error(resp, resp_max_len, GPIO_DIAG_ERR_FORBIDDEN);
        }
        if (resp_max_len < 4U) {
            return 0U;
        }
        hal->write_level(pin_id, level);
        resp[0] = GPIO_DIAG_RSP_WRITE;
        resp[1] = pin_id;
        resp[2] = level;
        resp[3] = GPIO_DIAG_OK;
        return 4U;
    }

    case GPIO_DIAG_CMD_READ: {
        if (req_len != 2U) {
            return gpio_diag_error(resp, resp_max_len, GPIO_DIAG_ERR_INVALID_LEN);
        }
        uint8_t pin_id = req[1];
        if (pin_id >= GPIO_DIAG_PIN_COUNT) {
            return gpio_diag_error(resp, resp_max_len, GPIO_DIAG_ERR_INVALID_PIN);
        }
        if (resp_max_len < 3U) {
            return 0U;
        }
        uint8_t level = hal->read_level(pin_id) ? 1U : 0U;
        resp[0] = GPIO_DIAG_RSP_READ;
        resp[1] = pin_id;
        resp[2] = level;
        return 3U;
    }

    case GPIO_DIAG_CMD_CAPS: {
        if (req_len != 1U) {
            return gpio_diag_error(resp, resp_max_len, GPIO_DIAG_ERR_INVALID_LEN);
        }
        if (resp_max_len < 4U) {
            return 0U;
        }
        resp[0] = GPIO_DIAG_RSP_CAPS;
        resp[1] = GPIO_DIAG_VERSION;
        resp[2] = (uint8_t)(GPIO_DIAG_PIN_MASK & 0xFFU);
        resp[3] = (uint8_t)((GPIO_DIAG_PIN_MASK >> 8) & 0xFFU);
        return 4U;
    }

    default:
        return gpio_diag_error(resp, resp_max_len, GPIO_DIAG_ERR_UNKNOWN_CMD);
    }
}

#ifndef GPIO_DIAG_HOST_TEST

RAM static gpio_diag_state_t gpio_diag_state;

static void telink_init_input(uint8_t pin_id)
{
    GPIO_PinTypeDef pin = gpio_diag_pins[pin_id].gpio;
    /* Disable output first so preloading the latch cannot glitch the line. */
    gpio_set_output_en(pin, 0);
    gpio_write(pin, 0);
    gpio_set_func(pin, AS_GPIO);
    gpio_setup_up_down_resistor(pin, PM_PIN_UP_DOWN_FLOAT);
    gpio_set_input_en(pin, 1);
}

static void telink_set_mode_input(uint8_t pin_id)
{
    GPIO_PinTypeDef pin = gpio_diag_pins[pin_id].gpio;
    gpio_set_output_en(pin, 0);
    gpio_set_func(pin, AS_GPIO);
    gpio_set_input_en(pin, 1);
}

static void telink_set_mode_output_low(uint8_t pin_id)
{
    GPIO_PinTypeDef pin = gpio_diag_pins[pin_id].gpio;
    /* Preload low before enabling output to minimize glitches. */
    gpio_write(pin, 0);
    gpio_set_func(pin, AS_GPIO);
    gpio_set_input_en(pin, 1);
    gpio_set_output_en(pin, 1);
}

static void telink_write_level(uint8_t pin_id, uint8_t level)
{
    gpio_write(gpio_diag_pins[pin_id].gpio, level ? 1U : 0U);
}

static uint8_t telink_read_level(uint8_t pin_id)
{
    return gpio_read(gpio_diag_pins[pin_id].gpio) ? 1U : 0U;
}

static const gpio_diag_hal_t telink_gpio_hal = {
    .init_input = telink_init_input,
    .set_mode_input = telink_set_mode_input,
    .set_mode_output_low = telink_set_mode_output_low,
    .write_level = telink_write_level,
    .read_level = telink_read_level,
};

void gpio_diag_init(void)
{
    for (uint8_t i = 0U; i < GPIO_DIAG_PIN_COUNT; ++i) {
        telink_gpio_hal.init_input(i);
        gpio_diag_state.output_enabled[i] = 0U;
    }
}

void gpio_diag_sync_all_inputs(void)
{
    for (uint8_t i = 0U; i < GPIO_DIAG_PIN_COUNT; ++i) {
        gpio_diag_state.output_enabled[i] = 0U;
    }
}

_attribute_ram_code_ uint8_t gpio_diag_handle_command(
    const uint8_t *req,
    uint16_t req_len,
    uint8_t *resp,
    uint8_t resp_max_len)
{
    /* Reject conflicting mode/write requests while EPD/SPI diagnostics own the bus
     * or while a dry-run transaction is active. */
    if (epd_diag_blocks_gpio() && req != 0 && req_len >= 2U) {
        uint8_t cmd = req[0];
        uint8_t pin_id = req[1];
        if ((cmd == GPIO_DIAG_CMD_SET_MODE || cmd == GPIO_DIAG_CMD_WRITE) &&
            pin_id < GPIO_DIAG_PIN_COUNT) {
            return gpio_diag_error(resp, resp_max_len, GPIO_DIAG_ERR_FORBIDDEN);
        }
    }
    return gpio_diag_handle_command_with_hal(
        req, req_len, resp, resp_max_len, &gpio_diag_state, &telink_gpio_hal);
}

#endif /* GPIO_DIAG_HOST_TEST */
