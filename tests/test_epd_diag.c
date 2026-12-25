#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define EPD_DIAG_HOST_TEST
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
static uint32_t mock_acquire_calls;
static uint32_t mock_release_calls;
static uint32_t mock_delay_calls;
static uint32_t mock_dc_switches_while_clk_high;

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
    mock_delay_calls = 0U;
    mock_dc_switches_while_clk_high = 0U;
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

static void m_release(void) { mock_release_calls++; }

static void m_set_cs(uint8_t lvl)
{
    if (mock_cs && !lvl) {
        cs_edges_low++;
    } else if (!mock_cs && lvl) {
        cs_edges_high++;
    }
    mock_cs = lvl;
}

static void m_set_dc(uint8_t lvl)
{
    if (lvl != mock_dc && mock_clk != 0U) {
        mock_dc_switches_while_clk_high++;
    }
    mock_dc = lvl;
}

static void m_set_mosi(uint8_t lvl)  { mock_mosi = lvl; }
static void m_set_reset(uint8_t lvl) { mock_reset = lvl; }
static uint8_t m_read_busy(void)     { return mock_busy_raw; }
static void m_delay(void)            { mock_delay_calls++; }
static void m_delay_us(uint8_t us)   { mock_last_delay_us = us; mock_delay_calls++; }
static uint32_t m_get_tick(void)     { return mock_tick_ms; }

