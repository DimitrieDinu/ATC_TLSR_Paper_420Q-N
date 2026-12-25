#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define GPIO_DIAG_HOST_TEST
#include "../Firmware/src/gpio_diag.h"

/* Simple mock state for host-side protocol and access validation tests. */
static uint8_t mock_is_output[GPIO_DIAG_PIN_COUNT];
static uint8_t mock_level[GPIO_DIAG_PIN_COUNT];
static uint8_t mock_read_raw[GPIO_DIAG_PIN_COUNT];
static uint32_t mock_set_input_calls;
static uint32_t mock_set_output_low_calls;
static uint32_t mock_write_calls;
static uint32_t mock_read_calls;

static void mock_reset(void)
{
    memset(mock_is_output, 0, sizeof(mock_is_output));
    memset(mock_level, 0, sizeof(mock_level));
    memset(mock_read_raw, 0, sizeof(mock_read_raw));
    mock_set_input_calls = 0;
    mock_set_output_low_calls = 0;
    mock_write_calls = 0;
    mock_read_calls = 0;
}

static void mock_init_input(uint8_t pin_id)
{
    mock_is_output[pin_id] = 0U;
    mock_level[pin_id] = 0U;
}

static void mock_set_mode_input(uint8_t pin_id)
{
    mock_set_input_calls++;
    mock_is_output[pin_id] = 0U;
}

static void mock_set_mode_output_low(uint8_t pin_id)
{
    mock_set_output_low_calls++;
    mock_level[pin_id] = 0U;
    mock_is_output[pin_id] = 1U;
}

static void mock_write_level(uint8_t pin_id, uint8_t level)
{
    mock_write_calls++;
    mock_level[pin_id] = level;
}

static uint8_t mock_read_level(uint8_t pin_id)
{
    mock_read_calls++;
    return mock_read_raw[pin_id];
}

static const gpio_diag_hal_t mock_hal = {
    .init_input = mock_init_input,
    .set_mode_input = mock_set_mode_input,
    .set_mode_output_low = mock_set_mode_output_low,
    .write_level = mock_write_level,
    .read_level = mock_read_level,
};

static void test_command_range(void)
{
    assert(!gpio_diag_is_command(0x01));
    assert(!gpio_diag_is_command(0x02));
    assert(!gpio_diag_is_command(0x0F));
    assert(gpio_diag_is_command(0x10));
    assert(gpio_diag_is_command(0x11));
    assert(gpio_diag_is_command(0x12));
    assert(gpio_diag_is_command(0x13));
    assert(!gpio_diag_is_command(0x14));
    assert(!gpio_diag_is_command(0xFF));
}

static void test_capabilities(void)
{
    gpio_diag_state_t st = {{0}};
    uint8_t resp[20] = {0};
    mock_reset();

    uint8_t req_ok[] = {0x13};
    uint8_t len = gpio_diag_handle_command_with_hal(req_ok, sizeof(req_ok), resp, sizeof(resp), &st, &mock_hal);
    assert(len == 4);
    assert(resp[0] == 0x93 && resp[1] == 0x01 && resp[2] == 0x3F && resp[3] == 0x00);

    uint8_t req_bad[] = {0x13, 0x00};
    len = gpio_diag_handle_command_with_hal(req_bad, sizeof(req_bad), resp, sizeof(resp), &st, &mock_hal);
    assert(len == 2);
    assert(resp[0] == 0xFF && resp[1] == GPIO_DIAG_ERR_INVALID_LEN);
}

