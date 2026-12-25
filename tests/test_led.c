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

    /* Disconnected: brief red pulse in first 80 ms of every 2000 ms period */
    assert(led_state_compute(&st, 0U, EPD_LED_ACTIVITY_NONE, 0U, 0U) == LED_COLOR_RED);
    assert(led_state_compute(&st, 0U, EPD_LED_ACTIVITY_NONE, 0U, 79U) == LED_COLOR_RED);
    assert(led_state_compute(&st, 0U, EPD_LED_ACTIVITY_NONE, 0U, 80U) == LED_COLOR_OFF);
    assert(led_state_compute(&st, 0U, EPD_LED_ACTIVITY_NONE, 0U, 2000U) == LED_COLOR_RED);

    /* Connected idle: solid green */
    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_NONE, 0U, 500U) == LED_COLOR_GREEN);
}

static void test_physical_and_dry_run_execution(void)
{
    led_state_t st;
    led_state_init(&st);

    /* Physical execution: red + green simultaneously */
    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_EXEC_PHYS, 0U, 1000U) == LED_COLOR_RED_GREEN);

    /* Physical completion latch: ~500 ms red + green, then solid green */
    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_DONE_PHYS, 1U, 1000U) == LED_COLOR_RED_GREEN);
    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_NONE, 1U, 1499U) == LED_COLOR_RED_GREEN);
    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_NONE, 1U, 1500U) == LED_COLOR_GREEN);

    /* Dry-run execution: alternates red and green every 100 ms */
    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_EXEC_DRY, 1U, 2000U) == LED_COLOR_RED);
    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_EXEC_DRY, 1U, 2100U) == LED_COLOR_GREEN);

    /* Dry-run completion latch: alternates for 500 ms, then solid green */
    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_DONE_DRY, 2U, 2200U) == LED_COLOR_RED);
    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_NONE, 2U, 2300U) == LED_COLOR_GREEN);
    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_NONE, 2U, 2699U) == LED_COLOR_RED);
    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_NONE, 2U, 2700U) == LED_COLOR_GREEN);
}

static void test_error_precedence_and_disconnect(void)
{
    led_state_t st;
    led_state_init(&st);

    /* Error overrides active execution and completion latch */
    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_ERROR, 1U, 3000U) == LED_COLOR_RED);
    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_EXEC_PHYS, 1U, 3500U) == LED_COLOR_RED);
    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_NONE, 1U, 3999U) == LED_COLOR_RED);
    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_NONE, 1U, 4000U) == LED_COLOR_GREEN);

    /* Disconnect overrides error immediately and clears latches */
    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_ERROR, 2U, 5000U) == LED_COLOR_RED);
    assert(led_state_compute(&st, 0U, EPD_LED_ACTIVITY_ERROR, 2U, 5200U) == LED_COLOR_OFF);
    assert(led_state_compute(&st, 1U, EPD_LED_ACTIVITY_NONE, 2U, 5300U) == LED_COLOR_GREEN);
}

int main(void)
{
    test_advertising_and_idle();
    test_physical_and_dry_run_execution();
    test_error_precedence_and_disconnect();
    printf("All LED state unit tests passed.\n");
    return 0;
}
