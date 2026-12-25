#include <stdint.h>
#include "tl_common.h"
#include "drivers.h"
#include "stack/ble/ble.h"
#include "led.h"
#include "main.h"
#include "ble.h"

// The blue LED is on PA7, shared with SWire. Never configure or drive it.
// LEDs are active-low on this board (0 = lit, 1 = off).
#define LED_BLINK_PERIOD_MS 2000U
#define LED_BLINK_ON_MS       80U

_attribute_ram_code_ void init_led(void)
{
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
    // Do not touch the SWS/blue pin, including for "off".
    gpio_write(LED_RED, color == 1 ? 0 : 1);
    gpio_write(LED_GREEN, color == 2 ? 0 : 1);
}

_attribute_ram_code_ void led_status_process(void)
{
    if (ble_get_connected()) {
        // Connected: solid green, red off.
        set_led_color(2);
    } else {
        // Advertising: short red pulse, 2-second cycle.
        uint32_t elapsed_ms =
            (clock_time() / (CLOCK_SYS_CLOCK_HZ / 1000U))
            % LED_BLINK_PERIOD_MS;
        set_led_color(elapsed_ms < LED_BLINK_ON_MS ? 1 : 0);
    }
}