static void m_set_clk(uint8_t lvl)
{
    if (!prev_clk && lvl) {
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
};

/* ==================== Phase 2 regression tests ==================== */

static void test_phase2_command_range_and_caps(void)
{
    assert(!epd_diag_is_command(0x1F));
    assert(epd_diag_is_command(0x20));
    assert(epd_diag_is_command(0x26));
    assert(!epd_diag_is_command(0x27));
    assert(epd_diag_is_command(0x30));
    assert(epd_diag_is_command(0x36));
    assert(!epd_diag_is_command(0x37));

    epd_diag_ctx_t ctx;
    epd_diag_ctx_init(&ctx);
    mock_reset_all();
    uint8_t resp[20] = {0};

    uint8_t caps[] = {0x20};
    uint8_t len = epd_diag_handle_command_with_hal(caps, 1, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 6);
    assert(resp[0] == 0xA0 && resp[1] == EPD_DIAG_VERSION && resp[2] == EPD_DIAG_MAX_DATA_LEN);
    assert(resp[3] == EPD_DIAG_MAX_BYTES_PER_TICK && resp[4] == EPD_DIAG_QUEUE_CAP);
    assert(resp[5] == EPD_DIAG_CAP_SW_SPI_MODE0_MSB);

    uint8_t bad_caps[] = {0x20, 0x00};
    len = epd_diag_handle_command_with_hal(bad_caps, 2, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 2 && resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_INVALID_LEN);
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
    assert(cap_count == 1 && cap_bytes[0] == 0xA5 && cap_dc[0] == 0 && cs_edges_low == 1 && cs_edges_high == 1);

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

/* ==================== Phase 3 transaction engine tests ==================== */

static void test_phase3_caps_and_continuous_cs(void)
{
    epd_diag_ctx_t ctx;
    epd_diag_ctx_init(&ctx);
    mock_reset_all();
    uint8_t resp[20] = {0};

    uint8_t caps[] = {0x30};
    uint8_t len = epd_diag_handle_command_with_hal(caps, 1, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 10 && resp[0] == 0xB0 && resp[1] == EPD_TX_VERSION);
    assert(resp[2] == 0x00 && resp[3] == 0x01); /* 256 B */
    assert(resp[4] == EPD_TX_MAX_SEGMENTS && resp[5] == EPD_TX_MAX_APPEND);
    assert(resp[6] == EPD_DIAG_MAX_BYTES_PER_TICK && resp[7] == EPD_SPI_HALF_BIT_DEFAULT_US);
    assert(resp[8] == EPD_SPI_HALF_BIT_MIN_US && resp[9] == EPD_SPI_HALF_BIT_MAX_US);

    /* BEGIN */
    uint8_t begin[] = {0x31};
    len = epd_diag_handle_command_with_hal(begin, 1, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 4 && resp[0] == 0xB1 && resp[1] == 1 && resp[2] == EPD_TX_STATE_STAGING && resp[3] == 0);
    assert(mock_cs == 1 && cs_edges_low == 0); /* CS MUST NOT drop while staging! */

    /* APPEND cmd segment: 1 byte (0x12) */
    uint8_t app_cmd[] = {0x32, 1, EPD_DIAG_TYPE_CMD, 1, 0x12};
    len = epd_diag_handle_command_with_hal(app_cmd, 5, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 6 && resp[0] == 0xB2 && resp[1] == 1 && resp[2] == 1 && resp[3] == 1 && resp[4] == 0 && resp[5] == 0);
    assert(mock_cs == 1);

    /* APPEND data segment 1: 3 bytes */
    uint8_t app_d1[] = {0x32, 1, EPD_DIAG_TYPE_DATA, 3, 0xAA, 0x55, 0xF0};
    len = epd_diag_handle_command_with_hal(app_d1, 7, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 6 && resp[0] == 0xB2 && resp[2] == 2 && resp[3] == 4 && resp[4] == 0);

    /* APPEND data segment 2: 3 bytes */
    uint8_t app_d2[] = {0x32, 1, EPD_DIAG_TYPE_DATA, 3, 0x0F, 0x81, 0x7E};
    len = epd_diag_handle_command_with_hal(app_d2, 7, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 6 && resp[0] == 0xB2 && resp[2] == 3 && resp[3] == 7 && resp[4] == 0);

    /* COMMIT returns ACCEPTED (not COMPLETED!) */
    uint8_t commit[] = {0x33, 1};
    len = epd_diag_handle_command_with_hal(commit, 2, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 6 && resp[0] == 0xB3 && resp[1] == 1 && resp[2] == EPD_TX_STATE_ACCEPTED);
    assert(resp[3] == 7 && resp[4] == 0 && resp[5] == 0);
    assert(mock_cs == 1); /* Still not asserted inside ATT write callback! */

    /* Duplicate COMMIT rejected deterministically */
    len = epd_diag_handle_command_with_hal(commit, 2, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 2 && resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_TX_BAD_STATE);

    /* Tick 1: clocks 4 bytes (cmd + 3 data bytes), CS drops ONCE and stays LOW */
    epd_diag_process_with_hal(&ctx, &mock_hal);
    assert(cs_edges_low == 1 && cs_edges_high == 0 && mock_cs == 0);
    assert(cap_count == 4 && ctx.tx_state == EPD_TX_STATE_EXECUTING);

    /* STATUS mid-execution reports ACCEPTED=7, DONE=4 */
    uint8_t st[] = {0x34};
    len = epd_diag_handle_command_with_hal(st, 1, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 10 && resp[0] == 0xB4 && resp[1] == 1 && resp[2] == EPD_TX_STATE_EXECUTING);
    assert(resp[4] == 7 && resp[5] == 0 && resp[6] == 4 && resp[7] == 0);

    /* Tick 2: clocks remaining 3 bytes and returns CS HIGH ONCE */
    epd_diag_process_with_hal(&ctx, &mock_hal);
    assert(cs_edges_low == 1 && cs_edges_high == 1 && mock_cs == 1 && mock_clk == 0);
    assert(mock_dc_switches_while_clk_high == 0);
    assert(cap_count == 7 && ctx.tx_state == EPD_TX_STATE_COMPLETED);
    assert(ctx.tx_done_bytes == 7 && ctx.tx_total_bytes == 7);

    uint8_t expected[] = {0x12, 0xAA, 0x55, 0xF0, 0x0F, 0x81, 0x7E};
    uint8_t i;
    for (i = 0U; i < sizeof(expected); ++i) {
        assert(cap_bytes[i] == expected[i]);
        assert(cap_cs[i] == 0);
        assert(cap_dc[i] == (i == 0 ? 0 : 1));
    }
}

static void test_phase3_errors_overflow_abort_timeout_and_timing(void)
{
    epd_diag_ctx_t ctx;
    epd_diag_ctx_init(&ctx);
    mock_reset_all();
    uint8_t resp[20] = {0};

    /* Timing validation */
    uint8_t bad_lo[] = {0x36, 1};
    assert(epd_diag_handle_command_with_hal(bad_lo, 2, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_INVALID_PARAM);

    uint8_t bad_hi[] = {0x36, 51};
    assert(epd_diag_handle_command_with_hal(bad_hi, 2, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_INVALID_PARAM);

    uint8_t ok_timing[] = {0x36, 12};
    assert(epd_diag_handle_command_with_hal(ok_timing, 2, resp, sizeof(resp), &ctx, &mock_hal) == 3);
    assert(resp[0] == 0xB6 && resp[1] == 12 && resp[2] == 0);

    /* BEGIN + empty COMMIT rejected */
    uint8_t begin[] = {0x31};
    assert(epd_diag_handle_command_with_hal(begin, 1, resp, sizeof(resp), &ctx, &mock_hal) == 4);
    uint8_t tx_id = resp[1];

    uint8_t commit[] = {0x33, tx_id};
    assert(epd_diag_handle_command_with_hal(commit, 2, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_INVALID_LEN);

    /* Double BEGIN rejected */
    assert(epd_diag_handle_command_with_hal(begin, 1, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_TX_ACTIVE);

    /* Wrong TX_ID rejected */
    uint8_t wrong_id[] = {0x32, (uint8_t)(tx_id + 1U), 0, 1, 0x00};
    assert(epd_diag_handle_command_with_hal(wrong_id, 5, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_TX_BAD_ID);

    /* Phase 2 queue/reset/release blocked while Phase 3 transaction is active */
    uint8_t p2_q[] = {0x22, 0, 1, 0x00};
    assert(epd_diag_handle_command_with_hal(p2_q, 4, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_TX_BUSY);

    /* Fill 16 segments (max segments) and verify 17th overflows without corrupting count */
    uint8_t seg[] = {0x32, tx_id, EPD_DIAG_TYPE_DATA, 1, 0x5A};
    uint8_t i;
    for (i = 0U; i < EPD_TX_MAX_SEGMENTS; ++i) {
        assert(epd_diag_handle_command_with_hal(seg, 5, resp, sizeof(resp), &ctx, &mock_hal) == 6);
    }
    assert(epd_diag_handle_command_with_hal(seg, 5, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_TX_OVERFLOW);
    assert(ctx.tx_seg_count == EPD_TX_MAX_SEGMENTS);

    /* Staging timeout aborts cleanly and releases pins */
    mock_tick_ms += EPD_TX_STAGE_TIMEOUT_MS;
    epd_diag_process_with_hal(&ctx, &mock_hal);
    assert(ctx.tx_state == EPD_TX_STATE_ERROR && ctx.tx_last_status == EPD_DIAG_ERR_TX_TIMEOUT);
    assert(ctx.state == EPD_DIAG_STATE_IDLE && mock_cs == 1);

    /* New transaction: explicit ABORT mid-execution */
    assert(epd_diag_handle_command_with_hal(begin, 1, resp, sizeof(resp), &ctx, &mock_hal) == 4);
    tx_id = resp[1];
    uint8_t big[20] = {0x32, tx_id, EPD_DIAG_TYPE_DATA, 16};
    assert(epd_diag_handle_command_with_hal(big, 20, resp, sizeof(resp), &ctx, &mock_hal) == 6);
    uint8_t commit2[] = {0x33, tx_id};
    assert(epd_diag_handle_command_with_hal(commit2, 2, resp, sizeof(resp), &ctx, &mock_hal) == 6);

    epd_diag_process_with_hal(&ctx, &mock_hal);
    assert(ctx.tx_state == EPD_TX_STATE_EXECUTING && mock_cs == 0 && mock_last_delay_us == 12);

    /* Timing change blocked while executing */
    assert(epd_diag_handle_command_with_hal(ok_timing, 2, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_TX_BUSY);

    /* Explicit ABORT stops clocking, raises CS, floats pins, retains status */
    uint8_t abort_cmd[] = {0x35, tx_id};
    assert(epd_diag_handle_command_with_hal(abort_cmd, 2, resp, sizeof(resp), &ctx, &mock_hal) == 4);
    assert(resp[0] == 0xB5 && resp[1] == tx_id && resp[2] == EPD_TX_STATE_ABORTED && resp[3] == 0);
    assert(mock_cs == 1 && mock_clk == 0 && ctx.state == EPD_DIAG_STATE_IDLE);
    assert(ctx.tx_last_status == EPD_DIAG_ERR_TX_ABORTED);

    /* Tiny response buffer returns 0 without overflowing */
    uint8_t tiny[4] = {0};
    uint8_t caps[] = {0x30};
    assert(epd_diag_handle_command_with_hal(caps, 1, tiny, sizeof(tiny), &ctx, &mock_hal) == 0);
}

static void test_phase3_disconnect_mid_transfer(void)
{
    epd_diag_ctx_t ctx;
    epd_diag_ctx_init(&ctx);
    mock_reset_all();
    uint8_t resp[20] = {0};

    uint8_t begin[] = {0x31};
    assert(epd_diag_handle_command_with_hal(begin, 1, resp, sizeof(resp), &ctx, &mock_hal) == 4);
    uint8_t tx_id = resp[1];
    uint8_t seg[12] = {0x32, tx_id, EPD_DIAG_TYPE_DATA, 8, 1, 2, 3, 4, 5, 6, 7, 8};
    assert(epd_diag_handle_command_with_hal(seg, 12, resp, sizeof(resp), &ctx, &mock_hal) == 6);
    uint8_t commit[] = {0x33, tx_id};
    assert(epd_diag_handle_command_with_hal(commit, 2, resp, sizeof(resp), &ctx, &mock_hal) == 6);

    epd_diag_process_with_hal(&ctx, &mock_hal);
    assert(ctx.tx_state == EPD_TX_STATE_EXECUTING && mock_cs == 0);

    epd_diag_force_release_with_hal(&ctx, &mock_hal);
    assert(ctx.tx_state == EPD_TX_STATE_ABORTED);
    assert(ctx.tx_last_status == EPD_DIAG_ERR_TX_ABORTED);
    assert(ctx.state == EPD_DIAG_STATE_IDLE && mock_cs == 1 && mock_clk == 0);
}

int main(void)
{
    test_phase2_command_range_and_caps();
    test_phase2_acquire_release_and_reset();
    test_phase2_spi_framing_and_overflow();
    test_phase3_caps_and_continuous_cs();
    test_phase3_errors_overflow_abort_timeout_and_timing();
    test_phase3_disconnect_mid_transfer();
    printf("All epd_diag Phase 2 + Phase 3 unit tests passed.\n");
    return 0;
}
