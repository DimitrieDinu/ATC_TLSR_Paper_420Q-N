#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#define LED_HOST_TEST
#define EPD_DIAG_HOST_TEST
#include "../Firmware/src/epd_diag.h"
#include "../Firmware/src/led.h"

static void test_advertising_and_idle(void)
{
    led_state_t st;
    led_state_init(&st);

    assert(led_state_compute(&st, 0U, EPD_LED_ACTIVITY_NONE, 0U, 0U) == LED_COLOR_RED);
    assert(led_state_compute(&st, 0U, EPD_LED_ACTIVITY_NONE, 0U, 79U) == LED_COLOR_RED);
    assert(led_state_compute(&st, 0U, EPD_LED_ACTIVITY_NONE, 0U, 80U) == LED_COLOR_OFF);
    assert(led_state_compute(&st, 0U, EPD_LED_ACTIVITY_NONE, 0U, 2000U) == LED_COLOR_RED);
    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_NONE, 0U, 500U) == LED_COLOR_GREEN);
}

static void test_phase31_patterns(void)
{
    led_state_t st;
    led_state_init(&st);

    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_EXEC_PHYS, 0U, 1000U) == LED_COLOR_RED_GREEN);
    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_DONE_PHYS, 1U, 1000U) == LED_COLOR_RED_GREEN);
    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_NONE, 1U, 1499U) == LED_COLOR_RED_GREEN);
    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_NONE, 1U, 1500U) == LED_COLOR_GREEN);

    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_EXEC_DRY, 1U, 2000U) == LED_COLOR_RED);
    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_EXEC_DRY, 1U, 2100U) == LED_COLOR_GREEN);
    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_DONE_DRY, 2U, 2200U) == LED_COLOR_RED);
    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_NONE, 2U, 2700U) == LED_COLOR_GREEN);
}

static void test_phase4_script_patterns(void)
{
    led_state_t st;
    led_state_init(&st);

    /* Physical script RUNNING: solid green + red flashing 100 ms ON/OFF */
    assert(led_state_compute_dual(&st, 1U, 0U, 0U, EPD_LED_ACTIVITY_EXEC_SCR_PHYS, 0U, 0U) == LED_COLOR_RED_GREEN);
    assert(led_state_compute_dual(&st, 1U, 0U, 0U, EPD_LED_ACTIVITY_EXEC_SCR_PHYS, 0U, 100U) == LED_COLOR_GREEN);
    assert(led_state_compute_dual(&st, 1U, 0U, 0U, EPD_LED_ACTIVITY_EXEC_SCR_PHYS, 0U, 200U) == LED_COLOR_RED_GREEN);

    /* Script dry-run: alternating red/green every 100 ms */
    assert(led_state_compute_dual(&st, 1U, 0U, 0U, EPD_LED_ACTIVITY_EXEC_DRY, 0U, 0U) == LED_COLOR_RED);
    assert(led_state_compute_dual(&st, 1U, 0U, 0U, EPD_LED_ACTIVITY_EXEC_DRY, 0U, 100U) == LED_COLOR_GREEN);

    /* Script completion: both LEDs ON for 500 ms, then green */
    assert(led_state_compute_dual(&st, 1U, 0U, 0U, EPD_LED_ACTIVITY_DONE_SCR, 1U, 1000U) == LED_COLOR_RED_GREEN);
    assert(led_state_compute_dual(&st, 1U, 0U, 0U, EPD_LED_ACTIVITY_NONE, 1U, 1499U) == LED_COLOR_RED_GREEN);
    assert(led_state_compute_dual(&st, 1U, 0U, 0U, EPD_LED_ACTIVITY_NONE, 1U, 1500U) == LED_COLOR_GREEN);

    /* Inline physical read completes quickly, but keeps its red blink visible
     * for 800ms after safe EPD cleanup. */
    assert(led_state_compute_dual(&st, 1U, 0U, 0U,
        EPD_LED_ACTIVITY_DONE_SCR_READ, 3U, 3000U) == LED_COLOR_RED_GREEN);
    assert(led_state_compute_dual(&st, 1U, 0U, 0U,
        EPD_LED_ACTIVITY_NONE, 3U, 3100U) == LED_COLOR_GREEN);
    assert(led_state_compute_dual(&st, 1U, 0U, 0U,
        EPD_LED_ACTIVITY_NONE, 3U, 3200U) == LED_COLOR_RED_GREEN);
    assert(led_state_compute_dual(&st, 1U, 0U, 0U,
        EPD_LED_ACTIVITY_NONE, 3U, 3799U) == LED_COLOR_GREEN);
    assert(led_state_compute_dual(&st, 1U, 0U, 0U,
        EPD_LED_ACTIVITY_NONE, 3U, 3800U) == LED_COLOR_GREEN);

    /* Script error/timeout: 3 red flashes (150 ms ON/OFF x 3 = 900 ms), then green */
    assert(led_state_compute_dual(&st, 1U, 0U, 0U, EPD_LED_ACTIVITY_SCR_ERROR, 2U, 2000U) == LED_COLOR_RED);
    assert(led_state_compute_dual(&st, 1U, 0U, 0U, EPD_LED_ACTIVITY_NONE, 2U, 2150U) == LED_COLOR_OFF);
    assert(led_state_compute_dual(&st, 1U, 0U, 0U, EPD_LED_ACTIVITY_NONE, 2U, 2300U) == LED_COLOR_RED);
    assert(led_state_compute_dual(&st, 1U, 0U, 0U, EPD_LED_ACTIVITY_NONE, 2U, 2450U) == LED_COLOR_OFF);
    assert(led_state_compute_dual(&st, 1U, 0U, 0U, EPD_LED_ACTIVITY_NONE, 2U, 2600U) == LED_COLOR_RED);
    assert(led_state_compute_dual(&st, 1U, 0U, 0U, EPD_LED_ACTIVITY_NONE, 2U, 2750U) == LED_COLOR_OFF);
    assert(led_state_compute_dual(&st, 1U, 0U, 0U, EPD_LED_ACTIVITY_NONE, 2U, 2900U) == LED_COLOR_GREEN);
}

int main(void)
{
    test_advertising_and_idle();
    test_phase31_patterns();
    test_phase4_script_patterns();
    printf("All LED state unit tests passed.\n");
    return 0;
}
