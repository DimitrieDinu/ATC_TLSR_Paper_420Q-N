#pragma once

#include <stdint.h>

#define LED_COLOR_OFF        0U
#define LED_COLOR_RED        1U
#define LED_COLOR_GREEN      2U
#define LED_COLOR_RED_GREEN  3U

#define LED_BLINK_PERIOD_MS  2000U
#define LED_BLINK_ON_MS      80U
#define LED_DONE_HOLD_MS     500U
#define LED_ERROR_HOLD_MS    1000U
#define LED_DRY_ALT_MS       100U

typedef struct {
    uint8_t last_event_seq;
    uint8_t done_active;
    uint8_t done_dry;
    uint8_t error_active;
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

void init_led(void);
void set_led_color(uint8_t color);
void led_status_process(void);
