#pragma once

#include <stdint.h>

#define LED_COLOR_OFF        0U
#define LED_COLOR_RED        1U
#define LED_COLOR_GREEN      2U
#define LED_COLOR_RED_GREEN  3U

#define LED_BLINK_PERIOD_MS  2000U
#define LED_BLINK_ON_MS      80U
#define LED_DONE_HOLD_MS     500U
#define LED_READ_DONE_HOLD_MS 800U
#define LED_ERROR_HOLD_MS    1000U
#define LED_DRY_ALT_MS       100U
#define LED_SCR_FLASH_MS     100U
#define LED_SCR_ERR_HALF_MS  150U
#define LED_SCR_ERR_TOTAL_MS 900U /* 3 flashes: ON/OFF x 3 */

typedef struct {
    uint8_t last_event_seq;
    uint8_t last_scr_seq;
    uint8_t done_active;
    uint8_t done_mode;     /* 0=phys, 1=dry, 2=script done, 3=script read blink */
    uint8_t error_active;
    uint8_t error_kind;    /* 0=solid red 1000ms, 1=3 red flashes 900ms */
    uint32_t done_start_ms;
    uint32_t error_start_ms;
} led_state_t;

void led_state_init(led_state_t *st);
uint8_t led_state_compute(
    led_state_t *st,
    uint8_t connected,
    uint8_t activity,
    uint8_t event_seq,
    uint32_t now_ms);
uint8_t led_state_compute_dual(
    led_state_t *st,
    uint8_t connected,
    uint8_t epd_activity,
    uint8_t epd_seq,
    uint8_t scr_activity,
    uint8_t scr_seq,
    uint32_t now_ms);

void init_led(void);
void set_led_color(uint8_t color);
void led_status_process(void);
