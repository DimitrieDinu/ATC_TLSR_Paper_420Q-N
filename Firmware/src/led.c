#include "led.h"

#ifndef LED_HOST_TEST
#include "tl_common.h"
#include "drivers.h"
#include "stack/ble/ble.h"
#include "main.h"
#include "ble.h"
#include "epd_diag.h"
#else
#include "epd_diag.h"
#endif

/*
 * The blue LED is on PA7, shared with SWire. Never configure or drive it.
 * LEDs are active-low on this board (0 = lit, 1 = off).
 */

void led_state_init(led_state_t *st)
{
    if (st == 0) {
        return;
    }
    st->last_event_seq = 0U;
    st->done_active = 0U;
    st->done_dry = 0U;
    st->error_active = 0U;
    st->done_start_ms = 0U;
    st->error_start_ms = 0U;
}

uint8_t led_state_compute(
    led_state_t *st,
    uint8_t connected,
    uint8_t activity,
    uint8_t event_seq,
    uint32_t now_ms)
{
    /* Precedence 1: Disconnected / advertising */
    if (!connected) {
        if (st != 0) {
            st->done_active = 0U;
            st->error_active = 0U;
            st->last_event_seq = event_seq;
        }
        return ((now_ms % LED_BLINK_PERIOD_MS) < LED_BLINK_ON_MS)
            ? LED_COLOR_RED
            : LED_COLOR_OFF;
    }

    if (st != 0 && event_seq != st->last_event_seq) {
        st->last_event_seq = event_seq;
        if (activity == EPD_LED_ACTIVITY_ERROR) {
            st->error_active = 1U;
            st->error_start_ms = now_ms;
            st->done_active = 0U;
        } else if (activity == EPD_LED_ACTIVITY_DONE_PHYS) {
            st->done_active = 1U;
            st->done_dry = 0U;
            st->done_start_ms = now_ms;
        } else if (activity == EPD_LED_ACTIVITY_DONE_DRY) {
            st->done_active = 1U;
            st->done_dry = 1U;
            st->done_start_ms = now_ms;
        }
    }

    /* Precedence 2: Error / timeout indication */
    if (st != 0 && st->error_active) {
        if ((uint32_t)(now_ms - st->error_start_ms) < LED_ERROR_HOLD_MS) {
            return LED_COLOR_RED;
        }
        st->error_active = 0U;
    }

    /* Precedence 3: Active SPI execution */
    if (activity == EPD_LED_ACTIVITY_EXEC_PHYS) {
        return LED_COLOR_RED_GREEN;
    }
    if (activity == EPD_LED_ACTIVITY_EXEC_DRY) {
        return ((now_ms / LED_DRY_ALT_MS) & 1U)
            ? LED_COLOR_GREEN
            : LED_COLOR_RED;
    }

    /* Precedence 3b: Completion latch (~500 ms) */
    if (st != 0 && st->done_active) {
        if ((uint32_t)(now_ms - st->done_start_ms) < LED_DONE_HOLD_MS) {
            if (!st->done_dry) {
                return LED_COLOR_RED_GREEN;
            }
            return ((now_ms / LED_DRY_ALT_MS) & 1U)
                ? LED_COLOR_GREEN
                : LED_COLOR_RED;
        }
        st->done_active = 0U;
    }

    /* Precedence 4: Connected idle / transaction STAGING */
    return LED_COLOR_GREEN;
}

#ifndef LED_HOST_TEST

RAM static led_state_t led_state;

_attribute_ram_code_ void init_led(void)
{
    led_state_init(&led_state);

    gpio_write(LED_RED, 1);
    gpio_set_func(LED_RED, AS_GPIO);
    gpio_set_output_en(LED_RED, 1);
    gpio_set_input_en(LED_RED, 0);

    gpio_write(LED_GREEN, 1);
    gpio_set_func(LED_GREEN, AS_GPIO);
    gpio_set_output_en(LED_GREEN, 1);
    gpio_set_input_en(LED_GREEN, 0);
}

_attribute_ram_code_ void set_led_color(uint8_t color)
{
    /* Do not touch the SWS/blue pin (PA7), including for "off". */
    gpio_write(LED_RED, (color == LED_COLOR_RED || color == LED_COLOR_RED_GREEN) ? 0 : 1);
    gpio_write(LED_GREEN, (color == LED_COLOR_GREEN || color == LED_COLOR_RED_GREEN) ? 0 : 1);
}

_attribute_ram_code_ void led_status_process(void)
{
    uint32_t now_ms = clock_time() / (CLOCK_SYS_CLOCK_HZ / 1000U);
    uint8_t seq = 0U;
    uint8_t activity = epd_diag_get_led_activity(&seq);
    uint8_t color = led_state_compute(
        &led_state,
        ble_get_connected() ? 1U : 0U,
        activity,
        seq,
        now_ms);
    set_led_color(color);
}

#endif /* LED_HOST_TEST */
