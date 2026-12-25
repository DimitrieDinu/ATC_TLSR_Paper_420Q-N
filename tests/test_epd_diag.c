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
           mock_delay_calls;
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

static void m_set_clk(uint8_t lvl)
{
    mock_clk_calls++;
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

int main(void)
{
    test_phase2_command_range_and_caps();
    test_phase2_acquire_release_and_reset();
    test_phase2_spi_framing_and_overflow();
    test_phase3_caps_and_continuous_cs_physical();
    test_phase31_timeout_60s_and_wraparound();
    test_phase31_dry_run_zero_phys_calls_and_256b();
    printf("All epd_diag Phase 2 + Phase 3 + Phase 3.1 unit tests passed.\n");
    return 0;
}
