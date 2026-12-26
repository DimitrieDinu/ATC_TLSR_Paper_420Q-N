#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifndef EPD_DIAG_HOST_TEST
#define EPD_DIAG_HOST_TEST
#endif
#ifndef EPD_SCRIPT_HOST_TEST
#define EPD_SCRIPT_HOST_TEST
#endif
#include "../Firmware/src/epd_diag.h"
#include "../Firmware/src/epd_script.h"

#define MAX_CAP 256

static uint8_t m_cs, m_dc, m_clk, m_mosi, m_rst, m_busy;
static uint8_t m_input_mode, m_read_bit_idx;
static uint32_t m_read_samples, m_read_samples_while_pb5_low;
static const uint8_t m_read_fixture[] = {0x5A, 0xC3};
static uint32_t m_tick;
static uint32_t m_phys_calls;
static uint32_t m_hw_write_calls, m_hw_read_calls;
static uint8_t m_hw_last_dc, m_hw_last_cmd, m_hw_last_split;
static uint32_t m_pb5_low_calls, m_pb5_float_calls, m_rel_seq, m_pb5_float_seq, m_seq;
static uint8_t m_factory_spi_active;
static uint32_t m_factory_spi_init_calls, m_factory_spi_release_calls;
static uint32_t m_factory_spi_init_seq, m_last_reset_low_seq;
static uint8_t m_pb5_low;
static uint32_t m_cs_low_edges, m_cs_high_edges;
static uint32_t m_dc_clk_high_errs;
static uint8_t m_cap[MAX_CAP];
static uint8_t m_cap_dc[MAX_CAP];
static uint32_t m_cap_len;
static uint8_t m_shreg, m_shbits, m_prev_clk;

static void reset_mock(void)
{
    m_cs = 1U; m_dc = 0U; m_clk = 0U; m_mosi = 0U; m_rst = 1U; m_busy = 0U;
    m_input_mode = 0U; m_read_bit_idx = 0U;
    m_read_samples = m_read_samples_while_pb5_low = 0U;
    m_tick = 100U;
    m_phys_calls = 0U;
    m_hw_write_calls = m_hw_read_calls = 0U;
    m_hw_last_dc = m_hw_last_cmd = m_hw_last_split = 0U;
    m_pb5_low_calls = m_pb5_float_calls = m_rel_seq = m_pb5_float_seq = m_seq = 0U;
    m_factory_spi_active = 0U;
    m_factory_spi_init_calls = m_factory_spi_release_calls = 0U;
    m_factory_spi_init_seq = m_last_reset_low_seq = 0U;
    m_pb5_low = 0U;
    m_cs_low_edges = 0U; m_cs_high_edges = 0U;
    m_dc_clk_high_errs = 0U;
    m_cap_len = 0U; m_shreg = 0U; m_shbits = 0U; m_prev_clk = 0U;
    memset(m_cap, 0, sizeof(m_cap));
    memset(m_cap_dc, 0, sizeof(m_cap_dc));
}

static void h_acq(void) { m_phys_calls++; m_cs = 1U; m_rst = 1U; m_clk = 0U; m_prev_clk = 0U; }
static void h_rel(void)
{
    /* Device cleanup disables the persistent HW SPI peripheral. */
    if (m_factory_spi_active) {
        m_factory_spi_active = 0U;
        m_factory_spi_release_calls++;
    }
    m_phys_calls++;
    m_rel_seq = ++m_seq;
}
static void h_pb5_low(void) { m_phys_calls++; m_pb5_low_calls++; m_pb5_low = 1U; ++m_seq; }
static void h_pb5_float(void) { m_phys_calls++; m_pb5_float_calls++; m_pb5_low = 0U; m_pb5_float_seq = ++m_seq; }
static void h_input(void) { m_phys_calls++; m_input_mode = 1U; }
static void h_output(uint8_t l) { m_phys_calls++; m_input_mode = 0U; m_mosi = l; }
static uint8_t h_read_mosi(void)
{
    assert(m_input_mode && m_cs == 0U);
    /* Observations at CLK LOW don't consume fixture bits. */
    if (!m_clk) { m_phys_calls++; return 0U; }
    assert(m_read_bit_idx < sizeof(m_read_fixture) * 8U);
    uint8_t bit = (uint8_t)((m_read_fixture[m_read_bit_idx / 8U] >>
                             (7U - (m_read_bit_idx % 8U))) & 1U);
    m_read_bit_idx++;
    m_read_samples++;
    if (m_pb5_low) { m_read_samples_while_pb5_low++; }
    m_phys_calls++;
    return bit;
}
static void h_cs(uint8_t l)
{
    m_phys_calls++;
    if (m_cs && !l) { m_cs_low_edges++; }
    else if (!m_cs && l) { m_cs_high_edges++; }
    m_cs = l;
}
static void h_dc(uint8_t l)
{
    m_phys_calls++;
    if (l != m_dc && m_clk != 0U) { m_dc_clk_high_errs++; }
    m_dc = l;
}
static void h_mosi(uint8_t l) { m_phys_calls++; m_mosi = l; }
static void h_rst(uint8_t l)
{
    m_phys_calls++;
    if (!l) m_last_reset_low_seq = ++m_seq;
    m_rst = l;
}
static void h_factory_init(void)
{
    assert(m_pb5_low == 1U);
    m_factory_spi_active = 1U;
    m_factory_spi_init_calls++;
    m_factory_spi_init_seq = ++m_seq;
    m_phys_calls++;
}
static void h_factory_release(void)
{
    m_factory_spi_active = 0U;
    m_factory_spi_release_calls++;
    m_phys_calls++;
}
static uint8_t h_busy(void)   { m_phys_calls++; return m_busy; }
static uint8_t h_panel_mask(void)
{
    m_phys_calls++;
    return (uint8_t)((m_busy ? 1U : 0U) | (m_rst ? 2U : 0U) |
                     (m_pb5_low ? 0U : 4U) | (m_cs ? 8U : 0U) |
                     (m_dc ? 16U : 0U) | (m_mosi ? 32U : 0U) |
                     (m_clk ? 64U : 0U));
}
static void h_dly(void)       { m_phys_calls++; }
static void h_dly_us(uint8_t u) { (void)u; m_phys_calls++; }
static uint32_t h_tick(void)  { return m_tick; }
static void h_clk(uint8_t l)
{
    m_phys_calls++;
    if (!m_prev_clk && l) {
        m_shreg = (uint8_t)((m_shreg << 1) | (m_mosi ? 1U : 0U));
        m_shbits++;
        if (m_shbits == 8U && m_cap_len < MAX_CAP) {
            m_cap[m_cap_len] = m_shreg;
            m_cap_dc[m_cap_len] = m_dc;
            m_cap_len++;
            m_shreg = 0U;
            m_shbits = 0U;
        }
    }
    m_prev_clk = l;
    m_clk = l;
}

