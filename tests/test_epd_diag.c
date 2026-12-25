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
static uint32_t mock_acquire_calls;
static uint32_t mock_release_calls;
static uint32_t mock_delay_calls;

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
    mock_acquire_calls = 0U;
    mock_release_calls = 0U;
    mock_delay_calls = 0U;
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
    /* Mirror target preload: CS=HIGH, RESET=HIGH, CLK=LOW, MOSI=LOW, DC=LOW */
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
}

static void m_set_cs(uint8_t lvl)
{
    if (mock_cs && !lvl) {
        cs_edges_low++;
    } else if (!mock_cs && lvl) {
        cs_edges_high++;
    }
    mock_cs = lvl;
}

static void m_set_dc(uint8_t lvl)    { mock_dc = lvl; }
static void m_set_mosi(uint8_t lvl)  { mock_mosi = lvl; }
static void m_set_reset(uint8_t lvl) { mock_reset = lvl; }
static uint8_t m_read_busy(void)     { return mock_busy_raw; }
static void m_delay(void)            { mock_delay_calls++; }

static void m_set_clk(uint8_t lvl)
{
    /* Sample MOSI on rising edge (SPI Mode 0: CPOL=0, CPHA=0) */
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
};

static void test_command_range_and_caps(void)
{
    assert(!epd_diag_is_command(0x1F));
    assert(epd_diag_is_command(0x20));
    assert(epd_diag_is_command(0x26));
    assert(!epd_diag_is_command(0x27));

    epd_diag_ctx_t ctx;
    epd_diag_ctx_init(&ctx);
    mock_reset_all();
    uint8_t resp[20] = {0};

    uint8_t caps[] = {0x20};
    uint8_t len = epd_diag_handle_command_with_hal(caps, 1, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 6);
    assert(resp[0] == 0xA0);
    assert(resp[1] == EPD_DIAG_VERSION);
    assert(resp[2] == EPD_DIAG_MAX_DATA_LEN);
    assert(resp[3] == EPD_DIAG_MAX_BYTES_PER_TICK);
    assert(resp[4] == EPD_DIAG_QUEUE_CAP);
    assert(resp[5] == EPD_DIAG_CAP_SW_SPI_MODE0_MSB);

    uint8_t bad_caps[] = {0x20, 0x00};
    len = epd_diag_handle_command_with_hal(bad_caps, 2, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 2 && resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_INVALID_LEN);
}

static void test_acquire_release_and_reset_transitions(void)
{
    epd_diag_ctx_t ctx;
    epd_diag_ctx_init(&ctx);
    mock_reset_all();
    uint8_t resp[20] = {0};

    /* Release before acquire -> NOT_ACQUIRED */
    uint8_t rel[] = {0x25};
    uint8_t len = epd_diag_handle_command_with_hal(rel, 1, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 2 && resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_NOT_ACQ);

    /* Reset before acquire -> NOT_ACQUIRED */
    uint8_t rst0[] = {0x24, 0};
    len = epd_diag_handle_command_with_hal(rst0, 2, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 2 && resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_NOT_ACQ);

    /* Acquire -> CS=1, RESET=1, CLK=0 */
    uint8_t acq[] = {0x21};
    len = epd_diag_handle_command_with_hal(acq, 1, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 3 && resp[0] == 0xA1 && resp[1] == EPD_DIAG_STATE_ACQUIRED && resp[2] == 0);
    assert(mock_acquire_calls == 1 && mock_cs == 1 && mock_reset == 1 && mock_clk == 0);

    /* Double acquire -> ALREADY_ACQUIRED */
    len = epd_diag_handle_command_with_hal(acq, 1, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 2 && resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_ALREADY_ACQ);

    /* Valid reset toggling while acquired */
    len = epd_diag_handle_command_with_hal(rst0, 2, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 3 && resp[0] == 0xA4 && resp[1] == 0 && resp[2] == 0 && mock_reset == 0);

    uint8_t rst_bad[] = {0x24, 2};
    len = epd_diag_handle_command_with_hal(rst_bad, 2, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 2 && resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_INVALID_PARAM);

    uint8_t rst1[] = {0x24, 1};
    len = epd_diag_handle_command_with_hal(rst1, 2, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 3 && resp[0] == 0xA4 && resp[1] == 1 && resp[2] == 0 && mock_reset == 1);

    /* BUSY read normalizes bitmask to 0/1 */
    mock_busy_raw = 0x02U;
    uint8_t rd_busy[] = {0x23};
    len = epd_diag_handle_command_with_hal(rd_busy, 1, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 2 && resp[0] == 0xA3 && resp[1] == 1);

    /* Release -> IDLE */
    len = epd_diag_handle_command_with_hal(rel, 1, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 3 && resp[0] == 0xA5 && resp[1] == EPD_DIAG_STATE_IDLE && resp[2] == 0);
    assert(mock_release_calls == 1);
    assert(!epd_diag_ctx_is_acquired(&ctx));
}

