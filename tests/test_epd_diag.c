#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifndef EPD_DIAG_HOST_TEST
#define EPD_DIAG_HOST_TEST
#endif
#include "../Firmware/src/epd_diag.h"

#define MAX_CAPTURE 1024

static uint8_t mock_cs;
static uint8_t mock_dc;
static uint8_t mock_clk;
static uint8_t mock_mosi;
static uint8_t mock_reset;
static uint8_t mock_busy_raw;
static uint8_t mock_last_delay_us;
static uint32_t mock_tick_ms;

/* Exact call counters for verifying dry-run isolation. */
static uint32_t mock_acquire_calls;
static uint32_t mock_release_calls;
static uint32_t mock_cs_calls;
static uint32_t mock_dc_calls;
static uint32_t mock_clk_calls;
static uint32_t mock_mosi_calls;
static uint32_t mock_reset_calls;
static uint32_t mock_busy_calls;
static uint32_t mock_delay_calls;
static uint32_t mock_dc_switches_while_clk_high;
static uint32_t mock_mosi_in_calls;
static uint32_t mock_mosi_out_calls;
static uint32_t mock_mosi_read_calls;
static uint32_t mock_pb5_float_calls;
static uint32_t mock_pb5_low_calls;
static uint32_t mock_call_seq;
static uint32_t mock_release_last_seq;
static uint32_t mock_pb5_float_last_seq;
static uint8_t mock_pb5_is_low;
static uint8_t mock_mosi_is_input;
static uint8_t mock_rx_pattern[EPD_DIAG_MAX_READ_LEN];
static uint8_t mock_rx_bit_pos;
static uint8_t mock_rx_fail_at_bit; /* 0xFF = disabled */

static uint8_t cap_bytes[MAX_CAPTURE];
static uint8_t cap_dc[MAX_CAPTURE];
static uint8_t cap_cs[MAX_CAPTURE];
static uint32_t cap_count;
static uint8_t shift_reg;
static uint8_t shift_bits;
static uint8_t prev_clk;
static uint8_t cs_edges_low;
static uint8_t cs_edges_high;

static void mock_reset_all(void)
{
    mock_cs = 1U;
    mock_dc = 0U;
    mock_clk = 0U;
    mock_mosi = 0U;
    mock_reset = 1U;
    mock_busy_raw = 0U;
    mock_last_delay_us = 0U;
    mock_tick_ms = 100U;
    mock_acquire_calls = 0U;
    mock_release_calls = 0U;
    mock_cs_calls = 0U;
    mock_dc_calls = 0U;
    mock_clk_calls = 0U;
    mock_mosi_calls = 0U;
    mock_reset_calls = 0U;
    mock_busy_calls = 0U;
    mock_delay_calls = 0U;
    mock_dc_switches_while_clk_high = 0U;
    mock_mosi_in_calls = 0U;
    mock_mosi_out_calls = 0U;
    mock_mosi_read_calls = 0U;
    mock_pb5_float_calls = 0U;
    mock_pb5_low_calls = 0U;
    mock_call_seq = 0U;
    mock_release_last_seq = 0U;
    mock_pb5_float_last_seq = 0U;
    mock_pb5_is_low = 0U;
    mock_mosi_is_input = 0U;
    mock_rx_bit_pos = 0U;
    mock_rx_fail_at_bit = 0xFFU;
    memset(mock_rx_pattern, 0, sizeof(mock_rx_pattern));
    cap_count = 0U;
    shift_reg = 0U;
    shift_bits = 0U;
    prev_clk = 0U;
    cs_edges_low = 0U;
    cs_edges_high = 0U;
    memset(cap_bytes, 0, sizeof(cap_bytes));
    memset(cap_dc, 0, sizeof(cap_dc));
    memset(cap_cs, 0, sizeof(cap_cs));
}

static uint32_t mock_total_phys_calls(void)
{
    return mock_acquire_calls + mock_release_calls +
           mock_cs_calls + mock_dc_calls + mock_clk_calls +
           mock_mosi_calls + mock_reset_calls + mock_busy_calls +
           mock_delay_calls + mock_mosi_in_calls + mock_mosi_out_calls +
           mock_mosi_read_calls + mock_pb5_float_calls + mock_pb5_low_calls;
}

static void m_acquire(void)
{
    mock_acquire_calls++;
    mock_cs = 1U;
    mock_reset = 1U;
    mock_clk = 0U;
    mock_mosi = 0U;
    mock_dc = 0U;
    prev_clk = 0U;
}

static void m_release(void)
{
    mock_release_calls++;
    mock_release_last_seq = ++mock_call_seq;
}

static void m_set_pb5_floating(void)
{
    mock_pb5_float_calls++;
    mock_pb5_float_last_seq = ++mock_call_seq;
    mock_pb5_is_low = 0U;
}

static void m_set_pb5_output_low(void)
{
    mock_pb5_low_calls++;
    ++mock_call_seq;
    mock_pb5_is_low = 1U;
}

static void m_set_cs(uint8_t lvl)
{
    mock_cs_calls++;
    if (mock_cs && !lvl) {
        cs_edges_low++;
    } else if (!mock_cs && lvl) {
        cs_edges_high++;
    }
    mock_cs = lvl;
}

static void m_set_dc(uint8_t lvl)
{
    mock_dc_calls++;
    if (lvl != mock_dc && mock_clk != 0U) {
        mock_dc_switches_while_clk_high++;
    }
    mock_dc = lvl;
}

static void m_set_mosi(uint8_t lvl)  { mock_mosi_calls++; mock_mosi = lvl; }
static void m_set_reset(uint8_t lvl) { mock_reset_calls++; mock_reset = lvl; }
static uint8_t m_read_busy(void)     { mock_busy_calls++; return mock_busy_raw; }
static void m_delay(void)            { mock_delay_calls++; }
static void m_delay_us(uint8_t us)   { mock_last_delay_us = us; mock_delay_calls++; }
static uint32_t m_get_tick(void)     { return mock_tick_ms; }

static void m_set_mosi_input(void)
{
    mock_mosi_in_calls++;
    mock_mosi_is_input = 1U;
}

static void m_set_mosi_output(uint8_t lvl)
{
    mock_mosi_out_calls++;
    mock_mosi_is_input = 0U;
    mock_mosi = lvl;
}

static uint8_t m_read_mosi(void)
{
    mock_mosi_read_calls++;
    assert(mock_mosi_is_input == 1U);
    if (mock_rx_bit_pos == mock_rx_fail_at_bit) {
        return 0xFFU; /* Inject read error */
    }
    uint8_t byte_idx = (uint8_t)(mock_rx_bit_pos / 8U);
    uint8_t bit_shift = (uint8_t)(7U - (mock_rx_bit_pos % 8U));
    mock_rx_bit_pos++;
    if (byte_idx >= EPD_DIAG_MAX_READ_LEN) {
        return 0U;
    }
    return (uint8_t)((mock_rx_pattern[byte_idx] >> bit_shift) & 1U);
}