static uint8_t h_hw_write(uint8_t dc, const uint8_t *bytes, uint8_t len)
{
    assert(bytes != 0 && len > 0U);
    assert(m_cs == 1U && m_pb5_low);
    m_phys_calls++;
    m_hw_write_calls++;
    m_hw_last_dc = dc;
    m_hw_last_cmd = bytes[0];
    return 0U;
}

static uint8_t h_hw_read(uint8_t cmd, uint8_t len, uint8_t split, uint8_t *out)
{
    uint8_t i;
    assert(m_cs == 1U && m_pb5_low);
    m_phys_calls++;
    m_hw_read_calls++;
    m_hw_last_cmd = cmd;
    m_hw_last_split = split;
    for (i = 0U; i < len; ++i) out[i] = (uint8_t)(0xA0U + i);
    return 0U;
}

static const epd_diag_hal_t mock_hal = {
    .acquire_pins_safe = h_acq,
    .release_pins_safe = h_rel,
    .set_cs = h_cs,
    .set_dc = h_dc,
    .set_clk = h_clk,
    .set_mosi = h_mosi,
    .set_reset = h_rst,
    .read_busy = h_busy,
    .delay_half_bit = h_dly,
    .delay_half_bit_us = h_dly_us,
    .get_tick = h_tick,
    .ticks_per_ms = 1U,
    .set_pb5_floating = h_pb5_float,
    .set_pb5_output_low = h_pb5_low,
    .set_mosi_input = h_input,
    .set_mosi_output = h_output,
    .read_mosi = h_read_mosi,
    .hw_spi_write = h_hw_write,
    .hw_spi_read = h_hw_read,
    .read_panel_pin_mask = h_panel_mask,
    .factory_spi_init = h_factory_init,
    .factory_spi_release = h_factory_release,
};

static uint8_t upload_script(
    epd_script_ctx_t *sctx,
    epd_diag_ctx_t *dctx,
    const uint8_t *code,
    uint16_t len,
    uint8_t use_crc)
{
    uint8_t resp[20];
    uint8_t begin[5];
    uint16_t blen = 3U;
    begin[0] = 0x41;
    begin[1] = (uint8_t)(len & 0xFFU);
    begin[2] = (uint8_t)((len >> 8) & 0xFFU);
    if (use_crc) {
        uint16_t crc = epd_script_crc16(code, len);
        begin[3] = (uint8_t)(crc & 0xFFU);
        begin[4] = (uint8_t)((crc >> 8) & 0xFFU);
        blen = 5U;
    }
    assert(epd_script_handle_command_with_hal(begin, blen, resp, sizeof(resp), sctx, dctx, &mock_hal) == 4);
    uint8_t sid = resp[1];
    uint16_t off = 0U;
    while (off < len) {
        uint8_t chunk = (uint8_t)((len - off) > EPD_SCR_MAX_APPEND ? EPD_SCR_MAX_APPEND : (len - off));
        uint8_t pkt[20];
        pkt[0] = 0x42;
        pkt[1] = sid;
        pkt[2] = (uint8_t)(off & 0xFFU);
        pkt[3] = (uint8_t)((off >> 8) & 0xFFU);
        pkt[4] = chunk;
        memcpy(&pkt[5], &code[off], chunk);
        assert(epd_script_handle_command_with_hal(pkt, (uint16_t)(5U + chunk), resp, sizeof(resp), sctx, dctx, &mock_hal) == 6);
        off = (uint16_t)(off + chunk);
    }
    return sid;
}