static void test_spi_mode0_bit_order_and_framing(void)
{
    epd_diag_ctx_t ctx;
    epd_diag_ctx_init(&ctx);
    mock_reset_all();
    uint8_t resp[20] = {0};

    uint8_t acq[] = {0x21};
    assert(epd_diag_handle_command_with_hal(acq, 1, resp, sizeof(resp), &ctx, &mock_hal) == 3);

    /* Queue 1-byte command (TYPE=0, D/C=0): 0xA5 */
    uint8_t cmd_tx[] = {0x22, EPD_DIAG_TYPE_CMD, 1, 0xA5};
    uint8_t len = epd_diag_handle_command_with_hal(cmd_tx, 4, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 4 && resp[0] == 0xA2 && resp[1] == 1 && resp[2] == EPD_DIAG_STATE_BUSY && resp[3] == 0);

    /* Queue 6-byte data (TYPE=1, D/C=1) to verify multi-tick batching (4 then 2 bytes) */
    uint8_t data_tx[] = {0x22, EPD_DIAG_TYPE_DATA, 6, 0x01, 0x80, 0x55, 0xAA, 0xF0, 0x0F};
    len = epd_diag_handle_command_with_hal(data_tx, 9, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 4 && resp[0] == 0xA2 && resp[1] == 2 && resp[2] == EPD_DIAG_STATE_BUSY && resp[3] == 0);

    /* Tick 1: completes cmd job (1 byte) */
    epd_diag_process_with_hal(&ctx, &mock_hal);
    assert(cap_count == 1 && cap_bytes[0] == 0xA5 && cap_dc[0] == 0 && cap_cs[0] == 0);
    assert(cs_edges_low == 1 && cs_edges_high == 1);
    assert(mock_clk == 0 && mock_cs == 1);

    /* Tick 2: clocks first 4 bytes of data job (CS stays LOW) */
    epd_diag_process_with_hal(&ctx, &mock_hal);
    assert(cap_count == 5 && mock_cs == 0 && ctx.state == EPD_DIAG_STATE_BUSY);

    /* Query status mid-transfer */
    uint8_t st_cmd[] = {0x26};
    len = epd_diag_handle_command_with_hal(st_cmd, 1, resp, sizeof(resp), &ctx, &mock_hal);
    assert(len == 7 && resp[0] == 0xA6 && resp[1] == EPD_DIAG_STATE_BUSY);
    assert(resp[2] == 2 && resp[3] == 1 && resp[4] == 2 && resp[5] == 1 && resp[6] == 0);

    /* Tick 3: clocks remaining 2 bytes and raises CS */
    epd_diag_process_with_hal(&ctx, &mock_hal);
    assert(cap_count == 7 && mock_cs == 1 && mock_clk == 0);
    assert(cs_edges_low == 2 && cs_edges_high == 2);
    assert(ctx.state == EPD_DIAG_STATE_ACQUIRED && ctx.completed_jobs == 2);

    uint8_t expected[] = {0xA5, 0x01, 0x80, 0x55, 0xAA, 0xF0, 0x0F};
    for (uint8_t i = 0; i < sizeof(expected); ++i) {
        assert(cap_bytes[i] == expected[i]);
        assert(cap_cs[i] == 0);
        assert(cap_dc[i] == (i == 0 ? 0 : 1));
    }
}

static void test_queue_overflow_invalid_lengths_and_disconnect(void)
{
    epd_diag_ctx_t ctx;
    epd_diag_ctx_init(&ctx);
    mock_reset_all();
    uint8_t resp[20] = {0};

    /* Queue before acquire -> NOT_ACQUIRED */
    uint8_t tx1[] = {0x22, 0, 1, 0x12};
    assert(epd_diag_handle_command_with_hal(tx1, 4, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_NOT_ACQ);

    uint8_t acq[] = {0x21};
    assert(epd_diag_handle_command_with_hal(acq, 1, resp, sizeof(resp), &ctx, &mock_hal) == 3);

    /* Invalid type */
    uint8_t bad_type[] = {0x22, 2, 1, 0x00};
    assert(epd_diag_handle_command_with_hal(bad_type, 4, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_INVALID_PARAM);

    /* Zero length & mismatched length & oversize (>17) */
    uint8_t zero_len[] = {0x22, 0, 0};
    assert(epd_diag_handle_command_with_hal(zero_len, 3, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_INVALID_LEN);

    uint8_t mismatch[] = {0x22, 0, 2, 0xAA};
    assert(epd_diag_handle_command_with_hal(mismatch, 4, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_INVALID_LEN);

    uint8_t oversize[21] = {0x22, 1, 18};
    assert(epd_diag_handle_command_with_hal(oversize, sizeof(oversize), resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_INVALID_LEN);

    /* Fill queue to capacity (4) */
    for (uint8_t i = 0; i < EPD_DIAG_QUEUE_CAP; ++i) {
        assert(epd_diag_handle_command_with_hal(tx1, 4, resp, sizeof(resp), &ctx, &mock_hal) == 4);
        assert(resp[0] == 0xA2);
    }

    /* 5th job must fail with QUEUE_FULL */
    assert(epd_diag_handle_command_with_hal(tx1, 4, resp, sizeof(resp), &ctx, &mock_hal) == 2);
    assert(resp[0] == 0xFF && resp[1] == EPD_DIAG_ERR_QUEUE_FULL);
    assert(ctx.queue_count == EPD_DIAG_QUEUE_CAP);

    /* Disconnect releases bus and discards all queued work */
    epd_diag_force_release_with_hal(&ctx, &mock_hal);
    assert(ctx.state == EPD_DIAG_STATE_IDLE);
    assert(ctx.queue_count == 0);
    assert(mock_release_calls == 1);
    assert(mock_cs == 1);

    /* Tiny response buffer returns 0 without overflow */
    uint8_t tiny[3] = {0};
    uint8_t caps[] = {0x20};
    assert(epd_diag_handle_command_with_hal(caps, 1, tiny, sizeof(tiny), &ctx, &mock_hal) == 0);
}

int main(void)
{
    test_command_range_and_caps();
    test_acquire_release_and_reset_transitions();
    test_spi_mode0_bit_order_and_framing();
    test_queue_overflow_invalid_lengths_and_disconnect();
    printf("All epd_diag unit tests passed.\n");
    return 0;
}