static void m_set_clk(uint8_t lvl)
{
    mock_clk_calls++;
    if (!prev_clk && lvl && !mock_mosi_is_input) {
        shift_reg = (uint8_t)((shift_reg << 1) | (mock_mosi ? 1U : 0U));
        shift_bits++;
        if (shift_bits == 8U && cap_count < MAX_CAPTURE) {
            cap_bytes[cap_count] = shift_reg;
            cap_dc[cap_count] = mock_dc;
            cap_cs[cap_count] = mock_cs;
            cap_count++;
            shift_reg = 0U;
            shift_bits = 0U;
        }
    }
    prev_clk = lvl;
    mock_clk = lvl;
}

static const epd_diag_hal_t mock_hal = {
    .acquire_pins_safe = m_acquire,
    .release_pins_safe = m_release,
    .set_cs = m_set_cs,
    .set_dc = m_set_dc,
    .set_clk = m_set_clk,
    .set_mosi = m_set_mosi,
    .set_reset = m_set_reset,
    .read_busy = m_read_busy,
    .delay_half_bit = m_delay,
    .delay_half_bit_us = m_delay_us,
    .get_tick = m_get_tick,
    .ticks_per_ms = 1U,
    .set_mosi_input = m_set_mosi_input,
    .set_mosi_output = m_set_mosi_output,
    .read_mosi = m_read_mosi,
    .set_pb5_floating = m_set_pb5_floating,
    .set_pb5_output_low = m_set_pb5_output_low,
};

/* ==================== Phase 2 regression tests ==================== */

static void test_phase2_command_range_and_caps(void)
{
    assert(!epd_diag_is_command(0x1F));
    assert(epd_diag_is_command(0x20));
    assert(epd_diag_is_command(0x26));
    assert(epd_diag_is_command(0x27));
    assert(epd_diag_is_command(0x28));
    assert(epd_diag_is_command(0x29));
    assert(epd_diag_is_command(0x30));
    assert(epd_diag_is_command(0x36));
    assert(!epd_diag_is_command(0x37));

    epd_diag_ctx_t ctx;
    epd_diag_ctx_init(&ctx);
    mock_reset_all();
    uint8_t resp[20] = {0};

    uint8_t caps[] = {0x20};
    uint8_t len = epd_diag_handle_command_with_hal(caps, 1, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 6 && resp[0] == 0xA0 && resp[1] == EPD_DIAG_VERSION);
    assert(resp[2] == EPD_DIAG_MAX_DATA_LEN && resp[3] == EPD_DIAG_MAX_BYTES_PER_TICK);
    assert(resp[4] == EPD_DIAG_QUEUE_CAP && resp[5] == EPD_DIAG_CAP_SW_SPI_MODE0_MSB);
}