static void test_validation_errors(void)
{
    epd_script_ctx_t sctx;
    epd_diag_ctx_t dctx;
    uint8_t resp[20];
    epd_script_ctx_init(&sctx);
    epd_diag_ctx_init(&dctx);
    reset_mock();

    /* Unknown opcode */
    const uint8_t bad_op[] = {0x99, 0x00, 0xFF, 0x00};
    uint8_t sid = upload_script(&sctx, &dctx, bad_op, sizeof(bad_op), 0);
    uint8_t val[] = {0x43, sid};
    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 6);
    assert(resp[2] == EPD_SCR_STATE_ERROR && resp[5] == EPD_SCR_ERR_UNKNOWN_OP);

    /* Truncated instruction */
    const uint8_t trunc[] = {0x01, 0x03, 0xAA};
    sid = upload_script(&sctx, &dctx, trunc, sizeof(trunc), 0);
    val[1] = sid;
    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 6);
    assert(resp[5] == EPD_SCR_ERR_TRUNCATED);

    /* Nested CS_BEGIN */
    const uint8_t nest[] = {0x06, 0x00, 0x06, 0x00, 0x07, 0x00, 0xFF, 0x00};
    sid = upload_script(&sctx, &dctx, nest, sizeof(nest), 0);
    val[1] = sid;
    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 6);
    assert(resp[5] == EPD_SCR_ERR_CS_BALANCE && resp[3] == 2);

    /* Missing END */
    const uint8_t no_end[] = {0x01, 0x01, 0x00};
    sid = upload_script(&sctx, &dctx, no_end, sizeof(no_end), 0);
    val[1] = sid;
    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 6);
    assert(resp[5] == EPD_SCR_ERR_MISSING_END);

    /* DELAY inside CS_BEGIN..CS_END forbidden */
    const uint8_t dly_in_cs[] = {0x06, 0x00, 0x03, 0x02, 0x01, 0x00, 0x07, 0x00, 0xFF, 0x00};
    sid = upload_script(&sctx, &dctx, dly_in_cs, sizeof(dly_in_cs), 0);
    val[1] = sid;
    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 6);
    assert(resp[5] == EPD_SCR_ERR_CS_FORBIDDEN);

    /* Invalid RESET level */
    const uint8_t bad_rst[] = {0x04, 0x01, 0x02, 0xFF, 0x00};
    sid = upload_script(&sctx, &dctx, bad_rst, sizeof(bad_rst), 0);
    val[1] = sid;
    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 6);
    assert(resp[5] == EPD_DIAG_ERR_INVALID_PARAM);

    /* Idempotent retry accepted, wrong offset rejected */
    const uint8_t ok[] = {0x01, 0x01, 0x00, 0xFF, 0x00};
    sid = upload_script(&sctx, &dctx, ok, sizeof(ok), 1);
    uint8_t retry[] = {0x42, sid, 0x00, 0x00, 5, 0x01, 0x01, 0x00, 0xFF, 0x00};
    assert(epd_script_handle_command_with_hal(retry, 10, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 6);
    uint8_t bad_off[] = {0x42, sid, 0x02, 0x00, 1, 0xAA};
    assert(epd_script_handle_command_with_hal(bad_off, 6, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 2);
    assert(resp[1] == EPD_SCR_ERR_BAD_OFFSET);
}

static void test_dry_run_zero_phys_calls_and_delay(void)
{
    epd_script_ctx_t sctx;
    epd_diag_ctx_t dctx;
    uint8_t resp[20];
    epd_script_ctx_init(&sctx);
    epd_diag_ctx_init(&dctx);
    reset_mock();

    /* Example fixture: CS_BEGIN, CMD 00, DATA AA 55, CS_END, DELAY 10, WAIT_BUSY 0 50, END */
    const uint8_t code[] = {
        0x06, 0x00,
        0x01, 0x01, 0x00,
        0x02, 0x02, 0xAA, 0x55,
        0x07, 0x00,
        0x03, 0x02, 0x0A, 0x00,
        0x05, 0x03, 0x00, 0x32, 0x00,
        0xFF, 0x00
    };
    uint8_t sid = upload_script(&sctx, &dctx, code, sizeof(code), 1);
    uint8_t val[] = {0x43, sid};
    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 7);
    assert(resp[2] == EPD_SCR_STATE_VALIDATED && resp[3] == 7);

    /* Run dry-run */
    uint8_t run_dry[] = {0x44, sid, EPD_SCR_MODE_DRY_RUN};
    assert(epd_script_handle_command_with_hal(run_dry, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    assert(epd_script_ctx_blocks_resources(&sctx) == 1U);

    /* Tick 1: executes CS_BEGIN..DELAY 10 and yields WAITING */
    epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
    assert(sctx.state == EPD_SCR_STATE_WAITING && sctx.dry_cs == 1U);
    assert(sctx.dry_cs_low_edges == 1U && sctx.dry_cs_high_edges == 1U);

    /* Advance 10 ms -> WAIT_BUSY(0) simulated succeeds -> END */
    m_tick += 10U;
    epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
    assert(sctx.state == EPD_SCR_STATE_COMPLETED);
    assert(sctx.spi_bytes_sent == 3U && sctx.busy_was_simulated == 1U);

    /* STATUS reports busy_simulated flag */
    uint8_t st[] = {0x45};
    assert(epd_script_handle_command_with_hal(st, 1, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 11);
    assert((resp[10] & EPD_SCR_FLAG_BUSY_SIMULATED) != 0U);

    /* ZERO physical HAL calls throughout entire dry-run! */
    assert(m_phys_calls == 0U);
}

static void test_physical_arm_expiry_continuous_cs_and_wait_busy(void)
{
    epd_script_ctx_t sctx;
    epd_diag_ctx_t dctx;
    uint8_t resp[20];
    epd_script_ctx_init(&sctx);
    epd_diag_ctx_init(&dctx);
    reset_mock();

    const uint8_t code[] = {
        0x06, 0x00,
        0x01, 0x01, 0x12,
        0x02, 0x02, 0xAB, 0xCD,
        0x07, 0x00,
        0x05, 0x03, 0x00, 0x64, 0x00,
        0xFF, 0x00
    };
    uint8_t sid = upload_script(&sctx, &dctx, code, sizeof(code), 1);
    uint8_t val[] = {0x43, sid};
    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 7);

    /* Physical RUN without ARM rejected */
    uint8_t run_phys[] = {0x44, sid, EPD_SCR_MODE_PHYSICAL};
    assert(epd_script_handle_command_with_hal(run_phys, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 2);
    assert(resp[1] == EPD_SCR_ERR_NOT_ARMED);

    /* ARM, then expire after 10 s -> rejected */
    uint8_t arm[] = {0x44, sid, EPD_SCR_MODE_ARM_PHYSICAL};
    assert(epd_script_handle_command_with_hal(arm, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    m_tick += EPD_SCR_ARM_TIMEOUT_MS;
    assert(epd_script_handle_command_with_hal(run_phys, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 2);
    assert(resp[1] == EPD_SCR_ERR_NOT_ARMED);

    /* Re-ARM and run with BUSY=1 initially -> yields WAITING */
    m_busy = 1U;
    assert(epd_script_handle_command_with_hal(arm, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    assert(epd_script_handle_command_with_hal(run_phys, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
    assert(sctx.state == EPD_SCR_STATE_WAITING);
    assert(m_cs_low_edges == 1U && m_cs_high_edges == 1U && m_dc_clk_high_errs == 0U);
    assert(m_cap_len == 3U && m_cap[0] == 0x12 && m_cap[1] == 0xAB && m_cap[2] == 0xCD);
    assert(m_cap_dc[0] == 0 && m_cap_dc[1] == 1 && m_cap_dc[2] == 1);

    /* Clear BUSY -> completes cleanly and releases pins */
    m_busy = 0U;
    epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
    assert(sctx.state == EPD_SCR_STATE_COMPLETED && dctx.state == EPD_DIAG_STATE_IDLE);
    assert(sctx.led_event == EPD_LED_ACTIVITY_DONE_SCR);

    /* WAIT_BUSY timeout test: completed scripts must be revalidated. */
    m_busy = 1U;
    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 7);
    assert(epd_script_handle_command_with_hal(arm, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    assert(epd_script_handle_command_with_hal(run_phys, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
    m_tick += 100U;
    epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
    assert(sctx.state == EPD_SCR_STATE_ERROR && sctx.last_err == EPD_SCR_ERR_BUSY_TIMEOUT);
    assert(sctx.led_event == EPD_LED_ACTIVITY_SCR_ERROR && dctx.state == EPD_DIAG_STATE_IDLE);

    /* Revalidate ERROR state before arming another experiment. */
    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 7);
    /* Disconnect aborts running script and disarms */
    assert(epd_script_handle_command_with_hal(arm, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    epd_script_on_disconnect_with_hal(&sctx, &dctx, &mock_hal);
    assert(sctx.arm_active == 0U);
}

static void test_abort_only_while_active(void)
{
    epd_script_ctx_t sctx;
    epd_diag_ctx_t dctx;
    uint8_t resp[20];
    epd_script_ctx_init(&sctx);
    epd_diag_ctx_init(&dctx);
    reset_mock();

    const uint8_t code[] = {0x03, 0x02, 0xD0, 0x07, 0xFF, 0x00};
    uint8_t sid = upload_script(&sctx, &dctx, code, sizeof(code), 0);
    uint8_t validate[] = {EPD_SCR_CMD_VALIDATE, sid};
    uint8_t run[] = {EPD_SCR_CMD_RUN, sid, EPD_SCR_MODE_DRY_RUN};
    uint8_t abort_req[] = {EPD_SCR_CMD_ABORT, sid};

    assert(epd_script_handle_command_with_hal(validate, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 7);
    assert(epd_script_handle_command_with_hal(run, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
    assert(sctx.state == EPD_SCR_STATE_WAITING);

    /* A real mid-delay abort must cancel execution. */
    assert(epd_script_handle_command_with_hal(abort_req, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 4);
    assert(resp[0] == EPD_SCR_RSP_ABORT && resp[2] == EPD_SCR_STATE_ABORTED);
    assert(sctx.state == EPD_SCR_STATE_ABORTED && sctx.last_err == EPD_SCR_ERR_ABORTED);
    assert(m_phys_calls == 0U);

    /* A repeated ABORT must not rewrite a terminal state. */
    assert(epd_script_handle_command_with_hal(abort_req, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 2);
    assert(resp[0] == 0xFFU && resp[1] == EPD_DIAG_ERR_TX_BAD_STATE);
    assert(sctx.state == EPD_SCR_STATE_ABORTED);

    /* Explicitly revalidate after abort before starting another run. */
    assert(epd_script_handle_command_with_hal(validate, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 7);
    assert(sctx.state == EPD_SCR_STATE_VALIDATED);
    /* Run again and let it complete; then ensure ABORT cannot falsify it. */
    assert(epd_script_handle_command_with_hal(run, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
    m_tick += 2000U;
    epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
    assert(sctx.state == EPD_SCR_STATE_COMPLETED);
    uint16_t finished_pc = sctx.pc;
    uint8_t finished_instructions = sctx.inst_done;
    assert(epd_script_handle_command_with_hal(abort_req, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 2);
    assert(resp[0] == 0xFFU && resp[1] == EPD_DIAG_ERR_TX_BAD_STATE);
    assert(sctx.state == EPD_SCR_STATE_COMPLETED && sctx.last_err == EPD_DIAG_OK);
    assert(sctx.pc == finished_pc && sctx.inst_done == finished_instructions);
}


static void test_phase5c_pb5_validation_and_dry_run(void)
{
    epd_script_ctx_t sctx;
    epd_diag_ctx_t dctx;
    uint8_t resp[20];
    epd_script_ctx_init(&sctx);
    epd_diag_ctx_init(&dctx);
    reset_mock();

    const uint8_t bad_level[] = {EPD_SCR_OP_SET_PB5, 1, 2, EPD_SCR_OP_END, 0};
    uint8_t sid = upload_script(&sctx, &dctx, bad_level, sizeof(bad_level), 0);
    uint8_t validate[] = {EPD_SCR_CMD_VALIDATE, sid};
    assert(epd_script_handle_command_with_hal(validate, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 6);
    assert(resp[5] == EPD_DIAG_ERR_INVALID_PARAM);

    const uint8_t bad_cs[] = {EPD_SCR_OP_CS_BEGIN, 0,
        EPD_SCR_OP_SET_PB5, 1, EPD_DIAG_PB5_OP_DRIVE_LOW,
        EPD_SCR_OP_CS_END, 0, EPD_SCR_OP_END, 0};
    sid = upload_script(&sctx, &dctx, bad_cs, sizeof(bad_cs), 0);
    validate[1] = sid;
    assert(epd_script_handle_command_with_hal(validate, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 6);
    assert(resp[5] == EPD_SCR_ERR_CS_FORBIDDEN);

    const uint8_t init_only[] = {
        EPD_SCR_OP_SET_PB5, 1, EPD_DIAG_PB5_OP_DRIVE_LOW,
        EPD_SCR_OP_DELAY_MS, 2, 10, 0,
        EPD_SCR_OP_SET_RESET, 1, 0,
        EPD_SCR_OP_SET_RESET, 1, 1,
        EPD_SCR_OP_SPI_CMD, 1, 0x41,
        EPD_SCR_OP_SPI_DATA, 1, 0x00,
        EPD_SCR_OP_SET_PB5, 1, EPD_DIAG_PB5_OP_FLOAT,
        EPD_SCR_OP_END, 0
    };
    sid = upload_script(&sctx, &dctx, init_only, sizeof(init_only), 1);
    validate[1] = sid;
    assert(epd_script_handle_command_with_hal(validate, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 7);
    assert(resp[3] == 8U);
    uint8_t run[] = {EPD_SCR_CMD_RUN, sid, EPD_SCR_MODE_DRY_RUN};
    assert(epd_script_handle_command_with_hal(run, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
    assert(sctx.state == EPD_SCR_STATE_WAITING && m_phys_calls == 0U);
    m_tick += 10U;
    for (uint8_t i = 0; i < 10 && sctx.state != EPD_SCR_STATE_COMPLETED; ++i) {
        epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
    }
    assert(sctx.state == EPD_SCR_STATE_COMPLETED);
    assert(sctx.dry_pb5 == EPD_DIAG_PB5_STATE_FLOATING);
    assert(m_pb5_low_calls == 0U && m_pb5_float_calls == 0U && m_phys_calls == 0U);
}

static void test_phase5c_pb5_physical_cleanup(void)
{
    epd_script_ctx_t sctx;
    epd_diag_ctx_t dctx;
    uint8_t resp[20];
    epd_script_ctx_init(&sctx);
    epd_diag_ctx_init(&dctx);
    reset_mock();

    const uint8_t success[] = {
        EPD_SCR_OP_SET_PB5, 1, EPD_DIAG_PB5_OP_DRIVE_LOW,
        EPD_SCR_OP_SPI_CMD, 1, 0x41,
        EPD_SCR_OP_END, 0
    };
    uint8_t sid = upload_script(&sctx, &dctx, success, sizeof(success), 1);
    uint8_t validate[] = {EPD_SCR_CMD_VALIDATE, sid};
    uint8_t arm[] = {EPD_SCR_CMD_RUN, sid, EPD_SCR_MODE_ARM_PHYSICAL};
    uint8_t run[] = {EPD_SCR_CMD_RUN, sid, EPD_SCR_MODE_PHYSICAL};
    assert(epd_script_handle_command_with_hal(validate, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 7);
    assert(epd_script_handle_command_with_hal(run, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 2);
    assert(resp[1] == EPD_SCR_ERR_NOT_ARMED);
    assert(epd_script_handle_command_with_hal(arm, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    assert(epd_script_handle_command_with_hal(run, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    for (uint8_t i = 0; i < 10 && sctx.state != EPD_SCR_STATE_COMPLETED; ++i) {
        epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
    }
    assert(sctx.state == EPD_SCR_STATE_COMPLETED && dctx.state == EPD_DIAG_STATE_IDLE);
    assert(m_pb5_low_calls == 1U && m_pb5_float_calls == 1U && m_pb5_low == 0U);
    assert(m_rel_seq > 0U && m_pb5_float_seq > m_rel_seq);
    assert(dctx.pb5_state == EPD_DIAG_PB5_STATE_UNKNOWN);

    const uint8_t waiting[] = {
        EPD_SCR_OP_SET_PB5, 1, EPD_DIAG_PB5_OP_DRIVE_LOW,
        EPD_SCR_OP_WAIT_BUSY, 3, 1, 10, 0,
        EPD_SCR_OP_END, 0
    };
    reset_mock();
    sid = upload_script(&sctx, &dctx, waiting, sizeof(waiting), 0);
    validate[1] = arm[1] = run[1] = sid;
    assert(epd_script_handle_command_with_hal(validate, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 7);
    assert(epd_script_handle_command_with_hal(arm, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    assert(epd_script_handle_command_with_hal(run, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
    assert(sctx.state == EPD_SCR_STATE_WAITING && m_pb5_low == 1U);
    m_tick += 10U;
    epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
    assert(sctx.state == EPD_SCR_STATE_ERROR && sctx.last_err == EPD_SCR_ERR_BUSY_TIMEOUT);
    assert(m_pb5_float_calls == 1U && m_pb5_low == 0U && dctx.state == EPD_DIAG_STATE_IDLE);

    reset_mock();
    sid = upload_script(&sctx, &dctx, waiting, sizeof(waiting), 0);
    validate[1] = arm[1] = run[1] = sid;
    assert(epd_script_handle_command_with_hal(validate, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 7);
    assert(epd_script_handle_command_with_hal(arm, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    assert(epd_script_handle_command_with_hal(run, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
    assert(m_pb5_low == 1U);
    epd_script_on_disconnect_with_hal(&sctx, &dctx, &mock_hal);
    assert(sctx.state == EPD_SCR_STATE_ABORTED && m_pb5_low == 0U);
    assert(m_pb5_float_calls == 1U && dctx.state == EPD_DIAG_STATE_IDLE);

    /* A PB5 script must not touch GPIOs when a necessary HAL callback is missing. */
    epd_diag_hal_t missing = mock_hal;
    missing.set_pb5_output_low = 0;
    reset_mock();
    sid = upload_script(&sctx, &dctx, success, sizeof(success), 0);
    validate[1] = arm[1] = run[1] = sid;
    assert(epd_script_handle_command_with_hal(validate, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 7);
    assert(epd_script_handle_command_with_hal(arm, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    assert(epd_script_handle_command_with_hal(run, 3, resp, sizeof(resp), &sctx, &dctx, &missing) == 2);
    assert(resp[1] == EPD_DIAG_ERR_FORBIDDEN && m_phys_calls == 0U);
}


static void test_phase5d_inline_read_same_power_session(void)
{
    epd_script_ctx_t sctx;
    epd_diag_ctx_t dctx;
    uint8_t resp[20];
    epd_script_ctx_init(&sctx);
    epd_diag_ctx_init(&dctx);
    reset_mock();

    /* CMD41 DATA00 followed by split-CS CMD40+read while PB5 stays LOW. */
    const uint8_t code[] = {
        EPD_SCR_OP_SET_PB5, 1, EPD_DIAG_PB5_OP_DRIVE_LOW,
        EPD_SCR_OP_SPI_CMD, 1, 0x41,
        EPD_SCR_OP_SPI_DATA, 1, 0x00,
        EPD_SCR_OP_SPI_READ, 5, 2, EPD_DIAG_TYPE_DATA, 1, 0x40, EPD_DIAG_READ_CS_SPLIT,
        EPD_SCR_OP_END, 0
    };
    uint8_t sid = upload_script(&sctx, &dctx, code, sizeof(code), 1);
    uint8_t val[] = {EPD_SCR_CMD_VALIDATE, sid};
    uint8_t dry[] = {EPD_SCR_CMD_RUN, sid, EPD_SCR_MODE_DRY_RUN};
    uint8_t arm[] = {EPD_SCR_CMD_RUN, sid, EPD_SCR_MODE_ARM_PHYSICAL};
    uint8_t phys[] = {EPD_SCR_CMD_RUN, sid, EPD_SCR_MODE_PHYSICAL};
    uint8_t result[] = {EPD_SCR_CMD_READ_RESULT, sid};
    uint8_t observe[] = {EPD_SCR_CMD_READ_OBSERVE, sid};

    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 7);
    assert(resp[3] == 5U);
    assert(epd_script_handle_command_with_hal(dry, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    for (uint8_t i = 0; i < 10 && sctx.state != EPD_SCR_STATE_COMPLETED; ++i) {
        epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
    }
    assert(sctx.state == EPD_SCR_STATE_COMPLETED && m_phys_calls == 0U);
    assert(epd_script_handle_command_with_hal(result, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 8);
    assert(resp[0] == EPD_SCR_RSP_READ_RESULT && resp[4] == 2U && resp[5] == 3U);
    assert(resp[6] == 0U && resp[7] == 0U);
    assert(epd_script_handle_command_with_hal(observe, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 10);
    assert(resp[4] == 0U && resp[6] == 0xFFU && resp[7] == 0xFFU);

    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 7);
    assert(epd_script_handle_command_with_hal(arm, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    assert(epd_script_handle_command_with_hal(phys, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    assert(epd_script_handle_command_with_hal(result, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 2);
    assert(resp[1] == EPD_SCR_ERR_BUSY);
    for (uint8_t i = 0; i < 16 && sctx.state != EPD_SCR_STATE_COMPLETED; ++i) {
        epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
    }
    assert(sctx.state == EPD_SCR_STATE_COMPLETED);
    assert(m_read_samples == 16U && m_read_samples_while_pb5_low == 16U);
    assert(m_pb5_low_calls == 1U && m_pb5_float_calls == 1U && m_pb5_low == 0U);
    assert(m_input_mode == 0U && m_cs == 1U);
    assert(dctx.state == EPD_DIAG_STATE_IDLE);
    assert(epd_script_handle_command_with_hal(result, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 8);
    assert(resp[0] == EPD_SCR_RSP_READ_RESULT && resp[2] == EPD_SCR_STATE_COMPLETED);
    assert(resp[3] == EPD_SCR_MODE_PHYSICAL && resp[4] == 2U && resp[5] == 1U);
    assert(resp[6] == 0x5AU && resp[7] == 0xC3U);
    assert(epd_script_handle_command_with_hal(observe, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 10);
    assert(resp[0] == EPD_SCR_RSP_READ_OBSERVE && resp[4] == 1U);
    assert(resp[5] == EPD_DIAG_READ_CS_SPLIT && resp[6] == 0U && resp[7] == 0U);
    assert(resp[8] == 8U); /* 0x5A (4) + 0xC3 (4) high bits */
    assert(resp[9] > 0U);
    assert(sctx.led_event == EPD_LED_ACTIVITY_DONE_SCR_READ);

    /* A new BEGIN must invalidate stale physical read values. */
    const uint8_t noop[] = {EPD_SCR_OP_END, 0};
    uint8_t next_id = upload_script(&sctx, &dctx, noop, sizeof(noop), 0);
    uint8_t next_result[] = {EPD_SCR_CMD_READ_RESULT, next_id};
    assert(epd_script_handle_command_with_hal(next_result, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 6);
    assert(resp[4] == 0U && resp[5] == 0U);
}

static void test_phase5d_inline_read_rejects_bad_scripts(void)
{
    epd_script_ctx_t sctx;
    epd_diag_ctx_t dctx;
    uint8_t resp[20];
    epd_script_ctx_init(&sctx);
    epd_diag_ctx_init(&dctx);
    reset_mock();
    const uint8_t nested[] = {
        EPD_SCR_OP_CS_BEGIN, 0,
        EPD_SCR_OP_SPI_READ, 5, 2, 1, 1, 0x40, 1,
        EPD_SCR_OP_CS_END, 0, EPD_SCR_OP_END, 0
    };
    uint8_t sid = upload_script(&sctx, &dctx, nested, sizeof(nested), 0);
    uint8_t val[] = {EPD_SCR_CMD_VALIDATE, sid};
    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 6);
    assert(resp[5] == EPD_SCR_ERR_CS_FORBIDDEN);
    const uint8_t invalid[] = {EPD_SCR_OP_SPI_READ, 5, 9, 1, 1, 0x40, 1, EPD_SCR_OP_END, 0};
    sid = upload_script(&sctx, &dctx, invalid, sizeof(invalid), 0);
    val[1] = sid;
    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 6);
    assert(resp[5] == EPD_DIAG_ERR_INVALID_PARAM);

    /* The dry-run and all uploaded-only commands must make no physical reads. */
    assert(m_read_samples == 0U && m_phys_calls == 0U);
}


static void test_script_hwspi_switch_and_long_busy_timeout(void)
{
    epd_script_ctx_t sctx;
    epd_diag_ctx_t dctx;
    epd_diag_hal_t without_hw = mock_hal;
    uint8_t resp[20];
    uint8_t val[] = {EPD_SCR_CMD_VALIDATE, 0};
    uint8_t dry[] = {EPD_SCR_CMD_RUN, 0, EPD_SCR_MODE_DRY_RUN};
    uint8_t arm[] = {EPD_SCR_CMD_RUN, 0, EPD_SCR_MODE_ARM_PHYSICAL};
    uint8_t run[] = {EPD_SCR_CMD_RUN, 0, EPD_SCR_MODE_PHYSICAL};

    const uint8_t full_probe[] = {
        EPD_SCR_OP_SET_PB5, 1, EPD_DIAG_PB5_OP_DRIVE_LOW,
        EPD_SCR_OP_DELAY_MS, 2, 10, 0,
        EPD_SCR_OP_SET_RESET, 1, 0,
        EPD_SCR_OP_DELAY_MS, 2, 200, 0,
        EPD_SCR_OP_SET_RESET, 1, 1,
        EPD_SCR_OP_DELAY_MS, 2, 20, 0,
        EPD_SCR_OP_SET_RESET, 1, 0,
        EPD_SCR_OP_DELAY_MS, 2, 200, 0,
        EPD_SCR_OP_SET_RESET, 1, 1,
        EPD_SCR_OP_WAIT_BUSY, 3, 1, 0x20, 0x4E, /* 20,000ms */
        EPD_SCR_OP_SET_SPI_BACKEND, 1, EPD_SCR_SPI_HARDWARE,
        EPD_SCR_OP_SPI_CMD, 1, 0x41,
        EPD_SCR_OP_SPI_DATA, 1, 0x00,
        EPD_SCR_OP_SPI_READ, 5, 2, EPD_DIAG_TYPE_DATA, 1, 0x40, EPD_DIAG_READ_CS_SPLIT,
        EPD_SCR_OP_SET_SPI_BACKEND, 1, EPD_SCR_SPI_SOFTWARE,
        EPD_SCR_OP_END, 0
    };
    epd_script_ctx_init(&sctx);
    epd_diag_ctx_init(&dctx);
    reset_mock();
    uint8_t sid = upload_script(&sctx, &dctx, full_probe, sizeof(full_probe), 1);
    val[1] = dry[1] = arm[1] = run[1] = sid;
    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 7);
    assert(epd_script_handle_command_with_hal(dry, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
    assert(m_phys_calls == 0U && m_hw_write_calls == 0U && m_hw_read_calls == 0U);

    /* Validated dry-run can be interrupted, then revalidated for physical. */
    epd_script_on_disconnect_with_hal(&sctx, &dctx, &mock_hal);
    assert(sctx.state == EPD_SCR_STATE_ABORTED);
    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 7);
    assert(epd_script_handle_command_with_hal(arm, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    without_hw.hw_spi_write = 0;
    without_hw.hw_spi_read = 0;
    assert(epd_script_handle_command_with_hal(run, 3, resp, sizeof(resp), &sctx, &dctx, &without_hw) == 2);
    assert(resp[1] == EPD_DIAG_ERR_FORBIDDEN && m_phys_calls == 0U);
    assert(epd_script_handle_command_with_hal(run, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);

    /* Advance clock through exact firmware-side reset and wait, no BLE per pulse. */
    {
        unsigned n;
        for (n = 0U; n < 60U && sctx.state != EPD_SCR_STATE_COMPLETED; ++n) {
            epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
            if (sctx.wait_kind == 1U) {
                m_tick += (uint32_t)(sctx.wait_timeout_ticks);
            } else if (sctx.wait_kind == 2U) {
                m_busy = 1U;
            }
        }
    }
    assert(sctx.state == EPD_SCR_STATE_COMPLETED);
    assert(m_hw_write_calls == 2U && m_hw_read_calls == 1U);
    assert(m_hw_last_cmd == 0x40U && m_hw_last_split == 1U);
    assert(sctx.read_valid == 1U && sctx.read_buf[0] == 0xA0U && sctx.read_buf[1] == 0xA1U);
    assert(sctx.read_has_observation == 0U);
    assert(m_pb5_low_calls == 1U && m_pb5_float_calls == 1U && m_pb5_low == 0U);

    /* A 20s BUSY timeout is accepted and aborts safely without doing SPI. */
    epd_script_ctx_init(&sctx);
    epd_diag_ctx_init(&dctx);
    reset_mock();
    sid = upload_script(&sctx, &dctx, full_probe, sizeof(full_probe), 0);
    val[1] = arm[1] = run[1] = sid;
    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 7);
    assert(epd_script_handle_command_with_hal(arm, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    assert(epd_script_handle_command_with_hal(run, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    {
        unsigned n;
        for (n = 0U; n < 40U && sctx.wait_kind != 2U; ++n) {
            epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
            if (sctx.wait_kind == 1U) m_tick += sctx.wait_timeout_ticks;
        }
    }
    assert(sctx.wait_kind == 2U);
    m_tick += 20000U;
    epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
    assert(sctx.state == EPD_SCR_STATE_ERROR && sctx.last_err == EPD_SCR_ERR_BUSY_TIMEOUT);
    assert(m_hw_write_calls == 0U && m_hw_read_calls == 0U);
    assert(m_pb5_low_calls == 1U && m_pb5_float_calls == 1U && !m_pb5_low);
}

static void test_script_hwspi_rejects_bad_framing(void)
{
    epd_script_ctx_t sctx;
    epd_diag_ctx_t dctx;
    uint8_t resp[20];
    uint8_t val[] = {EPD_SCR_CMD_VALIDATE, 0};
    const uint8_t cs_bad[] = {
        EPD_SCR_OP_SET_SPI_BACKEND, 1, EPD_SCR_SPI_HARDWARE,
        EPD_SCR_OP_CS_BEGIN, 0, EPD_SCR_OP_CS_END, 0, EPD_SCR_OP_END, 0
    };
    const uint8_t read_bad[] = {
        EPD_SCR_OP_SET_SPI_BACKEND, 1, EPD_SCR_SPI_HARDWARE,
        EPD_SCR_OP_SPI_READ, 5, 2, 1, 0, 0x40, 0,
        EPD_SCR_OP_END, 0
    };
    const uint8_t select_bad[] = {
        EPD_SCR_OP_SET_SPI_BACKEND, 1, 2, EPD_SCR_OP_END, 0
    };
    epd_script_ctx_init(&sctx);
    epd_diag_ctx_init(&dctx);
    reset_mock();
    val[1] = upload_script(&sctx, &dctx, cs_bad, sizeof(cs_bad), 0);
    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 6);
    assert(resp[5] == EPD_SCR_ERR_CS_FORBIDDEN);
    val[1] = upload_script(&sctx, &dctx, read_bad, sizeof(read_bad), 0);
    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 6);
    assert(resp[5] == EPD_DIAG_ERR_INVALID_PARAM);
    val[1] = upload_script(&sctx, &dctx, select_bad, sizeof(select_bad), 0);
    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 6);
    assert(resp[5] == EPD_DIAG_ERR_INVALID_PARAM);
    assert(m_phys_calls == 0U);
}

static void test_script_io_trace_and_fixed_tick_timeout(void)
{
    epd_script_ctx_t sctx;
    epd_diag_ctx_t dctx;
    epd_diag_hal_t timer16 = mock_hal;
    uint8_t resp[20];
    uint8_t val[] = {EPD_SCR_CMD_VALIDATE, 0U};
    uint8_t arm[] = {EPD_SCR_CMD_RUN, 0U, EPD_SCR_MODE_ARM_PHYSICAL};
    uint8_t phys[] = {EPD_SCR_CMD_RUN, 0U, EPD_SCR_MODE_PHYSICAL};
    uint8_t rd0[] = {EPD_SCR_CMD_READ_IO_TRACE, 0U, 0U};
    uint8_t rd3[] = {EPD_SCR_CMD_READ_IO_TRACE, 0U, 3U};
    uint8_t time_req[] = {EPD_SCR_CMD_CLOCK_STATUS};
    const uint8_t code[] = {
        EPD_SCR_OP_SET_PB5, 1, 1,
        EPD_SCR_OP_SAMPLE_IO, 1, 1,       /* PB5 LOW */
        EPD_SCR_OP_SET_RESET, 1, 0,
        EPD_SCR_OP_DELAY_MS, 2, 10, 0,    /* 10 milliseconds */
        EPD_SCR_OP_SAMPLE_IO, 1, 2,       /* RESET LOW */
        EPD_SCR_OP_SET_RESET, 1, 1,
        EPD_SCR_OP_SAMPLE_IO, 1, 3,       /* RESET HIGH */
        EPD_SCR_OP_WAIT_BUSY, 3, 1, 20, 0,
        EPD_SCR_OP_END, 0
    };
    uint8_t sid;
    timer16.ticks_per_ms = 16000U;
    epd_script_ctx_init(&sctx);
    epd_diag_ctx_init(&dctx);
    reset_mock();
    sid = upload_script(&sctx, &dctx, code, sizeof(code), 1U);
    val[1] = arm[1] = phys[1] = rd0[1] = rd3[1] = sid;
    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &timer16) == 7);
    assert(epd_script_handle_command_with_hal(arm, 3, resp, sizeof(resp), &sctx, &dctx, &timer16) == 5);
    assert(epd_script_handle_command_with_hal(phys, 3, resp, sizeof(resp), &sctx, &dctx, &timer16) == 5);
    epd_script_process_with_hal(&sctx, &dctx, &timer16);
    assert(sctx.state == EPD_SCR_STATE_WAITING && sctx.io_trace_count == 1U);
    assert(sctx.io_trace[0].tag == 1U && sctx.io_trace[0].elapsed_ms == 0U);
    assert((sctx.io_trace[0].levels & 4U) == 0U); /* PB5 digital LOW */

    m_tick += 160000U; /* fixed 16 MHz timer, 10 ms */
    epd_script_process_with_hal(&sctx, &dctx, &timer16);
    assert(sctx.state == EPD_SCR_STATE_WAITING && sctx.io_trace_count == 4U);
    assert(sctx.io_trace[1].tag == 2U && (sctx.io_trace[1].levels & 2U) == 0U);
    assert(sctx.io_trace[2].tag == 3U && (sctx.io_trace[2].levels & 2U) != 0U);
    assert(sctx.io_trace[3].tag == 0xFEU);
    assert(sctx.io_trace[2].elapsed_ms == 10U);
    /* The timer telemetry is read-only and allowed while script is WAITING. */
    m_tick += 19U * 16000U;
    assert(epd_script_handle_command_with_hal(time_req, 1, resp, sizeof(resp), &sctx, &dctx, &timer16) == 13);
    assert(resp[0] == EPD_SCR_RSP_CLOCK_STATUS);
    assert(resp[3] == 0x80U && resp[4] == 0x3EU); /* 16000 ticks/ms */
    assert(resp[9] == 29U && resp[10] == 0U);
    assert(resp[11] == 19U && resp[12] == 0U);
    epd_script_process_with_hal(&sctx, &dctx, &timer16);
    assert(sctx.state == EPD_SCR_STATE_WAITING);

    m_tick += 16000U;
    epd_script_process_with_hal(&sctx, &dctx, &timer16);
    assert(sctx.state == EPD_SCR_STATE_ERROR && sctx.last_err == EPD_SCR_ERR_BUSY_TIMEOUT);
    assert(sctx.io_trace_count == 5U && sctx.io_trace[4].tag == 0xFFU);
    assert(sctx.io_trace[4].elapsed_ms == 30U);
    assert(m_pb5_low == 0U && m_pb5_float_calls == 1U && dctx.state == EPD_DIAG_STATE_IDLE);
    assert(epd_script_handle_command_with_hal(rd0, 3, resp, sizeof(resp), &sctx, &dctx, &timer16) == 18);
    assert(resp[0] == EPD_SCR_RSP_READ_IO_TRACE && resp[2] == 5U && resp[4] == 3U);
    assert(resp[6] == 1U && resp[10] == 2U && resp[14] == 3U);
    assert(epd_script_handle_command_with_hal(rd3, 3, resp, sizeof(resp), &sctx, &dctx, &timer16) == 14);
    assert(resp[6] == 0xFEU && resp[10] == 0xFFU);
    assert(epd_script_handle_command_with_hal(time_req, 1, resp, sizeof(resp), &sctx, &dctx, &timer16) == 13);
    assert(resp[9] == 30U && resp[11] == 0U);

    /* Missing pin sampler means a script cannot acquire GPIO and then fail. */
    epd_script_ctx_init(&sctx);
    epd_diag_ctx_init(&dctx);
    reset_mock();
    sid = upload_script(&sctx, &dctx, code, sizeof(code), 0U);
    val[1] = arm[1] = phys[1] = sid;
    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &timer16) == 7);
    assert(epd_script_handle_command_with_hal(arm, 3, resp, sizeof(resp), &sctx, &dctx, &timer16) == 5);
    timer16.read_panel_pin_mask = 0;
    assert(epd_script_handle_command_with_hal(phys, 3, resp, sizeof(resp), &sctx, &dctx, &timer16) == 2);
    assert(resp[1] == EPD_DIAG_ERR_FORBIDDEN && m_phys_calls == 0U);
}

static void test_script_io_trace_dry_run_and_validation(void)
{
    epd_script_ctx_t sctx;
    epd_diag_ctx_t dctx;
    uint8_t resp[20], sid;
    uint8_t val[] = {EPD_SCR_CMD_VALIDATE, 0U};
    uint8_t dry[] = {EPD_SCR_CMD_RUN, 0U, EPD_SCR_MODE_DRY_RUN};
    uint8_t trace[] = {EPD_SCR_CMD_READ_IO_TRACE, 0U, 0U};
    const uint8_t code[] = {
        EPD_SCR_OP_SAMPLE_IO, 1, 0x21, EPD_SCR_OP_END, 0
    };
    const uint8_t bad[] = {
        EPD_SCR_OP_CS_BEGIN, 0,
        EPD_SCR_OP_SAMPLE_IO, 1, 1,
        EPD_SCR_OP_CS_END, 0, EPD_SCR_OP_END, 0
    };
    epd_script_ctx_init(&sctx);
    epd_diag_ctx_init(&dctx);
    reset_mock();
    sid = upload_script(&sctx, &dctx, code, sizeof(code), 1U);
    val[1] = dry[1] = trace[1] = sid;
    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 7);
    assert(epd_script_handle_command_with_hal(dry, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
    assert(sctx.state == EPD_SCR_STATE_COMPLETED && m_phys_calls == 0U);
    assert(epd_script_handle_command_with_hal(trace, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 10);
    assert(resp[6] == 0x21U && resp[9] & 0x80U); /* simulated */
    sid = upload_script(&sctx, &dctx, bad, sizeof(bad), 0U);
    val[1] = sid;
    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 6);
    assert(resp[5] == EPD_SCR_ERR_CS_FORBIDDEN);
    assert(m_phys_calls == 0U);
}

static void test_factory_spi_pre_reset_and_abort_cleanup(void)
{
    epd_script_ctx_t sctx;
    epd_diag_ctx_t dctx;
    epd_diag_hal_t missing = mock_hal;
    uint8_t resp[20];
    uint8_t val[] = {EPD_SCR_CMD_VALIDATE, 0U};
    uint8_t dry[] = {EPD_SCR_CMD_RUN, 0U, EPD_SCR_MODE_DRY_RUN};
    uint8_t arm[] = {EPD_SCR_CMD_RUN, 0U, EPD_SCR_MODE_ARM_PHYSICAL};
    uint8_t phys[] = {EPD_SCR_CMD_RUN, 0U, EPD_SCR_MODE_PHYSICAL};
    const uint8_t code[] = {
        EPD_SCR_OP_SET_PB5, 1, 1,
        EPD_SCR_OP_DELAY_MS, 2, 10, 0,
        EPD_SCR_OP_FACTORY_SPI_SETUP, 1, 1,
        EPD_SCR_OP_SET_RESET, 1, 1,
        EPD_SCR_OP_DELAY_MS, 2, 20, 0,
        EPD_SCR_OP_SET_RESET, 1, 0,
        EPD_SCR_OP_WAIT_BUSY, 3, 1, 20, 0,
        EPD_SCR_OP_END, 0
    };
    uint8_t sid;
    epd_script_ctx_init(&sctx);
    epd_diag_ctx_init(&dctx);
    reset_mock();
    sid = upload_script(&sctx, &dctx, code, sizeof(code), 1U);
    val[1] = dry[1] = arm[1] = phys[1] = sid;
    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 7);
    assert(epd_script_handle_command_with_hal(dry, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
    assert(m_phys_calls == 0U && m_factory_spi_init_calls == 0U);
    epd_script_on_disconnect_with_hal(&sctx, &dctx, &mock_hal);

    assert(epd_script_handle_command_with_hal(val, 2, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 7);
    assert(epd_script_handle_command_with_hal(arm, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    missing.factory_spi_init = 0;
    assert(epd_script_handle_command_with_hal(phys, 3, resp, sizeof(resp), &sctx, &dctx, &missing) == 2);
    assert(resp[1] == EPD_DIAG_ERR_FORBIDDEN && m_phys_calls == 0U);
    assert(epd_script_handle_command_with_hal(phys, 3, resp, sizeof(resp), &sctx, &dctx, &mock_hal) == 5);
    epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
    assert(sctx.state == EPD_SCR_STATE_WAITING && m_factory_spi_init_calls == 0U);
    m_tick += 10U;
    epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
    assert(m_factory_spi_active == 1U && m_factory_spi_init_calls == 1U);
    assert(sctx.state == EPD_SCR_STATE_WAITING && m_factory_spi_init_seq != 0U);
    m_tick += 20U;
    epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
    assert(m_last_reset_low_seq > m_factory_spi_init_seq);
    assert(sctx.wait_kind == 2U && m_factory_spi_active);
    m_tick += 20U;
    epd_script_process_with_hal(&sctx, &dctx, &mock_hal);
    assert(sctx.state == EPD_SCR_STATE_ERROR && sctx.last_err == EPD_SCR_ERR_BUSY_TIMEOUT);
    assert(m_factory_spi_active == 0U && m_factory_spi_release_calls == 1U);
    assert(m_pb5_float_calls == 1U && !m_pb5_low);
}

int main(void)
{
    test_factory_spi_pre_reset_and_abort_cleanup();
    test_script_io_trace_dry_run_and_validation();
    test_script_io_trace_and_fixed_tick_timeout();
    test_script_hwspi_switch_and_long_busy_timeout();
    test_script_hwspi_rejects_bad_framing();
    test_validation_errors();
    test_dry_run_zero_phys_calls_and_delay();
    test_physical_arm_expiry_continuous_cs_and_wait_busy();
    test_abort_only_while_active();
    test_phase5c_pb5_validation_and_dry_run();
    test_phase5c_pb5_physical_cleanup();
    test_phase5d_inline_read_same_power_session();
    test_phase5d_inline_read_rejects_bad_scripts();
    printf("All epd_script protocol, HW-SPI, timing and IO-trace unit tests passed.\n");
    return 0;
}