static void test_mode_and_write_validation(void)
{
    gpio_diag_state_t st = {{0}};
    uint8_t resp[20] = {0};
    mock_reset();

    /* Writing to an I/O pin before setting output mode is forbidden */
    uint8_t write_before_out[] = {0x11, GPIO_DIAG_PIN_CLK, 1};
    uint8_t len = gpio_diag_handle_command_with_hal(write_before_out, 3, resp, sizeof(resp), &st, &mock_hal);
    assert(len == 2 && resp[0] == 0xFF && resp[1] == GPIO_DIAG_ERR_FORBIDDEN);
    assert(mock_write_calls == 0);

    /* Configure all I/O pins (0,1,2,3,5) as output -> preload low */
    uint8_t io_pins[] = {0, 1, 2, 3, 5};
    for (size_t i = 0; i < sizeof(io_pins); ++i) {
        uint8_t p = io_pins[i];
        uint8_t set_out[] = {0x10, p, GPIO_DIAG_MODE_OUTPUT};
        len = gpio_diag_handle_command_with_hal(set_out, 3, resp, sizeof(resp), &st, &mock_hal);
        assert(len == 4 && resp[0] == 0x90 && resp[1] == p && resp[2] == 1 && resp[3] == 0);
        assert(mock_is_output[p] == 1 && mock_level[p] == 0);

        uint8_t wr_hi[] = {0x11, p, 1};
        len = gpio_diag_handle_command_with_hal(wr_hi, 3, resp, sizeof(resp), &st, &mock_hal);
        assert(len == 4 && resp[0] == 0x91 && resp[1] == p && resp[2] == 1 && resp[3] == 0);
        assert(mock_level[p] == 1);

        uint8_t wr_lo[] = {0x11, p, 0};
        len = gpio_diag_handle_command_with_hal(wr_lo, 3, resp, sizeof(resp), &st, &mock_hal);
        assert(len == 4 && resp[0] == 0x91 && resp[1] == p && resp[2] == 0 && resp[3] == 0);
        assert(mock_level[p] == 0);

        uint8_t set_in[] = {0x10, p, GPIO_DIAG_MODE_INPUT};
        len = gpio_diag_handle_command_with_hal(set_in, 3, resp, sizeof(resp), &st, &mock_hal);
        assert(len == 4 && resp[0] == 0x90 && resp[1] == p && resp[2] == 0 && resp[3] == 0);
        assert(mock_is_output[p] == 0);

        /* Write after switching back to input must be rejected */
        len = gpio_diag_handle_command_with_hal(wr_hi, 3, resp, sizeof(resp), &st, &mock_hal);
        assert(len == 2 && resp[0] == 0xFF && resp[1] == GPIO_DIAG_ERR_FORBIDDEN);
    }

    /* BUSY (PA1, pin 4) is input-only */
    uint8_t busy_in[] = {0x10, GPIO_DIAG_PIN_BUSY, GPIO_DIAG_MODE_INPUT};
    len = gpio_diag_handle_command_with_hal(busy_in, 3, resp, sizeof(resp), &st, &mock_hal);
    assert(len == 4 && resp[0] == 0x90 && resp[1] == 4 && resp[2] == 0 && resp[3] == 0);

    uint8_t busy_out[] = {0x10, GPIO_DIAG_PIN_BUSY, GPIO_DIAG_MODE_OUTPUT};
    len = gpio_diag_handle_command_with_hal(busy_out, 3, resp, sizeof(resp), &st, &mock_hal);
    assert(len == 2 && resp[0] == 0xFF && resp[1] == GPIO_DIAG_ERR_FORBIDDEN);

    uint8_t busy_wr[] = {0x11, GPIO_DIAG_PIN_BUSY, 1};
    len = gpio_diag_handle_command_with_hal(busy_wr, 3, resp, sizeof(resp), &st, &mock_hal);
    assert(len == 2 && resp[0] == 0xFF && resp[1] == GPIO_DIAG_ERR_FORBIDDEN);
}