static void test_phase2_acquire_release_and_reset(void)
{
    epd_diag_ctx_t ctx;
    epd_diag_ctx_init(&ctx);
    mock_reset_all();
    uint8_t resp[20] = {0};

    uint8_t rel[] = {0x25};
    assert(epd_diag_handle_command_with_hal(rel, 1, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_NOT_ACQ);

    uint8_t acq[] = {0x21};
    assert(epd_diag_handle_command_with_hal(acq, 1, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(resp[0] == 0xA1 && resp[1] == EPD_DIAG_STATE_ACQUIRED && resp[2] == 0);
    assert(mock_cs == 1 && mock_reset == 1 && mock_clk == 0);

    assert(epd_diag_handle_command_with_hal(acq, 1, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_ALREADY_ACQ);

    uint8_t rst0[] = {0x24, 0};
    assert(epd_diag_handle_command_with_hal(rst0, 2, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(mock_reset == 0);

    uint8_t rst1[] = {0x24, 1};
    assert(epd_diag_handle_command_with_hal(rst1, 2, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(mock_reset == 1);

    mock_busy_raw = 0x02U;
    uint8_t rd_busy[] = {0x23};
    assert(epd_diag_handle_command_with_hal(rd_busy, 1, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xA3 && resp[1] == 1);

    assert(epd_diag_handle_command_with_hal(rel, 1, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(resp[0] == 0xA5 && resp[1] == EPD_DIAG_STATE_IDLE && resp[2] == 0);
    assert(mock_release_calls == 1);
}

static void test_phase2_spi_framing_and_overflow(void)
{
    epd_diag_ctx_t ctx;
    epd_diag_ctx_init(&ctx);
    mock_reset_all();
    uint8_t resp[20] = {0};

    uint8_t acq[] = {0x21};
    assert(epd_diag_handle_command_with_hal(acq, 1, resp, sizeof(resp), &ctx, &mock_hal) == 3);

    uint8_t cmd_tx[] = {0x22, EPD_DIAG_TYPE_CMD, 1, 0xA5};
    assert(epd_diag_handle_command_with_hal(cmd_tx, 4, resp, sizeof(resp), &ctx, &mock_hal) == 4);

    uint8_t data_tx[] = {0x22, EPD_DIAG_TYPE_DATA, 6, 0x01, 0x80, 0x55, 0xAA, 0xF0, 0x0F};
    assert(epd_diag_handle_command_with_hal(data_tx, 9, resp, sizeof(resp), &ctx, &mock_hal) == 4);

    epd_diag_process_with_hal(&ctx, &mock_hal);
    assert(cap_count == 1 && cap_bytes[0] == 0xA5 && cap_dc[0] == 0);

    epd_diag_process_with_hal(&ctx, &mock_hal);
    assert(cap_count == 5 && mock_cs == 0 && ctx.state == EPD_DIAG_STATE_BUSY);

    epd_diag_process_with_hal(&ctx, &mock_hal);
    assert(cap_count == 7 && mock_cs == 1 && cs_edges_low == 2 && cs_edges_high == 2);

    uint8_t tx1[] = {0x22, 0, 1, 0x12};
    uint8_t i;
    for (i = 0U; i < EPD_DIAG_QUEUE_CAP; ++i) {
        assert(epd_diag_handle_command_with_hal(tx1, 4, resp, sizeof(resp), &ctx, &mock_hal) == 4);
    }
    assert(epd_diag_handle_command_with_hal(tx1, 4, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_QUEUE_FULL);

    epd_diag_force_release_with_hal(&ctx, &mock_hal);
    assert(ctx.state == EPD_DIAG_STATE_IDLE && ctx.queue_count == 0 && mock_cs == 1);
}

/* ==================== Phase 3 physical tests ==================== */

static void test_phase3_caps_and_continuous_cs_physical(void)
{
    epd_diag_ctx_t ctx;
    epd_diag_ctx_init(&ctx);
    mock_reset_all();
    uint8_t resp[20] = {0};

    uint8_t caps[] = {0x30};
    uint8_t len = epd_diag_handle_command_with_hal(caps, 1, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 11 && resp[0] == 0xB0 && resp[1] == EPD_TX_VERSION);
    assert(resp[2] == 0x00 && resp[3] == 0x01); /* 256 B */
    assert(resp[4] == EPD_TX_MAX_SEGMENTS && resp[5] == EPD_TX_MAX_APPEND);
    assert(resp[6] == EPD_DIAG_MAX_BYTES_PER_TICK && resp[7] == EPD_SPI_HALF_BIT_DEFAULT_US);
    assert(resp[8] == EPD_SPI_HALF_BIT_MIN_US && resp[9] == EPD_SPI_HALF_BIT_MAX_US);
    assert(resp[10] == EPD_TX_CAP_DRY_RUN);

    /* Explicit physical BEGIN (31 00) */
    uint8_t begin_phys[] = {0x31, 0x00};
    len = epd_diag_handle_command_with_hal(begin_phys, 2, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 4 && resp[0] == 0xB1 && resp[1] == 1 && resp[2] == EPD_TX_STATE_STAGING && resp[3] == 0);
    assert(mock_cs == 1 && cs_edges_low == 0);

    uint8_t app_cmd[] = {0x32, 1, EPD_DIAG_TYPE_CMD, 1, 0x12};
    assert(epd_diag_handle_command_with_hal(app_cmd, 5, resp, sizeof(resp), &ctx, &mock_hal) == 6);
    uint8_t app_d1[] = {0x32, 1, EPD_DIAG_TYPE_DATA, 3, 0xAA, 0x55, 0xF0};
    assert(epd_diag_handle_command_with_hal(app_d1, 7, resp, sizeof(resp), &ctx, &mock_hal) == 6);
    uint8_t app_d2[] = {0x32, 1, EPD_DIAG_TYPE_DATA, 3, 0x0F, 0x81, 0x7E};
    assert(epd_diag_handle_command_with_hal(app_d2, 7, resp, sizeof(resp), &ctx, &mock_hal) == 6);

    uint8_t commit[] = {0x33, 1};
    assert(epd_diag_handle_command_with_hal(commit, 2, resp, sizeof(resp), &ctx, &mock_hal) == 6);
    assert(resp[0] == 0xB3 && resp[2] == EPD_TX_STATE_ACCEPTED);

    /* Duplicate COMMIT rejected */
    assert(epd_diag_handle_command_with_hal(commit, 2, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_TX_BAD_STATE);

    /* Execute across 2 ticks */
    epd_diag_process_with_hal(&ctx, &mock_hal);
    assert(cs_edges_low == 1 && cs_edges_high == 0 && mock_cs == 0 && ctx.tx_state == EPD_TX_STATE_EXECUTING);

    uint8_t st[] = {0x34};
    len = epd_diag_handle_command_with_hal(st, 1, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 11 && resp[0] == 0xB4 && resp[2] == EPD_TX_STATE_EXECUTING);
    assert(resp[4] == 7 && resp[6] == 4 && resp[10] == EPD_TX_MODE_PHYSICAL);

    epd_diag_process_with_hal(&ctx, &mock_hal);
    assert(cs_edges_low == 1 && cs_edges_high == 1 && mock_cs == 1 && mock_clk == 0);
    assert(mock_dc_switches_while_clk_high == 0 && cap_count == 7);
    assert(ctx.tx_state == EPD_TX_STATE_COMPLETED && ctx.tx_done_bytes == 7);
    assert(ctx.led_event == EPD_LED_ACTIVITY_DONE_PHYS);
}

/* ==================== Phase 3.1 timeout tests (59s, 60s, wraparound) ==================== */

static void test_phase31_timeout_60s_and_wraparound(void)
{
    epd_diag_ctx_t ctx;
    epd_diag_ctx_init(&ctx);
    mock_reset_all();
    uint8_t resp[20] = {0};

    /* Start near 32-bit wraparound */
    mock_tick_ms = 0xFFFFF000U;
    uint8_t begin[] = {0x31, 0x01};
    assert(epd_diag_handle_command_with_hal(begin, 2, resp, sizeof(resp), &ctx, &mock_hal) == 4);
    uint8_t tx_id = resp[1];

    /* 59s elapsed -> still STAGING */
    mock_tick_ms = (uint32_t)(0xFFFFF000U + 59000U);
    epd_diag_process_with_hal(&ctx, &mock_hal);
    assert(ctx.tx_state == EPD_TX_STATE_STAGING);

    /* STATUS must NOT refresh inactivity timer */
    uint8_t st[] = {0x34};
    assert(epd_diag_handle_command_with_hal(st, 1, resp, sizeof(resp), &ctx, &mock_hal) == 11);

    /* 60s elapsed across wraparound -> ERROR / TX_TIMEOUT */
    mock_tick_ms = (uint32_t)(0xFFFFF000U + 60000U);
    epd_diag_process_with_hal(&ctx, &mock_hal);
    assert(ctx.tx_state == EPD_TX_STATE_ERROR && ctx.tx_last_status == EPD_DIAG_ERR_TX_TIMEOUT);
    assert(ctx.led_event == EPD_LED_ACTIVITY_ERROR);
    assert(mock_total_phys_calls() == 0U); /* Zero physical calls in dry-run timeout! */

    /* APPEND DOES refresh timeout */
    mock_tick_ms = 1000U;
    assert(epd_diag_handle_command_with_hal(begin, 2, resp, sizeof(resp), &ctx, &mock_hal) == 4);
    tx_id = resp[1];
    mock_tick_ms = 51000U; /* 50s later */
    uint8_t app[] = {0x32, tx_id, EPD_DIAG_TYPE_CMD, 1, 0x00};
    assert(epd_diag_handle_command_with_hal(app, 5, resp, sizeof(resp), &ctx, &mock_hal) == 6);
    mock_tick_ms = 110999U; /* 59.999s after APPEND */
    epd_diag_process_with_hal(&ctx, &mock_hal);
    assert(ctx.tx_state == EPD_TX_STATE_STAGING);
    mock_tick_ms = 111000U; /* 60.000s after APPEND */
    epd_diag_process_with_hal(&ctx, &mock_hal);
    assert(ctx.tx_state == EPD_TX_STATE_ERROR && ctx.tx_last_status == EPD_DIAG_ERR_TX_TIMEOUT);
    assert(mock_total_phys_calls() == 0U);
}

/* ==================== Phase 3.1 dry-run zero-HAL-call tests ==================== */

static void test_phase31_dry_run_zero_phys_calls_and_256b(void)
{
    epd_diag_ctx_t ctx;
    epd_diag_ctx_init(&ctx);
    mock_reset_all();
    uint8_t resp[20] = {0};

    /* Invalid BEGIN mode rejected */
    uint8_t bad_mode[] = {0x31, 0x02};
    assert(epd_diag_handle_command_with_hal(bad_mode, 2, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_INVALID_PARAM);

    /* BEGIN dry-run */
    uint8_t begin_dry[] = {0x31, EPD_TX_MODE_DRY_RUN};
    assert(epd_diag_handle_command_with_hal(begin_dry, 2, resp, sizeof(resp), &ctx, &mock_hal) == 4);
    uint8_t tx_id = resp[1];
    assert(ctx.tx_mode == EPD_TX_MODE_DRY_RUN && ctx.state == EPD_DIAG_STATE_IDLE);
    assert(epd_diag_ctx_blocks_gpio(&ctx) == 1U);

    /* Conflicting Phase 2 acquire/queue/reset/release rejected during dry-run */
    uint8_t p2_acq[] = {0x21};
    uint8_t p2_q[] = {0x22, 0, 1, 0x00};
    uint8_t p2_rst[] = {0x24, 0};
    uint8_t p2_rel[] = {0x25};
    assert(epd_diag_handle_command_with_hal(p2_acq, 1, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_TX_BUSY);
    assert(epd_diag_handle_command_with_hal(p2_q, 4, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_TX_BUSY);
    assert(epd_diag_handle_command_with_hal(p2_rst, 2, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_TX_BUSY);
    assert(epd_diag_handle_command_with_hal(p2_rel, 1, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_TX_BUSY);

    /* Mode immutability: duplicate BEGIN (physical) cannot change mode */
    uint8_t begin_phys[] = {0x31, 0x00};
    assert(epd_diag_handle_command_with_hal(begin_phys, 2, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_TX_ACTIVE);
    assert(ctx.tx_mode == EPD_TX_MODE_DRY_RUN);

    /* Stage full 256 bytes: 16 segments x 16 bytes (alternating cmd/data) */
    uint8_t seg_pkt[20];
    uint8_t s;
    for (s = 0U; s < EPD_TX_MAX_SEGMENTS; ++s) {
        seg_pkt[0] = 0x32;
        seg_pkt[1] = tx_id;
        seg_pkt[2] = (s & 1U) ? EPD_DIAG_TYPE_DATA : EPD_DIAG_TYPE_CMD;
        seg_pkt[3] = 16U;
        uint8_t b;
        for (b = 0U; b < 16U; ++b) {
            seg_pkt[4U + b] = (uint8_t)(s * 16U + b);
        }
        assert(epd_diag_handle_command_with_hal(seg_pkt, 20, resp, sizeof(resp), &ctx, &mock_hal) == 6);
    }

    /* 17th segment overflows without switching mode */
    assert(epd_diag_handle_command_with_hal(seg_pkt, 20, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_TX_OVERFLOW);
    assert(ctx.tx_mode == EPD_TX_MODE_DRY_RUN);

    /* COMMIT */
    uint8_t commit[] = {0x33, tx_id};
    assert(epd_diag_handle_command_with_hal(commit, 2, resp, sizeof(resp), &ctx, &mock_hal) == 6);
    assert(resp[2] == EPD_TX_STATE_ACCEPTED && resp[3] == 0x00 && resp[4] == 0x01); /* 256 B */

    /* Execute 256 bytes in bounded 4-byte ticks (64 ticks total) */
    uint8_t ticks = 0U;
    while (ctx.tx_state != EPD_TX_STATE_COMPLETED) {
        epd_diag_process_with_hal(&ctx, &mock_hal);
        ticks++;
        assert(ticks <= 64U);
        if (ctx.tx_state == EPD_TX_STATE_EXECUTING) {
            uint8_t seq = 0U;
            assert(epd_diag_ctx_get_led_activity(&ctx, &seq) == EPD_LED_ACTIVITY_EXEC_DRY);
            assert(ctx.dry_cs == 0U);
        }
    }
    assert(ticks == 64U);
    assert(ctx.tx_done_bytes == 256U && ctx.dry_bytes == 256U);
    assert(ctx.dry_cs == 1U && ctx.dry_cs_low_edges == 1U && ctx.dry_cs_high_edges == 1U);
    assert(ctx.dry_dc_changes == 15U); /* 16 alternating segments => 15 D/C flips after seg 0 */
    assert(ctx.led_event == EPD_LED_ACTIVITY_DONE_DRY);

    /* STATUS confirms mode = dry-run (0x01) */
    uint8_t st[] = {0x34};
    assert(epd_diag_handle_command_with_hal(st, 1, resp, sizeof(resp), &ctx, &mock_hal) == 11);
    assert(resp[10] == EPD_TX_MODE_DRY_RUN);

    /* Dry-run ABORT & Disconnect */
    assert(epd_diag_handle_command_with_hal(begin_dry, 2, resp, sizeof(resp), &ctx, &mock_hal) == 4);
    tx_id = resp[1];
    uint8_t ab[] = {0x35, tx_id};
    assert(epd_diag_handle_command_with_hal(ab, 2, resp, sizeof(resp), &ctx, &mock_hal) == 4);
    assert(ctx.tx_state == EPD_TX_STATE_ABORTED);

    assert(epd_diag_handle_command_with_hal(begin_dry, 2, resp, sizeof(resp), &ctx, &mock_hal) == 4);
    epd_diag_force_release_with_hal(&ctx, &mock_hal);
    assert(ctx.tx_state == EPD_TX_STATE_ABORTED && ctx.state == EPD_DIAG_STATE_IDLE);

    /* MANDATORY ACCEPTANCE CONDITION: zero physical GPIO HAL calls across all dry-run ops */
    assert(mock_total_phys_calls() == 0U);
}

/* ==================== Phase 5A SPI readback tests ==================== */

static void test_phase5a_read_validation_and_conflicts(void)
{
    epd_diag_ctx_t ctx;
    epd_diag_ctx_init(&ctx);
    mock_reset_all();
    uint8_t resp[20] = {0};

    /* Malformed lengths: 1 byte, 6 bytes */
    uint8_t r_short[] = {0x27};
    assert(epd_diag_handle_command_with_hal(r_short, 1, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_INVALID_LEN);

    uint8_t r_long[] = {0x27, 1, 1, 0, 0x92, 0x00, 0x00};
    assert(epd_diag_handle_command_with_hal(r_long, 7, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_INVALID_LEN);

    /* Zero-length and oversized (9) rejected */
    uint8_t r_zero[] = {0x27, 0};
    assert(epd_diag_handle_command_with_hal(r_zero, 2, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_INVALID_LEN);

    uint8_t r_over[] = {0x27, 9};
    assert(epd_diag_handle_command_with_hal(r_over, 2, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_INVALID_LEN);

    /* Invalid DC and invalid MODE rejected */
    uint8_t r_bad_dc[] = {0x27, 1, 2};
    assert(epd_diag_handle_command_with_hal(r_bad_dc, 3, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_INVALID_PARAM);

    uint8_t r_bad_mode[] = {0x27, 1, 1, 2};
    assert(epd_diag_handle_command_with_hal(r_bad_mode, 4, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_INVALID_PARAM);

    /* Unsupported framing rejected before touching GPIOs. */
    uint8_t r_bad_frame[] = {0x27, 1, 1, 0, 0x92, 2};
    assert(epd_diag_handle_command_with_hal(r_bad_frame, 6, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_INVALID_PARAM);

    /* Physical read before acquire rejected */
    uint8_t r1[] = {0x27, 1};
    assert(epd_diag_handle_command_with_hal(r1, 2, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_NOT_ACQ);

    /* Ownership conflict during Phase 3 staging */
    uint8_t begin_dry[] = {0x31, 0x01};
    assert(epd_diag_handle_command_with_hal(begin_dry, 2, resp, sizeof(resp), &ctx, &mock_hal) == 4);
    assert(epd_diag_handle_command_with_hal(r1, 2, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_TX_BUSY);
    epd_diag_force_release_with_hal(&ctx, &mock_hal);

    /* Ownership conflict during Phase 2 queued write */
    uint8_t acq[] = {0x21};
    assert(epd_diag_handle_command_with_hal(acq, 1, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    uint8_t q[] = {0x22, EPD_DIAG_TYPE_CMD, 1, 0x40};
    assert(epd_diag_handle_command_with_hal(q, 4, resp, sizeof(resp), &ctx, &mock_hal) == 4);
    assert(epd_diag_handle_command_with_hal(r1, 2, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_TX_BUSY);
    assert(mock_mosi_in_calls == 0U && mock_mosi_read_calls == 0U);
}

static void test_phase5a_read_lengths_and_cmd_then_read(void)
{
    epd_diag_ctx_t ctx;
    epd_diag_ctx_init(&ctx);
    mock_reset_all();
    uint8_t resp[20] = {0};

    uint8_t acq[] = {0x21};
    assert(epd_diag_handle_command_with_hal(acq, 1, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    mock_reset_calls = 0U;

    /* 1. Valid 1-byte read */
    mock_rx_pattern[0] = 0xA5U;
    mock_rx_bit_pos = 0U;
    uint8_t r1[] = {0x27, 1};
    uint8_t len = epd_diag_handle_command_with_hal(r1, 2, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 5 && resp[0] == 0xA7 && resp[1] == 0 && resp[2] == 0 && resp[3] == 1);
    assert(resp[4] == 0xA5U);
    assert(!mock_mosi_is_input && mock_cs == 1 && mock_clk == 0 && mock_reset_calls == 0U);

    /* 2. Valid 2-byte read (e.g. CMD 0x40 temperature readback) */
    mock_reset_all();
    mock_rx_pattern[0] = 0x19U;
    mock_rx_pattern[1] = 0x80U;
    uint8_t r2[] = {0x27, 2, EPD_DIAG_TYPE_DATA, EPD_TX_MODE_PHYSICAL, 0x40U};
    len = epd_diag_handle_command_with_hal(r2, 5, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 6 && resp[0] == 0xA7 && resp[1] == 0 && resp[2] == 0 && resp[3] == 2);
    assert(resp[4] == 0x19U && resp[5] == 0x80U);
    assert(cap_count == 1 && cap_bytes[0] == 0x40U && cap_dc[0] == 0U);
    assert(cs_edges_low == 1U && cs_edges_high == 1U && mock_dc_switches_while_clk_high == 0U);
    assert(mock_dc == 0U); /* returned to idle after read */
    assert(!mock_mosi_is_input && mock_mosi_in_calls == 1U && mock_mosi_out_calls == 1U);
    assert(mock_cs == 1 && mock_clk == 0 && mock_reset_calls == 0U);

    /* 3. Valid 7-byte read (e.g. CMD 0x92 status probe) */
    mock_reset_all();
    mock_rx_pattern[0] = 0x01U; mock_rx_pattern[1] = 0x02U;
    mock_rx_pattern[2] = 0x03U; mock_rx_pattern[3] = 0xFEU;
    mock_rx_pattern[4] = 0x00U; mock_rx_pattern[5] = 0xFFU;
    mock_rx_pattern[6] = 0x5AU;
    uint8_t r7[] = {0x27, 7, EPD_DIAG_TYPE_DATA, EPD_TX_MODE_PHYSICAL, 0x92U};
    len = epd_diag_handle_command_with_hal(r7, 5, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 11 && resp[0] == 0xA7 && resp[1] == 0 && resp[2] == 0 && resp[3] == 7);
    assert(memcmp(&resp[4], mock_rx_pattern, 7) == 0);
    assert(cap_count == 1 && cap_bytes[0] == 0x92U && cap_dc[0] == 0U);
    assert(cs_edges_low == 1U && cs_edges_high == 1U && !mock_mosi_is_input && mock_cs == 1);

    /* 4. Explicit split-CS command/read framing: CS must transition twice. */
    mock_reset_all();
    mock_rx_pattern[0] = 0x3CU;
    uint8_t r_split[] = {0x27, 1, EPD_DIAG_TYPE_DATA, EPD_TX_MODE_PHYSICAL, 0x40U, EPD_DIAG_READ_CS_SPLIT};
    len = epd_diag_handle_command_with_hal(r_split, 6, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 5 && resp[4] == 0x3CU);
    assert(cap_count == 1 && cap_bytes[0] == 0x40U && cap_dc[0] == 0U);
    assert(cs_edges_low == 2U && cs_edges_high == 2U);
    assert(mock_cs == 1U && mock_clk == 0U && mock_dc == 0U && !mock_mosi_is_input);

    /* 5. Valid 8-byte max read */
    mock_reset_all();
    uint8_t pat8[8] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88};
    memcpy(mock_rx_pattern, pat8, 8);
    uint8_t r8[] = {0x27, 8};
    len = epd_diag_handle_command_with_hal(r8, 2, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 12 && resp[0] == 0xA7 && resp[1] == 0 && resp[2] == 0 && resp[3] == 8);
    assert(memcmp(&resp[4], pat8, 8) == 0);
    assert(!mock_mosi_is_input && mock_cs == 1 && mock_clk == 0 && mock_reset_calls == 0U);
}

static void test_phase5a_failure_restores_gpio_and_dry_run(void)
{
    epd_diag_ctx_t ctx;
    epd_diag_ctx_init(&ctx);
    mock_reset_all();
    uint8_t resp[20] = {0};

    /* Dry-run mode: zero physical HAL calls, even without acquire */
    uint8_t r_dry[] = {0x27, 4, EPD_DIAG_TYPE_DATA, EPD_TX_MODE_DRY_RUN, 0x92U};
    uint8_t len = epd_diag_handle_command_with_hal(r_dry, 5, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 8 && resp[0] == 0xA7 && resp[1] == 0 && resp[2] == 1 && resp[3] == 4);
    assert(resp[4] == 0 && resp[5] == 0 && resp[6] == 0 && resp[7] == 0);
    assert(mock_total_phys_calls() == 0U);
    assert(ctx.dry_cs == 1U && ctx.dry_clk == 0U);

    /* Dry-run split-CS must produce two clean CS pulses with no HAL calls. */
    uint8_t r_split_dry[] = {0x27, 1, EPD_DIAG_TYPE_DATA, EPD_TX_MODE_DRY_RUN, 0x40U, EPD_DIAG_READ_CS_SPLIT};
    uint32_t low_before = ctx.dry_cs_low_edges;
    uint32_t high_before = ctx.dry_cs_high_edges;
    len = epd_diag_handle_command_with_hal(r_split_dry, 6, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 5 && resp[0] == 0xA7 && resp[2] == EPD_TX_MODE_DRY_RUN);
    assert(ctx.dry_cs_low_edges == low_before + 2U);
    assert(ctx.dry_cs_high_edges == high_before + 2U);
    assert(ctx.dry_cs == 1U && ctx.dry_dc == 0U && mock_total_phys_calls() == 0U);

    /* Failure mid-read restores PB6 output, CLK=0, CS=1 and returns no fabricated bytes */
    uint8_t acq[] = {0x21};
    assert(epd_diag_handle_command_with_hal(acq, 1, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    mock_reset_all();
    mock_rx_fail_at_bit = 10U;
    uint8_t r_fail[] = {0x27, 3, EPD_DIAG_TYPE_DATA, EPD_TX_MODE_PHYSICAL, 0x40U};
    len = epd_diag_handle_command_with_hal(r_fail, 5, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 2 && resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_READ_FAILED);
    assert(!mock_mosi_is_input && mock_mosi_in_calls == 1U && mock_mosi_out_calls == 1U);
    assert(mock_cs == 1U && mock_clk == 0U && mock_dc == 0U && mock_reset_calls == 0U);

    /* Split-CS failure also releases pins and never returns partial data. */
    mock_reset_all();
    mock_rx_fail_at_bit = 3U;
    uint8_t r_split_fail[] = {0x27, 2, EPD_DIAG_TYPE_DATA, EPD_TX_MODE_PHYSICAL, 0x40U, EPD_DIAG_READ_CS_SPLIT};
    len = epd_diag_handle_command_with_hal(r_split_fail, 6, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 2 && resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_READ_FAILED);
    assert(cs_edges_low == 2U && cs_edges_high == 2U);
    assert(!mock_mosi_is_input && mock_cs == 1U && mock_clk == 0U && mock_dc == 0U);
}

/* ==================== Phase 5B PB5 power-control tests ==================== */

static void test_phase5b_pb5_startup_validation_and_queries(void)
{
    epd_diag_ctx_t ctx;
    mock_reset_all();
    epd_diag_ctx_init(&ctx);
    uint8_t resp[20] = {0};

    /* No PB5 changes during ordinary startup / init */
    assert(mock_total_phys_calls() == 0U);
    assert(ctx.pb5_state == EPD_DIAG_PB5_STATE_UNKNOWN);

    /* Query before acquire reports UNKNOWN (02) without touching GPIO */
    uint8_t q_pb5[] = {0x28, EPD_DIAG_PB5_OP_QUERY};
    assert(epd_diag_handle_command_with_hal(q_pb5, 2, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(resp[0] == 0xA8 && resp[1] == EPD_DIAG_OK && resp[2] == EPD_DIAG_PB5_STATE_UNKNOWN);
    assert(mock_total_phys_calls() == 0U);

    /* PB5 modifications before acquire rejected */
    uint8_t pb5_low[] = {0x28, EPD_DIAG_PB5_OP_DRIVE_LOW};
    uint8_t pb5_flt[] = {0x28, EPD_DIAG_PB5_OP_FLOAT};
    assert(epd_diag_handle_command_with_hal(pb5_low, 2, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_NOT_ACQ);
    assert(epd_diag_handle_command_with_hal(pb5_flt, 2, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_NOT_ACQ);
    assert(mock_total_phys_calls() == 0U);

    /* Malformed packet lengths and invalid OP values rejected */
    uint8_t bad_short[] = {0x28};
    uint8_t bad_long[] = {0x28, 0x01, 0x00};
    uint8_t bad_op1[] = {0x28, 0x03};
    uint8_t bad_op2[] = {0x28, 0xFF};
    assert(epd_diag_handle_command_with_hal(bad_short, 1, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_INVALID_LEN);
    assert(epd_diag_handle_command_with_hal(bad_long, 3, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_INVALID_LEN);
    assert(epd_diag_handle_command_with_hal(bad_op1, 2, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_INVALID_PARAM);
    assert(epd_diag_handle_command_with_hal(bad_op2, 2, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_INVALID_PARAM);
    assert(mock_total_phys_calls() == 0U);

    /* Acquire -> release without using 0x28 never touches PB5 */
    uint8_t acq[] = {0x21};
    uint8_t rel[] = {0x25};
    assert(epd_diag_handle_command_with_hal(acq, 1, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(epd_diag_handle_command_with_hal(q_pb5, 2, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(resp[0] == 0xA8 && resp[1] == EPD_DIAG_OK && resp[2] == EPD_DIAG_PB5_STATE_UNKNOWN);
    assert(epd_diag_handle_command_with_hal(rel, 1, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(mock_pb5_low_calls == 0U && mock_pb5_float_calls == 0U);
}

static void test_phase5b_pb5_control_conflicts_and_cleanup(void)
{
    epd_diag_ctx_t ctx;
    epd_diag_ctx_init(&ctx);
    mock_reset_all();
    uint8_t resp[20] = {0};

    uint8_t acq[] = {0x21};
    uint8_t rel[] = {0x25};
    uint8_t pb5_low[] = {0x28, EPD_DIAG_PB5_OP_DRIVE_LOW};
    uint8_t pb5_flt[] = {0x28, EPD_DIAG_PB5_OP_FLOAT};
    uint8_t pb5_qry[] = {0x28, EPD_DIAG_PB5_OP_QUERY};

    /* Acquire -> PB5 LOW -> query -> PB5 floating -> query */
    assert(epd_diag_handle_command_with_hal(acq, 1, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(epd_diag_handle_command_with_hal(pb5_low, 2, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(resp[0] == 0xA8 && resp[1] == EPD_DIAG_OK && resp[2] == EPD_DIAG_PB5_STATE_DRIVEN_LOW);
    assert(mock_pb5_low_calls == 1U && mock_pb5_float_calls == 0U && mock_pb5_is_low == 1U);

    assert(epd_diag_handle_command_with_hal(pb5_qry, 2, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(resp[0] == 0xA8 && resp[1] == EPD_DIAG_OK && resp[2] == EPD_DIAG_PB5_STATE_DRIVEN_LOW);
    assert(mock_pb5_low_calls == 1U && mock_pb5_float_calls == 0U);

    assert(epd_diag_handle_command_with_hal(pb5_flt, 2, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(resp[0] == 0xA8 && resp[1] == EPD_DIAG_OK && resp[2] == EPD_DIAG_PB5_STATE_FLOATING);
    assert(mock_pb5_float_calls == 1U && mock_pb5_is_low == 0U);

    assert(epd_diag_handle_command_with_hal(pb5_qry, 2, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(resp[0] == 0xA8 && resp[1] == EPD_DIAG_OK && resp[2] == EPD_DIAG_PB5_STATE_FLOATING);

    /* Explicit release cleans up PB5 when driven LOW, after releasing SPI/control pins */
    assert(epd_diag_handle_command_with_hal(pb5_low, 2, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(mock_pb5_is_low == 1U);
    assert(epd_diag_handle_command_with_hal(rel, 1, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(mock_pb5_float_calls == 2U && mock_pb5_is_low == 0U);
    assert(mock_release_last_seq > 0U && mock_pb5_float_last_seq > mock_release_last_seq);
    assert(epd_diag_handle_command_with_hal(pb5_qry, 2, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(resp[2] == EPD_DIAG_PB5_STATE_UNKNOWN);

    /* BLE disconnect cleans up PB5 when driven LOW */
    mock_reset_all();
    assert(epd_diag_handle_command_with_hal(acq, 1, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(epd_diag_handle_command_with_hal(pb5_low, 2, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(mock_pb5_is_low == 1U);
    epd_diag_force_release_with_hal(&ctx, &mock_hal);
    assert(ctx.state == EPD_DIAG_STATE_IDLE);
    assert(mock_pb5_float_calls == 1U && mock_pb5_is_low == 0U);
    assert(mock_pb5_float_last_seq > mock_release_last_seq);
    assert(epd_diag_handle_command_with_hal(pb5_qry, 2, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(resp[2] == EPD_DIAG_PB5_STATE_UNKNOWN);

    /* Rejected during active Phase 2 queued SPI transfer */
    mock_reset_all();
    assert(epd_diag_handle_command_with_hal(acq, 1, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    uint8_t q_cmd[] = {0x22, EPD_DIAG_TYPE_CMD, 1, 0x40};
    assert(epd_diag_handle_command_with_hal(q_cmd, 4, resp, sizeof(resp), &ctx, &mock_hal) == 4);
    assert(epd_diag_handle_command_with_hal(pb5_low, 2, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_TX_BUSY);
    assert(epd_diag_handle_command_with_hal(pb5_flt, 2, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_TX_BUSY);
    assert(mock_pb5_low_calls == 0U && mock_pb5_float_calls == 0U);
    epd_diag_force_release_with_hal(&ctx, &mock_hal);

    /* Rejected during active Phase 3 transaction (and disconnect cleans up PB5 if driven prior) */
    mock_reset_all();
    assert(epd_diag_handle_command_with_hal(acq, 1, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(epd_diag_handle_command_with_hal(pb5_low, 2, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    uint8_t begin_phys[] = {0x31, 0x00};
    assert(epd_diag_handle_command_with_hal(begin_phys, 2, resp, sizeof(resp), &ctx, &mock_hal) == 4);
    assert(epd_diag_handle_command_with_hal(pb5_flt, 2, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_TX_BUSY);
    assert(mock_pb5_float_calls == 0U && mock_pb5_is_low == 1U);
    /* Query still works without touching GPIO */
    assert(epd_diag_handle_command_with_hal(pb5_qry, 2, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(resp[2] == EPD_DIAG_PB5_STATE_DRIVEN_LOW);
    /* Disconnect aborts Phase 3 TX and restores PB5 to floating */
    epd_diag_force_release_with_hal(&ctx, &mock_hal);
    assert(ctx.tx_state == EPD_TX_STATE_ABORTED && ctx.state == EPD_DIAG_STATE_IDLE);
    assert(mock_pb5_float_calls == 1U && mock_pb5_is_low == 0U);
    assert(mock_pb5_float_last_seq > mock_release_last_seq);

    /* Rejected during Phase 3 dry-run with zero physical calls */
    mock_reset_all();
    uint8_t begin_dry[] = {0x31, EPD_TX_MODE_DRY_RUN};
    assert(epd_diag_handle_command_with_hal(begin_dry, 2, resp, sizeof(resp), &ctx, &mock_hal) == 4);
    assert(epd_diag_handle_command_with_hal(pb5_low, 2, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_TX_BUSY);
    assert(mock_total_phys_calls() == 0U);
    epd_diag_force_release_with_hal(&ctx, &mock_hal);
    assert(mock_total_phys_calls() == 0U);
}

static void test_phase5b_pb5_abort_timeout_repeats_and_edge_cases(void)
{
    epd_diag_ctx_t ctx;
    epd_diag_ctx_init(&ctx);
    mock_reset_all();
    uint8_t resp[20] = {0};

    uint8_t acq[] = {0x21};
    uint8_t pb5_low[] = {0x28, EPD_DIAG_PB5_OP_DRIVE_LOW};
    uint8_t pb5_flt[] = {0x28, EPD_DIAG_PB5_OP_FLOAT};
    uint8_t pb5_qry[] = {0x28, EPD_DIAG_PB5_OP_QUERY};
    uint8_t begin_phys[] = {0x31, EPD_TX_MODE_PHYSICAL};
    uint8_t begin_dry[] = {0x31, EPD_TX_MODE_DRY_RUN};

    /* Repeated LOW / FLOAT requests keep driver state consistent */
    assert(epd_diag_handle_command_with_hal(acq, 1, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(epd_diag_handle_command_with_hal(pb5_low, 2, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(epd_diag_handle_command_with_hal(pb5_low, 2, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(resp[0] == 0xA8 && resp[1] == EPD_DIAG_OK && resp[2] == EPD_DIAG_PB5_STATE_DRIVEN_LOW);
    assert(mock_pb5_low_calls == 2U && mock_pb5_is_low == 1U);
    assert(epd_diag_handle_command_with_hal(pb5_flt, 2, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(epd_diag_handle_command_with_hal(pb5_flt, 2, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(resp[0] == 0xA8 && resp[1] == EPD_DIAG_OK && resp[2] == EPD_DIAG_PB5_STATE_FLOATING);
    assert(mock_pb5_float_calls == 2U && mock_pb5_is_low == 0U);

    /* Explicit Phase 3 transaction ABORT (0x35) releases SPI pins first, then floats PB5 */
    mock_reset_all();
    assert(epd_diag_handle_command_with_hal(pb5_low, 2, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(epd_diag_handle_command_with_hal(begin_phys, 2, resp, sizeof(resp), &ctx, &mock_hal) == 4);
    uint8_t tx_id = resp[1];
    uint8_t abort_tx[] = {0x35, tx_id};
    assert(epd_diag_handle_command_with_hal(abort_tx, 2, resp, sizeof(resp), &ctx, &mock_hal) == 4);
    assert(ctx.tx_state == EPD_TX_STATE_ABORTED && ctx.state == EPD_DIAG_STATE_IDLE);
    assert(mock_pb5_float_calls == 1U && mock_pb5_is_low == 0U);
    assert(mock_release_last_seq > 0U && mock_pb5_float_last_seq > mock_release_last_seq);
    assert(epd_diag_handle_command_with_hal(pb5_qry, 2, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(resp[2] == EPD_DIAG_PB5_STATE_UNKNOWN);

    /* Phase 3 physical staging timeout (60 s) releases SPI pins first, then floats PB5 */
    mock_reset_all();
    mock_tick_ms = 500U;
    assert(epd_diag_handle_command_with_hal(acq, 1, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(epd_diag_handle_command_with_hal(pb5_low, 2, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(epd_diag_handle_command_with_hal(begin_phys, 2, resp, sizeof(resp), &ctx, &mock_hal) == 4);
    mock_tick_ms = 500U + EPD_TX_STAGE_TIMEOUT_MS;
    epd_diag_process_with_hal(&ctx, &mock_hal);
    assert(ctx.tx_state == EPD_TX_STATE_ERROR && ctx.tx_last_status == EPD_DIAG_ERR_TX_TIMEOUT);
    assert(ctx.state == EPD_DIAG_STATE_IDLE);
    assert(mock_pb5_float_calls == 1U && mock_pb5_is_low == 0U);
    assert(mock_release_last_seq > 0U && mock_pb5_float_last_seq > mock_release_last_seq);

    /* Disconnect during a dry-run TX started AFTER acquire + PB5 LOW still cleans up PB5 */
    mock_reset_all();
    assert(epd_diag_handle_command_with_hal(acq, 1, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(epd_diag_handle_command_with_hal(pb5_low, 2, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(epd_diag_handle_command_with_hal(begin_dry, 2, resp, sizeof(resp), &ctx, &mock_hal) == 4);
    assert(mock_pb5_is_low == 1U && ctx.tx_mode == EPD_TX_MODE_DRY_RUN);
    epd_diag_force_release_with_hal(&ctx, &mock_hal);
    assert(ctx.tx_state == EPD_TX_STATE_ABORTED && ctx.state == EPD_DIAG_STATE_IDLE);
    assert(mock_pb5_float_calls == 1U && mock_pb5_is_low == 0U);
    assert(mock_release_last_seq > 0U && mock_pb5_float_last_seq > mock_release_last_seq);
    assert(epd_diag_handle_command_with_hal(pb5_qry, 2, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(resp[2] == EPD_DIAG_PB5_STATE_UNKNOWN);

    /* Null PB5 HAL callbacks fail with FF 03 and leave pb5_state unchanged */
    epd_diag_hal_t no_pb5_hal = mock_hal;
    no_pb5_hal.set_pb5_floating = 0;
    no_pb5_hal.set_pb5_output_low = 0;
    mock_reset_all();
    assert(epd_diag_handle_command_with_hal(acq, 1, resp, sizeof(resp), &ctx, &no_pb5_hal) == 3);
    assert(epd_diag_handle_command_with_hal(pb5_low, 2, resp, sizeof(resp), &ctx, &no_pb5_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_FORBIDDEN);
    assert(ctx.pb5_state == EPD_DIAG_PB5_STATE_UNKNOWN);
    assert(epd_diag_handle_command_with_hal(pb5_flt, 2, resp, sizeof(resp), &ctx, &no_pb5_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_FORBIDDEN);
    assert(ctx.pb5_state == EPD_DIAG_PB5_STATE_UNKNOWN);
}

static void test_hw_spi_probe_dispatch_and_safety(void)
{
    epd_diag_ctx_t ctx;
    uint8_t resp[20] = {0};
    uint8_t query[] = {0x29, 0x00};
    uint8_t write[] = {0x29, 0x01, 0x00, 0x01, 0x41};
    uint8_t read[] = {0x29, 0x02, 0x40, 0x02, 0x01};
    uint8_t acquire[] = {0x21};
    uint8_t release[] = {0x25};
    epd_diag_ctx_init(&ctx);
    mock_reset_all();

    /* Host fixture has no hardware SPI backend; must never issue GPIO calls. */
    assert(epd_diag_handle_command_with_hal(query, 2, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(resp[0] == 0xA9 && resp[1] == 0 && resp[2] == 0);
    assert(mock_total_phys_calls() == 0);
    assert(epd_diag_handle_command_with_hal(write, 5, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xff && resp[1] == EPD_DIAG_ERR_NOT_ACQ);
    assert(epd_diag_handle_command_with_hal(acquire, 1, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(epd_diag_handle_command_with_hal(write, 5, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xff && resp[1] == EPD_DIAG_ERR_FORBIDDEN);
    assert(epd_diag_handle_command_with_hal(read, 5, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xff && resp[1] == EPD_DIAG_ERR_FORBIDDEN);
    assert(epd_diag_handle_command_with_hal(release, 1, resp, sizeof(resp), &ctx, &mock_hal) == 3);
}

int main(void)
{
    test_phase2_command_range_and_caps();
    test_hw_spi_probe_dispatch_and_safety();
    test_phase2_acquire_release_and_reset();
    test_phase2_spi_framing_and_overflow();
    test_phase3_caps_and_continuous_cs_physical();
    test_phase31_timeout_60s_and_wraparound();
    test_phase31_dry_run_zero_phys_calls_and_256b();
    test_phase5a_read_validation_and_conflicts();
    test_phase5a_read_lengths_and_cmd_then_read();
    test_phase5a_failure_restores_gpio_and_dry_run();
    test_phase5b_pb5_startup_validation_and_queries();
    test_phase5b_pb5_control_conflicts_and_cleanup();
    test_phase5b_pb5_abort_timeout_repeats_and_edge_cases();
    printf("All epd_diag Phase 2 + Phase 3 + Phase 3.1 + Phase 5A + Phase 5B unit tests passed.\n");
    return 0;
}
