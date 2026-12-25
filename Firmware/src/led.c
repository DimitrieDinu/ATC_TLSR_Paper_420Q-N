#include "led.h"

#ifndef LED_HOST_TEST
#include "tl_common.h"
#include "drivers.h"
#include "stack/ble/ble.h"
#include "main.h"
#include "ble.h"
#include "epd_diag.h"
#include "epd_script.h"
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
    st->last_scr_seq = 0U;
    st->done_active = 0U;
    st->done_mode = 0U;
    st->error_active = 0U;
    st->error_kind = 0U;
    st->done_start_ms = 0U;
    st->error_start_ms = 0U;
}

static void led_latch_event(
    led_state_t *st,
    uint8_t activity,
    uint32_t now_ms)
{
    if (activity == EPD_LED_ACTIVITY_ERROR) {
        st->error_active = 1U;
        st->error_kind = 0U;
        st->error_start_ms = now_ms;
        st->done_active = 0U;
    } else if (activity == EPD_LED_ACTIVITY_SCR_ERROR) {
        st->error_active = 1U;
        st->error_kind = 1U;
        st->error_start_ms = now_ms;
        st->done_active = 0U;
    } else if (activity == EPD_LED_ACTIVITY_DONE_PHYS) {
        st->done_active = 1U;
        st->done_mode = 0U;
        st->done_start_ms = now_ms;
    } else if (activity == EPD_LED_ACTIVITY_DONE_DRY) {
        st->done_active = 1U;
        st->done_mode = 1U;
        st->done_start_ms = now_ms;
    } else if (activity == EPD_LED_ACTIVITY_DONE_SCR) {
        st->done_active = 1U;
        st->done_mode = 2U;
        st->done_start_ms = now_ms;
    } else if (activity == EPD_LED_ACTIVITY_DONE_SCR_READ) {
        /* The synchronous GPIO read lasts less than a visible LED period:
         * hold its running pattern AFTER read while GPIOs are safely released. */
        st->done_active = 1U;
        st->done_mode = 3U;
        st->done_start_ms = now_ms;
    }
}

uint8_t led_state_compute_dual(
    led_state_t *st,
    uint8_t connected,
    uint8_t epd_activity,
    uint8_t epd_seq,
    uint8_t scr_activity,
    uint8_t scr_seq,
    uint32_t now_ms)
{
    /* Precedence 1: Disconnected / advertising */
    if (!connected) {
        if (st != 0) {
            st->done_active = 0U;
            st->error_active = 0U;
            st->last_event_seq = epd_seq;
            st->last_scr_seq = scr_seq;
        }
        return ((now_ms % LED_BLINK_PERIOD_MS) < LED_BLINK_ON_MS)
            ? LED_COLOR_RED
            : LED_COLOR_OFF;
    }

    if (st != 0) {
        if (epd_seq != st->last_event_seq) {
            st->last_event_seq = epd_seq;
            led_latch_event(st, epd_activity, now_ms);
        }
        if (scr_seq != st->last_scr_seq) {
            st->last_scr_seq = scr_seq;
            led_latch_event(st, scr_activity, now_ms);
        }
    }

    /* Precedence 2: Error / timeout indication */
    if (st != 0 && st->error_active) {
        uint32_t elapsed = (uint32_t)(now_ms - st->error_start_ms);
        if (st->error_kind == 1U) {
            /* Script error/timeout: three red flashes, then green */
            if (elapsed < LED_SCR_ERR_TOTAL_MS) {
                return ((elapsed / LED_SCR_ERR_HALF_MS) & 1U)
                    ? LED_COLOR_OFF
                    : LED_COLOR_RED;
            }
            st->error_active = 0U;
        } else {
            if (elapsed < LED_ERROR_HOLD_MS) {
                return LED_COLOR_RED;
            }
            st->error_active = 0U;
        }
    }

    /* Precedence 3: Active execution (script overrides idle, distinct patterns) */
    if (scr_activity == EPD_LED_ACTIVITY_EXEC_SCR_PHYS) {
        /* Physical script RUNNING/WAITING/DELAY: solid green + flashing red */
        return ((now_ms / LED_SCR_FLASH_MS) & 1U)
            ? LED_COLOR_GREEN
            : LED_COLOR_RED_GREEN;
    }
    if (scr_activity == EPD_LED_ACTIVITY_EXEC_DRY ||
        epd_activity == EPD_LED_ACTIVITY_EXEC_DRY) {
        /* Dry-run: alternating red / green every 100 ms */
        return ((now_ms / LED_DRY_ALT_MS) & 1U)
            ? LED_COLOR_GREEN
            : LED_COLOR_RED;
    }
    if (epd_activity == EPD_LED_ACTIVITY_EXEC_PHYS) {
        return LED_COLOR_RED_GREEN;
    }

    /* Precedence 3b: Completion latch (~500 ms) */
    if (st != 0 && st->done_active) {
        uint32_t done_elapsed = (uint32_t)(now_ms - st->done_start_ms);
        uint32_t done_limit = (st->done_mode == 3U)
            ? LED_READ_DONE_HOLD_MS : LED_DONE_HOLD_MS;
        if (done_elapsed < done_limit) {
            if (st->done_mode == 3U) {
                return ((done_elapsed / LED_SCR_FLASH_MS) & 1U)
                    ? LED_COLOR_GREEN : LED_COLOR_RED_GREEN;
            }
            if (st->done_mode == 1U) {
                return ((now_ms / LED_DRY_ALT_MS) & 1U)
                    ? LED_COLOR_GREEN
                    : LED_COLOR_RED;
            }
            return LED_COLOR_RED_GREEN;
        }
        st->done_active = 0U;
    }

    /* Precedence 4: Connected idle / upload / validation / staging */
    return LED_COLOR_GREEN;
}

uint8_t led_state_compute(
    led_state_t *st,
    uint8_t connected,
    uint8_t activity,
    uint8_t event_seq,
    uint32_t now_ms)
{
    return led_state_compute_dual(
        st, connected, activity, event_seq,
        EPD_LED_ACTIVITY_NONE, st ? st->last_scr_seq : 0U, now_ms);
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
    uint8_t epd_seq = 0U;
    uint8_t scr_seq = 0U;
    uint8_t epd_act = epd_diag_get_led_activity(&epd_seq);
    uint8_t scr_act = epd_script_get_led_activity(&scr_seq);
    uint8_t color = led_state_compute_dual(
        &led_state,
        ble_get_connected() ? 1U : 0U,
        epd_act, epd_seq,
        scr_act, scr_seq,
        now_ms);
    set_led_color(color);
}

#endif /* LED_HOST_TEST */