static void test_invalid_params_and_lengths(void)
{
    gpio_diag_state_t st = {{0}};
    uint8_t resp[20] = {0};
    mock_reset();

    uint8_t bad_pin_mode[] = {0x10, 6, 0};
    assert(gpio_diag_handle_command_with_hal(bad_pin_mode, 3, resp, sizeof(resp), &st, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == GPIO_DIAG_ERR_INVALID_PIN);

    uint8_t bad_mode[] = {0x10, 0, 2};
    assert(gpio_diag_handle_command_with_hal(bad_mode, 3, resp, sizeof(resp), &st, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == GPIO_DIAG_ERR_INVALID_PARAM);

    uint8_t short_mode[] = {0x10, 0};
    assert(gpio_diag_handle_command_with_hal(short_mode, 2, resp, sizeof(resp), &st, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == GPIO_DIAG_ERR_INVALID_LEN);

    uint8_t long_mode[] = {0x10, 0, 0, 0};
    assert(gpio_diag_handle_command_with_hal(long_mode, 4, resp, sizeof(resp), &st, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == GPIO_DIAG_ERR_INVALID_LEN);

    uint8_t bad_pin_wr[] = {0x11, 0xFF, 1};
    assert(gpio_diag_handle_command_with_hal(bad_pin_wr, 3, resp, sizeof(resp), &st, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == GPIO_DIAG_ERR_INVALID_PIN);

    uint8_t bad_lvl[] = {0x11, 0, 2};
    assert(gpio_diag_handle_command_with_hal(bad_lvl, 3, resp, sizeof(resp), &st, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == GPIO_DIAG_ERR_INVALID_PARAM);

    uint8_t short_wr[] = {0x11, 0};
    assert(gpio_diag_handle_command_with_hal(short_wr, 2, resp, sizeof(resp), &st, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == GPIO_DIAG_ERR_INVALID_LEN);

    uint8_t bad_pin_rd[] = {0x12, 6};
    assert(gpio_diag_handle_command_with_hal(bad_pin_rd, 2, resp, sizeof(resp), &st, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == GPIO_DIAG_ERR_INVALID_PIN);

    uint8_t short_rd[] = {0x12};
    assert(gpio_diag_handle_command_with_hal(short_rd, 1, resp, sizeof(resp), &st, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == GPIO_DIAG_ERR_INVALID_LEN);

    uint8_t unknown_cmd[] = {0x14};
    assert(gpio_diag_handle_command_with_hal(unknown_cmd, 1, resp, sizeof(resp), &st, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == GPIO_DIAG_ERR_UNKNOWN_CMD);

    uint8_t empty[] = {0x00};
    assert(gpio_diag_handle_command_with_hal(empty, 0, resp, sizeof(resp), &st, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == GPIO_DIAG_ERR_INVALID_LEN);
}

static void test_read_normalization_and_buffer_bounds(void)
{
    gpio_diag_state_t st = {{0}};
    uint8_t resp[20] = {0};
    mock_reset();

    /* Telink gpio_read() returns a bitmask (e.g. 0x80 for bit 7). Ensure normalized 0/1. */
    mock_read_raw[GPIO_DIAG_PIN_CLK] = 0x80U;
    uint8_t rd_clk[] = {0x12, GPIO_DIAG_PIN_CLK};
    uint8_t len = gpio_diag_handle_command_with_hal(rd_clk, 2, resp, sizeof(resp), &st, &mock_hal);
    assert(len == 3 && resp[0] == 0x92 && resp[1] == GPIO_DIAG_PIN_CLK && resp[2] == 1);

    mock_read_raw[GPIO_DIAG_PIN_BUSY] = 0x00U;
    uint8_t rd_busy[] = {0x12, GPIO_DIAG_PIN_BUSY};
    len = gpio_diag_handle_command_with_hal(rd_busy, 2, resp, sizeof(resp), &st, &mock_hal);
    assert(len == 3 && resp[0] == 0x92 && resp[1] == GPIO_DIAG_PIN_BUSY && resp[2] == 0);

    /* Buffer too small -> returns 0 without overflowing */
    uint8_t tiny[2] = {0};
    uint8_t caps[] = {0x13};
    assert(gpio_diag_handle_command_with_hal(caps, 1, tiny, sizeof(tiny), &st, &mock_hal) == 0);
    assert(gpio_diag_handle_command_with_hal(rd_busy, 2, tiny, sizeof(tiny), &st, &mock_hal) == 0);
    assert(gpio_diag_handle_command_with_hal(caps, 1, tiny, 1, &st, &mock_hal) == 0);
}

int main(void)
{
    test_command_range();
    test_capabilities();
    test_mode_and_write_validation();
    test_invalid_params_and_lengths();
    test_read_normalization_and_buffer_bounds();
    printf("All gpio_diag unit tests passed.\n");
    return 0;
}
