#include "epd_diag.h"

#ifndef EPD_DIAG_HOST_TEST
#include "tl_common.h"
#include "app_config.h"
#include "drivers.h"
#include "drivers/8258/gpio_8258.h"
#include "epd_script.h"
#include "epd_panel_io.h"
#include "gpio_diag.h"

/*
 * Canonical verified Hanshow 420Q-N EPD GPIO mapping.
 * Normal diagnostics use SW SPI. The opt-in HW SPI probe uses group
 * B6B7D2D7 only transiently, reclaims PB7 as GPIO D/C, and restores SW GPIO.
 * DO NOT touch PA7 (SWire), PB4/PD3 (LEDs), PC5 (unverified enable), or NFC pins.
 */
#define Q420_EPD_CLK     GPIO_PD7
#define Q420_EPD_MOSI    GPIO_PB6
#define Q420_EPD_DC      GPIO_PB7
#define Q420_EPD_RESET   GPIO_PD4
#define Q420_EPD_BUSY    GPIO_PA1 /* Input only */
#define Q420_EPD_CS      GPIO_PD2
#define Q420_EPD_PWR_PB5 GPIO_PB5 /* Opt-in power-control (active-low in factory) */
#endif

static uint8_t epd_diag_error(uint8_t *resp, uint8_t resp_max_len, uint8_t code)
{
    if (resp == 0 || resp_max_len < 2U) {
        return 0U;
    }
    resp[0] = EPD_DIAG_RSP_ERROR;
    resp[1] = code;
    return 2U;
}

static void epd_diag_set_led_event(epd_diag_ctx_t *ctx, uint8_t event)
{
    ctx->led_event = event;
    ctx->led_event_seq++;
}

static void epd_diag_clear_queue(epd_diag_ctx_t *ctx)
{
    ctx->queue_head = 0U;
    ctx->queue_tail = 0U;
    ctx->queue_count = 0U;
    ctx->active_started = 0U;
    ctx->active_offset = 0U;
}

static void epd_diag_clear_tx_buffer(epd_diag_ctx_t *ctx)
{
    ctx->tx_seg_count = 0U;
    ctx->tx_cur_seg = 0U;
    ctx->tx_seg_offset = 0U;
    ctx->tx_total_bytes = 0U;
    ctx->tx_done_bytes = 0U;
}

static void epd_diag_reset_dry_run_state(epd_diag_ctx_t *ctx)
{
    ctx->dry_cs = 1U;
    ctx->dry_dc = 0U;
    ctx->dry_clk = 0U;
    ctx->dry_mosi = 0U;
    ctx->dry_bytes = 0U;
    ctx->dry_dc_changes = 0U;
    ctx->dry_cs_low_edges = 0U;
    ctx->dry_cs_high_edges = 0U;
}

static void epd_diag_delay_half(const epd_diag_ctx_t *ctx, const epd_diag_hal_t *hal)
{
    if (hal->delay_half_bit_us != 0) {
        hal->delay_half_bit_us(ctx->spi_half_bit_us);
    } else if (hal->delay_half_bit != 0) {
        hal->delay_half_bit();
    }
}

static uint8_t epd_diag_pending_bytes(const epd_diag_ctx_t *ctx)
{
    uint16_t total = 0U;
    uint8_t i;
    for (i = 0U; i < ctx->queue_count; ++i) {
        uint8_t idx = (uint8_t)((ctx->queue_tail + i) % EPD_DIAG_QUEUE_CAP);
        total = (uint16_t)(total + ctx->queue[idx].len);
    }
    if (ctx->active_started && ctx->queue_count > 0U && total >= ctx->active_offset) {
        total = (uint16_t)(total - ctx->active_offset);
    }
    return (total > 255U) ? 255U : (uint8_t)total;
}

static void epd_diag_spi_write_byte_msb(
    uint8_t byte,
    const epd_diag_ctx_t *ctx,
    const epd_diag_hal_t *hal)
{
    /* SPI Mode 0 (CPOL=0, CPHA=0), MSB-first */
    uint8_t mask;
    for (mask = 0x80U; mask != 0U; mask >>= 1) {
        hal->set_clk(0U);
        hal->set_mosi((byte & mask) ? 1U : 0U);
        epd_diag_delay_half(ctx, hal);
        hal->set_clk(1U);
        epd_diag_delay_half(ctx, hal);
    }
    hal->set_clk(0U);
}

/* Completely hardware-isolated dry-run byte simulation (zero HAL calls). */
static void epd_diag_dry_run_set_cs(epd_diag_ctx_t *ctx, uint8_t level)
{
    if (ctx->dry_cs && !level) {
        ctx->dry_cs_low_edges++;
    } else if (!ctx->dry_cs && level) {
        ctx->dry_cs_high_edges++;
    }
    ctx->dry_cs = level ? 1U : 0U;
}

static void epd_diag_dry_run_set_dc(epd_diag_ctx_t *ctx, uint8_t level)
{
    uint8_t norm = level ? 1U : 0U;
    if (norm != ctx->dry_dc) {
        ctx->dry_dc_changes++;
    }
    ctx->dry_dc = norm;
}

static void epd_diag_dry_run_write_byte_msb(epd_diag_ctx_t *ctx, uint8_t byte)
{
    uint8_t mask;
    for (mask = 0x80U; mask != 0U; mask >>= 1) {
        ctx->dry_clk = 0U;
        ctx->dry_mosi = (byte & mask) ? 1U : 0U;
        ctx->dry_clk = 1U;
    }
    ctx->dry_clk = 0U;
    ctx->dry_bytes++;
}

void epd_diag_spi_write_byte_phys(
    uint8_t byte,
    const epd_diag_ctx_t *ctx,
    const epd_diag_hal_t *hal)
{
    epd_diag_spi_write_byte_msb(byte, ctx, hal);
}

uint8_t epd_diag_spi_read_frame_phys_observed(
    uint8_t has_cmd,
    uint8_t cmd_byte,
    uint8_t dc,
    uint8_t rx_len,
    uint8_t framing,
    uint8_t *out_buf,
    const epd_diag_ctx_t *ctx,
    const epd_diag_hal_t *hal,
    epd_diag_spi_read_observation_t *observation)
{
    if (observation != 0) {
        observation->sda_before_clocks = 0xFFU;
        observation->sda_after_clocks = 0xFFU;
        observation->ones_count = 0U;
        observation->transitions = 0U;
    }
    if (ctx == 0 || hal == 0 || out_buf == 0) {
        return EPD_DIAG_ERR_INVALID_PARAM;
    }
    if (rx_len == 0U || rx_len > EPD_DIAG_MAX_READ_LEN) {
        return EPD_DIAG_ERR_INVALID_LEN;
    }
    if (dc != EPD_DIAG_TYPE_CMD && dc != EPD_DIAG_TYPE_DATA) {
        return EPD_DIAG_ERR_INVALID_PARAM;
    }
    if ((framing != EPD_DIAG_READ_CS_CONTINUOUS && framing != EPD_DIAG_READ_CS_SPLIT) ||
        (framing == EPD_DIAG_READ_CS_SPLIT && !has_cmd)) {
        return EPD_DIAG_ERR_INVALID_PARAM;
    }
    if (hal->set_mosi_input == 0 || hal->set_mosi_output == 0 || hal->read_mosi == 0) {
        return EPD_DIAG_ERR_FORBIDDEN;
    }

    uint8_t status = EPD_DIAG_OK;

    hal->set_clk(0U);
    if (has_cmd) {
        hal->set_dc(0U);
        hal->set_cs(0U);
        epd_diag_spi_write_byte_msb(cmd_byte, ctx, hal);
        if (framing == EPD_DIAG_READ_CS_SPLIT) {
            /* Factory read helpers end their command phase before data read. */
            hal->set_clk(0U);
            hal->set_cs(1U);
        }
    }

    /* Release SDA before selecting read phase to avoid bus contention.
     * CS is still high for split mode and for bare reads. */
    if (!has_cmd || framing == EPD_DIAG_READ_CS_SPLIT) {
        hal->set_clk(0U);
    }
    hal->set_mosi_input();
    hal->set_dc(dc ? 1U : 0U);
    if (!has_cmd || framing == EPD_DIAG_READ_CS_SPLIT) {
        hal->set_cs(0U);
    }
    epd_diag_delay_half(ctx, hal);
    uint8_t previous_sample = 0U;
    uint8_t samples_seen = 0U;
    if (observation != 0) {
        observation->sda_before_clocks = hal->read_mosi();
        if (observation->sda_before_clocks > 1U) {
            status = EPD_DIAG_ERR_READ_FAILED;
        }
    }

    uint8_t i;
    for (i = 0U; i < rx_len && status == EPD_DIAG_OK; ++i) {
        uint8_t val = 0U;
        uint8_t bit_idx;
        for (bit_idx = 0U; bit_idx < 8U; ++bit_idx) {
            hal->set_clk(0U);
            epd_diag_delay_half(ctx, hal);
            hal->set_clk(1U);
            uint8_t lvl = hal->read_mosi();
            if (observation != 0 && lvl <= 1U) {
                observation->ones_count = (uint8_t)(observation->ones_count + lvl);
                if (samples_seen && lvl != previous_sample) {
                    observation->transitions++;
                }
                samples_seen = 1U;
                previous_sample = lvl;
            }
            if (lvl > 1U) {
                status = EPD_DIAG_ERR_READ_FAILED;
                break;
            }
            val = (uint8_t)((val << 1) | lvl);
            epd_diag_delay_half(ctx, hal);
        }
        if (status != EPD_DIAG_OK) {
            break;
        }
        out_buf[i] = val;
    }

    /* Observe SDA while still input and CS asserted, without extra clocks. */
    hal->set_clk(0U);
    if (observation != 0 && status == EPD_DIAG_OK) {
        observation->sda_after_clocks = hal->read_mosi();
        if (observation->sda_after_clocks > 1U) {
            status = EPD_DIAG_ERR_READ_FAILED;
        }
    }
    /* Deassert CS while SDA is still released, then restore output. */
    hal->set_cs(1U);
    hal->set_dc(0U);
    hal->set_mosi_output(0U);
    return status;
}

uint8_t epd_diag_spi_read_frame_phys(
    uint8_t has_cmd, uint8_t cmd_byte, uint8_t dc, uint8_t rx_len,
    uint8_t framing, uint8_t *out_buf, const epd_diag_ctx_t *ctx,
    const epd_diag_hal_t *hal)
{
    return epd_diag_spi_read_frame_phys_observed(
        has_cmd, cmd_byte, dc, rx_len, framing, out_buf, ctx, hal, 0);
}

static void epd_diag_dry_run_read_frame(
    epd_diag_ctx_t *ctx,
    uint8_t has_cmd,
    uint8_t cmd_byte,
    uint8_t dc,
    uint8_t rx_len,
    uint8_t framing,
    uint8_t *out_buf)
{
    ctx->dry_clk = 0U;
    if (has_cmd) {
        epd_diag_dry_run_set_dc(ctx, 0U);
        epd_diag_dry_run_set_cs(ctx, 0U);
        epd_diag_dry_run_write_byte_msb(ctx, cmd_byte);
        if (framing == EPD_DIAG_READ_CS_SPLIT) {
            epd_diag_dry_run_set_cs(ctx, 1U);
        }
    }
    ctx->dry_clk = 0U;
    epd_diag_dry_run_set_dc(ctx, dc ? 1U : 0U);
    if (ctx->dry_cs) {
        epd_diag_dry_run_set_cs(ctx, 0U);
    }
    uint8_t i;
    for (i = 0U; i < rx_len; ++i) {
        uint8_t b;
        for (b = 0U; b < 8U; ++b) {
            ctx->dry_clk = 0U;
            ctx->dry_clk = 1U;
        }
        out_buf[i] = 0x00U;
    }
    ctx->dry_clk = 0U;
    epd_diag_dry_run_set_cs(ctx, 1U);
    epd_diag_dry_run_set_dc(ctx, 0U);
}

static void epd_diag_release_pb5_if_driven(
    epd_diag_ctx_t *ctx,
    const epd_diag_hal_t *hal)
{
    if (ctx->pb5_state == EPD_DIAG_PB5_STATE_DRIVEN_LOW &&
        hal != 0 && hal->set_pb5_floating != 0) {
        hal->set_pb5_floating();
    }
    ctx->pb5_state = EPD_DIAG_PB5_STATE_UNKNOWN;
}

static void epd_diag_tx_abort_internal(
    epd_diag_ctx_t *ctx,
    const epd_diag_hal_t *hal,
    uint8_t final_tx_state,
    uint8_t err_code)
{
    if (ctx->tx_mode == EPD_TX_MODE_DRY_RUN) {
        /* Dry-run abort NEVER touches physical GPIOs or calls release hooks. */
        epd_diag_dry_run_set_cs(ctx, 1U);
        ctx->dry_clk = 0U;
    } else if (epd_diag_ctx_is_acquired(ctx)) {
        hal->set_cs(1U);
        hal->set_clk(0U);
        hal->release_pins_safe();
        epd_diag_release_pb5_if_driven(ctx, hal);
        ctx->state = EPD_DIAG_STATE_IDLE;
    }
    epd_diag_clear_queue(ctx);
    epd_diag_clear_tx_buffer(ctx);
    ctx->tx_state = final_tx_state;
    ctx->tx_last_status = err_code;
    if (final_tx_state == EPD_TX_STATE_ERROR) {
        epd_diag_set_led_event(ctx, EPD_LED_ACTIVITY_ERROR);
    }
}

uint8_t epd_diag_is_command(uint8_t opcode)
{
    if (opcode >= EPD_DIAG_CMD_CAPS && opcode <= EPD_DIAG_CMD_HARDWARE_SPI) {
        return 1U;
    }
    if (opcode >= EPD_TX_CMD_CAPS && opcode <= EPD_TX_CMD_SET_TIMING) {
        return 1U;
    }
    return 0U;
}

void epd_diag_ctx_init(epd_diag_ctx_t *ctx)
{
    if (ctx == 0) {
        return;
    }
    ctx->state = EPD_DIAG_STATE_IDLE;
    ctx->next_job_id = 1U;
    ctx->last_status = EPD_DIAG_OK;
    ctx->completed_jobs = 0U;
    epd_diag_clear_queue(ctx);

    ctx->tx_state = EPD_TX_STATE_IDLE;
    ctx->tx_mode = EPD_TX_MODE_PHYSICAL;
    ctx->tx_id = 0U;
    ctx->tx_next_id = 1U;
    ctx->tx_last_status = EPD_DIAG_OK;
    ctx->spi_half_bit_us = EPD_SPI_HALF_BIT_DEFAULT_US;
    ctx->tx_last_tick = 0U;
    epd_diag_clear_tx_buffer(ctx);
    epd_diag_reset_dry_run_state(ctx);

    ctx->led_event = EPD_LED_ACTIVITY_NONE;
    ctx->led_event_seq = 0U;
    ctx->pb5_state = EPD_DIAG_PB5_STATE_UNKNOWN;
}

uint8_t epd_diag_ctx_is_acquired(const epd_diag_ctx_t *ctx)
{
    if (ctx == 0) {
        return 0U;
    }
    return (ctx->state == EPD_DIAG_STATE_ACQUIRED ||
            ctx->state == EPD_DIAG_STATE_BUSY) ? 1U : 0U;
}

uint8_t epd_diag_ctx_tx_is_active(const epd_diag_ctx_t *ctx)
{
    if (ctx == 0) {
        return 0U;
    }
    return (ctx->tx_state == EPD_TX_STATE_STAGING ||
            ctx->tx_state == EPD_TX_STATE_ACCEPTED ||
            ctx->tx_state == EPD_TX_STATE_EXECUTING) ? 1U : 0U;
}

uint8_t epd_diag_ctx_blocks_gpio(const epd_diag_ctx_t *ctx)
{
    if (ctx == 0) {
        return 0U;
    }
    return (epd_diag_ctx_is_acquired(ctx) || epd_diag_ctx_tx_is_active(ctx)) ? 1U : 0U;
}

uint8_t epd_diag_ctx_get_led_activity(const epd_diag_ctx_t *ctx, uint8_t *event_seq)
{
    if (ctx == 0) {
        if (event_seq != 0) {
            *event_seq = 0U;
        }
        return EPD_LED_ACTIVITY_NONE;
    }
    if (event_seq != 0) {
        *event_seq = ctx->led_event_seq;
    }
    if (ctx->tx_state == EPD_TX_STATE_EXECUTING) {
        return (ctx->tx_mode == EPD_TX_MODE_DRY_RUN)
            ? EPD_LED_ACTIVITY_EXEC_DRY
            : EPD_LED_ACTIVITY_EXEC_PHYS;
    }
    if (ctx->state == EPD_DIAG_STATE_BUSY) {
        return EPD_LED_ACTIVITY_EXEC_PHYS;
    }
    return ctx->led_event;
}

uint8_t epd_diag_handle_command_with_hal(
    const uint8_t *req,
    uint16_t req_len,
    uint8_t *resp,
    uint8_t resp_max_len,
    epd_diag_ctx_t *ctx,
    const epd_diag_hal_t *hal)
{
    if (req == 0 || resp == 0 || ctx == 0 || hal == 0 || resp_max_len < 2U) {
        return 0U;
    }
    if (req_len == 0U) {
        return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
    }

    uint8_t cmd = req[0];

    switch (cmd) {
    /* ==================== Phase 2 commands (0x20..0x26) ==================== */
    case EPD_DIAG_CMD_CAPS: {
        if (req_len != 1U) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (resp_max_len < 6U) {
            return 0U;
        }
        resp[0] = EPD_DIAG_RSP_CAPS;
        resp[1] = EPD_DIAG_VERSION;
        resp[2] = EPD_DIAG_MAX_DATA_LEN;
        resp[3] = EPD_DIAG_MAX_BYTES_PER_TICK;
        resp[4] = EPD_DIAG_QUEUE_CAP;
        resp[5] = EPD_DIAG_CAP_SW_SPI_MODE0_MSB;
        return 6U;
    }

    case EPD_DIAG_CMD_ACQUIRE: {
        if (req_len != 1U) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (epd_diag_ctx_tx_is_active(ctx)) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_TX_BUSY);
        }
        if (epd_diag_ctx_is_acquired(ctx)) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_ALREADY_ACQ);
        }
        if (resp_max_len < 3U) {
            return 0U;
        }
        epd_diag_clear_queue(ctx);
        hal->acquire_pins_safe();
        ctx->state = EPD_DIAG_STATE_ACQUIRED;
        ctx->last_status = EPD_DIAG_OK;
        resp[0] = EPD_DIAG_RSP_ACQUIRE;
        resp[1] = ctx->state;
        resp[2] = EPD_DIAG_OK;
        return 3U;
    }

    case EPD_DIAG_CMD_QUEUE_SPI: {
        if (req_len < 4U) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (epd_diag_ctx_tx_is_active(ctx)) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_TX_BUSY);
        }
        if (!epd_diag_ctx_is_acquired(ctx)) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_NOT_ACQ);
        }
        uint8_t type = req[1];
        uint8_t data_len = req[2];
        if (type != EPD_DIAG_TYPE_CMD && type != EPD_DIAG_TYPE_DATA) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_PARAM);
        }
        if (data_len == 0U || data_len > EPD_DIAG_MAX_DATA_LEN ||
            req_len != (uint16_t)(3U + data_len)) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (ctx->queue_count >= EPD_DIAG_QUEUE_CAP) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_QUEUE_FULL);
        }
        if (resp_max_len < 4U) {
            return 0U;
        }

        epd_diag_job_t *job = &ctx->queue[ctx->queue_head];
        job->job_id = ctx->next_job_id++;
        if (ctx->next_job_id == 0U) {
            ctx->next_job_id = 1U;
        }
        job->type = type;
        job->len = data_len;
        uint8_t i;
        for (i = 0U; i < data_len; ++i) {
            job->data[i] = req[3U + i];
        }
        ctx->queue_head = (uint8_t)((ctx->queue_head + 1U) % EPD_DIAG_QUEUE_CAP);
        ctx->queue_count++;
        ctx->state = EPD_DIAG_STATE_BUSY;

        resp[0] = EPD_DIAG_RSP_QUEUE_SPI;
        resp[1] = job->job_id;
        resp[2] = ctx->state;
        resp[3] = EPD_DIAG_OK;
        return 4U;
    }

    case EPD_DIAG_CMD_READ_BUSY: {
        if (req_len != 1U) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (resp_max_len < 2U) {
            return 0U;
        }
        resp[0] = EPD_DIAG_RSP_READ_BUSY;
        resp[1] = hal->read_busy() ? 1U : 0U;
        return 2U;
    }

    case EPD_DIAG_CMD_SET_RESET: {
        if (req_len != 2U) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (epd_diag_ctx_tx_is_active(ctx)) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_TX_BUSY);
        }
        if (!epd_diag_ctx_is_acquired(ctx)) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_NOT_ACQ);
        }
        uint8_t level = req[1];
        if (level != 0U && level != 1U) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_PARAM);
        }
        if (resp_max_len < 3U) {
            return 0U;
        }
        hal->set_reset(level);
        resp[0] = EPD_DIAG_RSP_SET_RESET;
        resp[1] = level;
        resp[2] = EPD_DIAG_OK;
        return 3U;
    }

    case EPD_DIAG_CMD_RELEASE: {
        if (req_len != 1U) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (epd_diag_ctx_tx_is_active(ctx)) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_TX_BUSY);
        }
        if (!epd_diag_ctx_is_acquired(ctx)) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_NOT_ACQ);
        }
        if (resp_max_len < 3U) {
            return 0U;
        }
        epd_diag_force_release_with_hal(ctx, hal);
        resp[0] = EPD_DIAG_RSP_RELEASE;
        resp[1] = ctx->state;
        resp[2] = EPD_DIAG_OK;
        return 3U;
    }

    case EPD_DIAG_CMD_STATUS: {
        if (req_len != 1U) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (resp_max_len < 7U) {
            return 0U;
        }
        uint8_t active_job_id = 0U;
        if (ctx->queue_count > 0U) {
            active_job_id = ctx->queue[ctx->queue_tail].job_id;
        }
        resp[0] = EPD_DIAG_RSP_STATUS;
        resp[1] = ctx->state;
        resp[2] = active_job_id;
        resp[3] = ctx->queue_count;
        resp[4] = epd_diag_pending_bytes(ctx);
        resp[5] = ctx->completed_jobs;
        resp[6] = ctx->last_status;
        return 7U;
    }

    case EPD_DIAG_CMD_READ_SPI: {
        /* Request: 27 RX_LEN [DC [MODE [CMD_BYTE [CS_FRAMING]]]] (2..6 bytes).
         * CS_FRAMING: 0=continuous (default), 1=split (requires CMD_BYTE).
         * Response: A7 STATUS MODE RX_LEN DATA[0..RX_LEN-1] (max 12 bytes). */
        if (req_len < 2U || req_len > 6U) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        uint8_t rx_len = req[1];
        if (rx_len == 0U || rx_len > EPD_DIAG_MAX_READ_LEN) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        uint8_t dc = (req_len >= 3U) ? req[2] : EPD_DIAG_TYPE_DATA;
        if (dc != EPD_DIAG_TYPE_CMD && dc != EPD_DIAG_TYPE_DATA) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_PARAM);
        }
        uint8_t mode = (req_len >= 4U) ? req[3] : EPD_TX_MODE_PHYSICAL;
        if (mode != EPD_TX_MODE_PHYSICAL && mode != EPD_TX_MODE_DRY_RUN) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_PARAM);
        }
        uint8_t has_cmd = (req_len >= 5U) ? 1U : 0U;
        uint8_t cmd_byte = has_cmd ? req[4] : 0U;
        uint8_t framing = (req_len == 6U) ? req[5] : EPD_DIAG_READ_CS_CONTINUOUS;
        if ((framing != EPD_DIAG_READ_CS_CONTINUOUS && framing != EPD_DIAG_READ_CS_SPLIT) ||
            (framing == EPD_DIAG_READ_CS_SPLIT && !has_cmd)) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_PARAM);
        }

        if (epd_diag_ctx_tx_is_active(ctx) ||
            ctx->state == EPD_DIAG_STATE_BUSY || ctx->queue_count > 0U) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_TX_BUSY);
        }
        if (resp_max_len < (uint8_t)(4U + rx_len)) {
            return 0U;
        }

        uint8_t rx_buf[EPD_DIAG_MAX_READ_LEN];
        uint8_t i;
        if (mode == EPD_TX_MODE_DRY_RUN) {
            epd_diag_dry_run_read_frame(ctx, has_cmd, cmd_byte, dc, rx_len, framing, rx_buf);
        } else {
            if (!epd_diag_ctx_is_acquired(ctx)) {
                return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_NOT_ACQ);
            }
            uint8_t err = epd_diag_spi_read_frame_phys(
                has_cmd, cmd_byte, dc, rx_len, framing, rx_buf, ctx, hal);
            if (err != EPD_DIAG_OK) {
                ctx->last_status = err;
                return epd_diag_error(resp, resp_max_len, err);
            }
        }

        ctx->last_status = EPD_DIAG_OK;
        resp[0] = EPD_DIAG_RSP_READ_SPI;
        resp[1] = EPD_DIAG_OK;
        resp[2] = mode;
        resp[3] = rx_len;
        for (i = 0U; i < rx_len; ++i) {
            resp[4U + i] = rx_buf[i];
        }
        return (uint8_t)(4U + rx_len);
    }

    case EPD_DIAG_CMD_HARDWARE_SPI: {
        /* Atomic hardware-SPI probe, without changing the existing SW-SPI engine.
         * 29 00                  capability query
         * 29 01 TYPE LEN BYTES...  write frame, one CS pulse
         * 29 02 CMD LEN SPLIT      read frame; SPLIT=1 is factory framing
         * Never initiates panel power-up, reset, or a full panel refresh.
         */
        uint8_t op;
        uint8_t status;
        uint8_t i;
        if (req_len < 2U) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        op = req[1];
        if (op == 0U) {
            if (req_len != 2U || resp_max_len < 3U) {
                return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
            }
            resp[0] = EPD_DIAG_RSP_HARDWARE_SPI;
            resp[1] = EPD_DIAG_OK;
            resp[2] = (hal->hw_spi_write != 0 && hal->hw_spi_read != 0) ? 1U : 0U;
            return 3U;
        }
        if (!epd_diag_ctx_is_acquired(ctx)) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_NOT_ACQ);
        }
        if (epd_diag_ctx_tx_is_active(ctx) ||
            ctx->state == EPD_DIAG_STATE_BUSY || ctx->queue_count != 0U) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_TX_BUSY);
        }
        if (op == 1U) {
            if (req_len < 5U || req[2] > 1U || req[3] == 0U ||
                req[3] > EPD_DIAG_MAX_DATA_LEN ||
                req_len != (uint16_t)(4U + req[3])) {
                return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
            }
            if (hal->hw_spi_write == 0 || resp_max_len < 3U) {
                return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_FORBIDDEN);
            }
            status = hal->hw_spi_write(req[2], &req[4], req[3]);
            resp[0] = EPD_DIAG_RSP_HARDWARE_SPI;
            resp[1] = status;
            resp[2] = req[3];
            return 3U;
        }
        if (op == 2U) {
            uint8_t bytes[EPD_DIAG_MAX_READ_LEN];
            if (req_len != 5U || req[3] == 0U ||
                req[3] > EPD_DIAG_MAX_READ_LEN || req[4] > 1U) {
                return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
            }
            if (hal->hw_spi_read == 0 || resp_max_len < (uint8_t)(3U + req[3])) {
                return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_FORBIDDEN);
            }
            status = hal->hw_spi_read(req[2], req[3], req[4], bytes);
            resp[0] = EPD_DIAG_RSP_HARDWARE_SPI;
            resp[1] = status;
            resp[2] = req[3];
            for (i = 0U; i < req[3]; ++i) {
                resp[3U + i] = (status == EPD_DIAG_OK) ? bytes[i] : 0xFFU;
            }
            return (uint8_t)(3U + req[3]);
        }
        return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_PARAM);
    }

    case EPD_DIAG_CMD_POWER_PB5: {
        /* Request: 28 OP (OP: 00=float, 01=drive LOW, 02=query).
         * Response: A8 STATUS STATE (00=floating, 01=driven LOW, 02=not acquired/unknown). */
        if (req_len != 2U) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        uint8_t op = req[1];
        if (op != EPD_DIAG_PB5_OP_FLOAT &&
            op != EPD_DIAG_PB5_OP_DRIVE_LOW &&
            op != EPD_DIAG_PB5_OP_QUERY) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_PARAM);
        }
        if (resp_max_len < 3U) {
            return 0U;
        }
        if (op == EPD_DIAG_PB5_OP_QUERY) {
            uint8_t reported = epd_diag_ctx_is_acquired(ctx)
                ? ctx->pb5_state
                : EPD_DIAG_PB5_STATE_UNKNOWN;
            resp[0] = EPD_DIAG_RSP_POWER_PB5;
            resp[1] = EPD_DIAG_OK;
            resp[2] = reported;
            return 3U;
        }
        if (epd_diag_ctx_tx_is_active(ctx) ||
            ctx->state == EPD_DIAG_STATE_BUSY || ctx->queue_count > 0U) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_TX_BUSY);
        }
        if (!epd_diag_ctx_is_acquired(ctx)) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_NOT_ACQ);
        }
        if (op == EPD_DIAG_PB5_OP_FLOAT) {
            if (hal->set_pb5_floating == 0) {
                return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_FORBIDDEN);
            }
            hal->set_pb5_floating();
            ctx->pb5_state = EPD_DIAG_PB5_STATE_FLOATING;
        } else {
            if (hal->set_pb5_output_low == 0) {
                return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_FORBIDDEN);
            }
            hal->set_pb5_output_low();
            ctx->pb5_state = EPD_DIAG_PB5_STATE_DRIVEN_LOW;
        }
        resp[0] = EPD_DIAG_RSP_POWER_PB5;
        resp[1] = EPD_DIAG_OK;
        resp[2] = ctx->pb5_state;
        return 3U;
    }

    /* ==================== Phase 3 commands (0x30..0x36) ==================== */
    case EPD_TX_CMD_CAPS: {
        if (req_len != 1U) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (resp_max_len < 11U) {
            return 0U;
        }
        resp[0] = EPD_TX_RSP_CAPS;
        resp[1] = EPD_TX_VERSION;
        resp[2] = (uint8_t)(EPD_TX_BUF_CAP & 0xFFU);
        resp[3] = (uint8_t)((EPD_TX_BUF_CAP >> 8) & 0xFFU);
        resp[4] = EPD_TX_MAX_SEGMENTS;
        resp[5] = EPD_TX_MAX_APPEND;
        resp[6] = EPD_DIAG_MAX_BYTES_PER_TICK;
        resp[7] = ctx->spi_half_bit_us;
        resp[8] = EPD_SPI_HALF_BIT_MIN_US;
        resp[9] = EPD_SPI_HALF_BIT_MAX_US;
        resp[10] = EPD_TX_CAP_DRY_RUN;
        return 11U;
    }

    case EPD_TX_CMD_BEGIN: {
        if (req_len != 1U && req_len != 2U) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        uint8_t mode = EPD_TX_MODE_PHYSICAL;
        if (req_len == 2U) {
            mode = req[1];
            if (mode != EPD_TX_MODE_PHYSICAL && mode != EPD_TX_MODE_DRY_RUN) {
                return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_PARAM);
            }
        }
        if (epd_diag_ctx_tx_is_active(ctx)) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_TX_ACTIVE);
        }
        if (ctx->state == EPD_DIAG_STATE_BUSY || ctx->queue_count > 0U) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_TX_BUSY);
        }
        if (resp_max_len < 4U) {
            return 0U;
        }
        if (mode == EPD_TX_MODE_PHYSICAL) {
            if (!epd_diag_ctx_is_acquired(ctx)) {
                hal->acquire_pins_safe();
                ctx->state = EPD_DIAG_STATE_ACQUIRED;
            }
        } else {
            /* True hardware-isolated dry-run: never acquire physical pins. */
            epd_diag_reset_dry_run_state(ctx);
        }
        epd_diag_clear_tx_buffer(ctx);
        ctx->tx_mode = mode;
        ctx->tx_id = ctx->tx_next_id++;
        if (ctx->tx_next_id == 0U) {
            ctx->tx_next_id = 1U;
        }
        ctx->tx_state = EPD_TX_STATE_STAGING;
        ctx->tx_last_status = EPD_DIAG_OK;
        if (hal->get_tick != 0) {
            ctx->tx_last_tick = hal->get_tick();
        }
        resp[0] = EPD_TX_RSP_BEGIN;
        resp[1] = ctx->tx_id;
        resp[2] = ctx->tx_state;
        resp[3] = EPD_DIAG_OK;
        return 4U;
    }

    case EPD_TX_CMD_APPEND: {
        if (req_len < 5U) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (ctx->tx_state != EPD_TX_STATE_STAGING) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_TX_BAD_STATE);
        }
        uint8_t tx_id = req[1];
        uint8_t type = req[2];
        uint8_t data_len = req[3];
        if (tx_id != ctx->tx_id) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_TX_BAD_ID);
        }
        if (type != EPD_DIAG_TYPE_CMD && type != EPD_DIAG_TYPE_DATA) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_PARAM);
        }
        if (data_len == 0U || data_len > EPD_TX_MAX_APPEND ||
            req_len != (uint16_t)(4U + data_len)) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (ctx->tx_seg_count >= EPD_TX_MAX_SEGMENTS ||
            (uint16_t)(ctx->tx_total_bytes + data_len) > EPD_TX_BUF_CAP) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_TX_OVERFLOW);
        }
        if (resp_max_len < 6U) {
            return 0U;
        }

        epd_tx_seg_t *seg = &ctx->tx_segs[ctx->tx_seg_count];
        seg->type = type;
        seg->len = data_len;
        seg->offset = ctx->tx_total_bytes;

        uint8_t i;
        for (i = 0U; i < data_len; ++i) {
            ctx->tx_buf[ctx->tx_total_bytes + i] = req[4U + i];
        }
        ctx->tx_total_bytes = (uint16_t)(ctx->tx_total_bytes + data_len);
        ctx->tx_seg_count++;
        if (hal->get_tick != 0) {
            ctx->tx_last_tick = hal->get_tick();
        }

        resp[0] = EPD_TX_RSP_APPEND;
        resp[1] = ctx->tx_id;
        resp[2] = ctx->tx_seg_count;
        resp[3] = (uint8_t)(ctx->tx_total_bytes & 0xFFU);
        resp[4] = (uint8_t)((ctx->tx_total_bytes >> 8) & 0xFFU);
        resp[5] = EPD_DIAG_OK;
        return 6U;
    }

    case EPD_TX_CMD_COMMIT: {
        if (req_len != 2U) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (ctx->tx_state != EPD_TX_STATE_STAGING) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_TX_BAD_STATE);
        }
        if (req[1] != ctx->tx_id) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_TX_BAD_ID);
        }
        if (ctx->tx_seg_count == 0U || ctx->tx_total_bytes == 0U) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (resp_max_len < 6U) {
            return 0U;
        }
        ctx->tx_state = EPD_TX_STATE_ACCEPTED;
        ctx->tx_last_status = EPD_DIAG_OK;
        resp[0] = EPD_TX_RSP_COMMIT;
        resp[1] = ctx->tx_id;
        resp[2] = ctx->tx_state;
        resp[3] = (uint8_t)(ctx->tx_total_bytes & 0xFFU);
        resp[4] = (uint8_t)((ctx->tx_total_bytes >> 8) & 0xFFU);
        resp[5] = EPD_DIAG_OK;
        return 6U;
    }

    case EPD_TX_CMD_STATUS: {
        if (req_len != 1U) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (resp_max_len < 11U) {
            return 0U;
        }
        /* STATUS intentionally does NOT refresh tx_last_tick. */
        resp[0] = EPD_TX_RSP_STATUS;
        resp[1] = ctx->tx_id;
        resp[2] = ctx->tx_state;
        resp[3] = ctx->tx_seg_count;
        resp[4] = (uint8_t)(ctx->tx_total_bytes & 0xFFU);
        resp[5] = (uint8_t)((ctx->tx_total_bytes >> 8) & 0xFFU);
        resp[6] = (uint8_t)(ctx->tx_done_bytes & 0xFFU);
        resp[7] = (uint8_t)((ctx->tx_done_bytes >> 8) & 0xFFU);
        resp[8] = ctx->tx_last_status;
        resp[9] = ctx->spi_half_bit_us;
        resp[10] = ctx->tx_mode;
        return 11U;
    }

    case EPD_TX_CMD_ABORT: {
        if (req_len != 1U && req_len != 2U) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (req_len == 2U && epd_diag_ctx_tx_is_active(ctx) && req[1] != ctx->tx_id) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_TX_BAD_ID);
        }
        if (resp_max_len < 4U) {
            return 0U;
        }
        epd_diag_tx_abort_internal(ctx, hal, EPD_TX_STATE_ABORTED, EPD_DIAG_ERR_TX_ABORTED);
        resp[0] = EPD_TX_RSP_ABORT;
        resp[1] = ctx->tx_id;
        resp[2] = ctx->tx_state;
        resp[3] = EPD_DIAG_OK;
        return 4U;
    }

    case EPD_TX_CMD_SET_TIMING: {
        if (req_len != 2U) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (ctx->tx_state == EPD_TX_STATE_EXECUTING ||
            ctx->state == EPD_DIAG_STATE_BUSY ||
            ctx->queue_count > 0U) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_TX_BUSY);
        }
        uint8_t us = req[1];
        if (us < EPD_SPI_HALF_BIT_MIN_US || us > EPD_SPI_HALF_BIT_MAX_US) {
            return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_PARAM);
        }
        if (resp_max_len < 3U) {
            return 0U;
        }
        ctx->spi_half_bit_us = us;
        resp[0] = EPD_TX_RSP_SET_TIMING;
        resp[1] = ctx->spi_half_bit_us;
        resp[2] = EPD_DIAG_OK;
        return 3U;
    }

    default:
        return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_UNKNOWN_CMD);
    }
}

void epd_diag_process_with_hal(epd_diag_ctx_t *ctx, const epd_diag_hal_t *hal)
{
    if (ctx == 0 || hal == 0) {
        return;
    }

    /* Check staging inactivity timeout (60 s, 32-bit wraparound safe). */
    if (ctx->tx_state == EPD_TX_STATE_STAGING &&
        hal->get_tick != 0 && hal->ticks_per_ms != 0U) {
        uint32_t elapsed = (uint32_t)(hal->get_tick() - ctx->tx_last_tick);
        uint32_t limit = (uint32_t)(EPD_TX_STAGE_TIMEOUT_MS * hal->ticks_per_ms);
        if (elapsed >= limit) {
            epd_diag_tx_abort_internal(ctx, hal, EPD_TX_STATE_ERROR, EPD_DIAG_ERR_TX_TIMEOUT);
            return;
        }
    }

    /* Phase 3 continuous-CS transaction execution (dry-run or physical). */
    if (ctx->tx_state == EPD_TX_STATE_ACCEPTED ||
        ctx->tx_state == EPD_TX_STATE_EXECUTING) {
        uint8_t is_dry = (ctx->tx_mode == EPD_TX_MODE_DRY_RUN) ? 1U : 0U;

        if (ctx->tx_state == EPD_TX_STATE_ACCEPTED) {
            if (ctx->tx_seg_count == 0U || ctx->tx_total_bytes == 0U) {
                epd_diag_tx_abort_internal(ctx, hal, EPD_TX_STATE_ERROR, EPD_DIAG_ERR_TX_BAD_STATE);
                return;
            }
            ctx->tx_cur_seg = 0U;
            ctx->tx_seg_offset = 0U;
            ctx->tx_done_bytes = 0U;
            if (is_dry) {
                ctx->dry_clk = 0U;
                epd_diag_dry_run_set_dc(ctx, ctx->tx_segs[0].type == EPD_DIAG_TYPE_DATA ? 1U : 0U);
                epd_diag_dry_run_set_cs(ctx, 0U);
            } else {
                hal->set_clk(0U);
                hal->set_dc(ctx->tx_segs[0].type == EPD_DIAG_TYPE_DATA ? 1U : 0U);
                hal->set_cs(0U);
            }
            ctx->tx_state = EPD_TX_STATE_EXECUTING;
        }

        uint8_t budget = EPD_DIAG_MAX_BYTES_PER_TICK;
        while (budget > 0U && ctx->tx_cur_seg < ctx->tx_seg_count) {
            epd_tx_seg_t *seg = &ctx->tx_segs[ctx->tx_cur_seg];
            uint8_t byte = ctx->tx_buf[seg->offset + ctx->tx_seg_offset];
            if (ctx->tx_seg_offset == 0U) {
                if (is_dry) {
                    ctx->dry_clk = 0U;
                    epd_diag_dry_run_set_dc(ctx, seg->type == EPD_DIAG_TYPE_DATA ? 1U : 0U);
                } else {
                    hal->set_clk(0U);
                    hal->set_dc(seg->type == EPD_DIAG_TYPE_DATA ? 1U : 0U);
                }
            }
            if (is_dry) {
                epd_diag_dry_run_write_byte_msb(ctx, byte);
            } else {
                epd_diag_spi_write_byte_msb(byte, ctx, hal);
            }
            ctx->tx_seg_offset++;
            ctx->tx_done_bytes++;
            budget--;
            if (ctx->tx_seg_offset >= seg->len) {
                ctx->tx_cur_seg++;
                ctx->tx_seg_offset = 0U;
            }
        }

        if (ctx->tx_cur_seg >= ctx->tx_seg_count) {
            if (is_dry) {
                ctx->dry_clk = 0U;
                epd_diag_dry_run_set_cs(ctx, 1U);
                epd_diag_set_led_event(ctx, EPD_LED_ACTIVITY_DONE_DRY);
            } else {
                hal->set_clk(0U);
                hal->set_cs(1U);
                epd_diag_set_led_event(ctx, EPD_LED_ACTIVITY_DONE_PHYS);
            }
            ctx->tx_state = EPD_TX_STATE_COMPLETED;
            ctx->tx_last_status = EPD_DIAG_OK;
        }
        return;
    }

    /* Phase 2 single-transaction queue execution. */
    if (ctx->state != EPD_DIAG_STATE_BUSY) {
        return;
    }
    if (ctx->queue_count == 0U) {
        ctx->state = EPD_DIAG_STATE_ACQUIRED;
        return;
    }

    epd_diag_job_t *job = &ctx->queue[ctx->queue_tail];

    if (!ctx->active_started) {
        hal->set_clk(0U);
        hal->set_dc(job->type == EPD_DIAG_TYPE_DATA ? 1U : 0U);
        hal->set_cs(0U);
        ctx->active_started = 1U;
        ctx->active_offset = 0U;
    }

    uint8_t budget = EPD_DIAG_MAX_BYTES_PER_TICK;
    while (budget > 0U && ctx->active_offset < job->len) {
        epd_diag_spi_write_byte_msb(job->data[ctx->active_offset], ctx, hal);
        ctx->active_offset++;
        budget--;
    }

    if (ctx->active_offset >= job->len) {
        hal->set_clk(0U);
        hal->set_cs(1U);
        ctx->active_started = 0U;
        ctx->active_offset = 0U;
        ctx->queue_tail = (uint8_t)((ctx->queue_tail + 1U) % EPD_DIAG_QUEUE_CAP);
        ctx->queue_count--;
        ctx->completed_jobs++;
        ctx->last_status = EPD_DIAG_OK;
        epd_diag_set_led_event(ctx, EPD_LED_ACTIVITY_DONE_PHYS);
        if (ctx->queue_count == 0U) {
            ctx->state = EPD_DIAG_STATE_ACQUIRED;
        }
    }
}

void epd_diag_force_release_with_hal(epd_diag_ctx_t *ctx, const epd_diag_hal_t *hal)
{
    if (ctx == 0 || hal == 0) {
        return;
    }
    if (epd_diag_ctx_tx_is_active(ctx)) {
        epd_diag_tx_abort_internal(ctx, hal, EPD_TX_STATE_ABORTED, EPD_DIAG_ERR_TX_ABORTED);
        /* Do not return early: a dry-run TX may have been started while physical
         * pins (and PB5) were already acquired. Fall through to release them. */
        if (!epd_diag_ctx_is_acquired(ctx)) {
            ctx->pb5_state = EPD_DIAG_PB5_STATE_UNKNOWN;
            return;
        }
    }
    if (epd_diag_ctx_is_acquired(ctx)) {
        /* Deassert CS before floating the output drivers, then float PB5 if driven. */
        hal->set_cs(1U);
        hal->set_clk(0U);
        hal->release_pins_safe();
        epd_diag_release_pb5_if_driven(ctx, hal);
    } else {
        ctx->pb5_state = EPD_DIAG_PB5_STATE_UNKNOWN;
    }
    epd_diag_clear_queue(ctx);
    ctx->state = EPD_DIAG_STATE_IDLE;
}

#ifndef EPD_DIAG_HOST_TEST

RAM static epd_diag_ctx_t epd_diag_ctx;

static void telink_set_output_preloaded(GPIO_PinTypeDef pin, uint8_t level)
{
    gpio_write(pin, level ? 1U : 0U);
    gpio_set_func(pin, AS_GPIO);
    gpio_set_input_en(pin, 1);
    gpio_set_output_en(pin, 1);
}

static void telink_set_floating_input(GPIO_PinTypeDef pin)
{
    /* Disable output first to avoid glitches. */
    gpio_set_output_en(pin, 0);
    gpio_write(pin, 0);
    gpio_set_func(pin, AS_GPIO);
    gpio_setup_up_down_resistor(pin, PM_PIN_UP_DOWN_FLOAT);
    gpio_set_input_en(pin, 1);
}

static void telink_epd_acquire_pins_safe(void)
{
    /* Preload CS=HIGH and RESET=HIGH before enabling outputs; no reset pulse. */
    telink_set_output_preloaded(Q420_EPD_CS, 1U);
    telink_set_output_preloaded(Q420_EPD_RESET, 1U);
    telink_set_output_preloaded(Q420_EPD_CLK, 0U);
    telink_set_output_preloaded(Q420_EPD_MOSI, 0U);
    telink_set_output_preloaded(Q420_EPD_DC, 0U);

    /* BUSY remains strictly input-only. */
    gpio_set_output_en(Q420_EPD_BUSY, 0);
    gpio_set_func(Q420_EPD_BUSY, AS_GPIO);
    gpio_setup_up_down_resistor(Q420_EPD_BUSY, PM_PIN_UP_DOWN_FLOAT);
    gpio_set_input_en(Q420_EPD_BUSY, 1);
}

static void telink_epd_release_pins_safe(void)
{
    /* In factory mode-1 the peripheral is configured before RESET.
     * Disable it BEFORE floating GPIOs, including on abort/disconnect. */
    epd_panel_hwspi_end_session();
    gpio_setup_up_down_resistor(Q420_EPD_RESET, PM_PIN_UP_DOWN_FLOAT);
    telink_set_floating_input(Q420_EPD_CS);
    telink_set_floating_input(Q420_EPD_CLK);
    telink_set_floating_input(Q420_EPD_MOSI);
    telink_set_floating_input(Q420_EPD_DC);
    telink_set_floating_input(Q420_EPD_RESET);

    /* Keep BUSY as input. */
    gpio_set_output_en(Q420_EPD_BUSY, 0);
    gpio_set_func(Q420_EPD_BUSY, AS_GPIO);
    gpio_setup_up_down_resistor(Q420_EPD_BUSY, PM_PIN_UP_DOWN_FLOAT);
    gpio_set_input_en(Q420_EPD_BUSY, 1);

    /* Keep Phase 1 gpio_diag direction tracking in sync with hardware. */
    gpio_diag_sync_all_inputs();
}

static void telink_epd_set_cs(uint8_t level)         { gpio_write(Q420_EPD_CS, level ? 1U : 0U); }
static void telink_epd_set_dc(uint8_t level)         { gpio_write(Q420_EPD_DC, level ? 1U : 0U); }
static void telink_epd_set_clk(uint8_t level)        { gpio_write(Q420_EPD_CLK, level ? 1U : 0U); }
static void telink_epd_set_mosi(uint8_t level)       { gpio_write(Q420_EPD_MOSI, level ? 1U : 0U); }
static void telink_epd_set_reset(uint8_t level)      { gpio_write(Q420_EPD_RESET, level ? 1U : 0U); }
static uint8_t telink_epd_read_busy(void)            { return gpio_read(Q420_EPD_BUSY) ? 1U : 0U; }
static void telink_epd_delay_half_bit(void)          { WaitUs(EPD_SPI_HALF_BIT_DEFAULT_US); }
static void telink_epd_delay_half_bit_us(uint8_t us) { WaitUs(us); }
static uint32_t telink_epd_get_tick(void)            { return clock_time(); }

static void telink_epd_set_mosi_input(void)
{
    /* Disable output driver first to prevent contention with the EPD. */
    gpio_set_output_en(Q420_EPD_MOSI, 0);
    gpio_set_func(Q420_EPD_MOSI, AS_GPIO);
    gpio_setup_up_down_resistor(Q420_EPD_MOSI, PM_PIN_UP_DOWN_FLOAT);
    gpio_set_input_en(Q420_EPD_MOSI, 1);
}

static void telink_epd_set_mosi_output(uint8_t level)
{
    /* Preload latch before re-enabling output driver to avoid glitches. */
    gpio_write(Q420_EPD_MOSI, level ? 1U : 0U);
    gpio_set_func(Q420_EPD_MOSI, AS_GPIO);
    gpio_set_input_en(Q420_EPD_MOSI, 1);
    gpio_set_output_en(Q420_EPD_MOSI, 1);
}

static uint8_t telink_epd_read_mosi(void)
{
    return gpio_read(Q420_EPD_MOSI) ? 1U : 0U;
}

static void telink_epd_set_pb5_floating(void)
{
    /* Disable output driver first, then configure floating input (never drive HIGH). */
    telink_set_floating_input(Q420_EPD_PWR_PB5);
}

static void telink_epd_set_pb5_output_low(void)
{
    /* Preload output latch LOW before enabling output driver to avoid any HIGH glitch. */
    gpio_write(Q420_EPD_PWR_PB5, 0);
    gpio_set_func(Q420_EPD_PWR_PB5, AS_GPIO);
    gpio_setup_up_down_resistor(Q420_EPD_PWR_PB5, PM_PIN_UP_DOWN_FLOAT);
    gpio_set_input_en(Q420_EPD_PWR_PB5, 1);
    gpio_set_output_en(Q420_EPD_PWR_PB5, 1);
}

static uint8_t telink_epd_read_panel_pin_mask(void)
{
    /* Digital levels only: these are NOT voltage measurements. PA7 untouched. */
    return (uint8_t)((gpio_read(Q420_EPD_BUSY)  ? 0x01U : 0U) |
                     (gpio_read(Q420_EPD_RESET) ? 0x02U : 0U) |
                     (gpio_read(Q420_EPD_PWR_PB5) ? 0x04U : 0U) |
                     (gpio_read(Q420_EPD_CS)    ? 0x08U : 0U) |
                     (gpio_read(Q420_EPD_DC)    ? 0x10U : 0U) |
                     (gpio_read(Q420_EPD_MOSI)  ? 0x20U : 0U) |
                     (gpio_read(Q420_EPD_CLK)   ? 0x40U : 0U));
}

static uint8_t telink_pin_pair_shift(GPIO_PinTypeDef pin)
{
    if (pin & 0x11U) return 0U;
    if (pin & 0x22U) return 2U;
    if (pin & 0x44U) return 4U;
    return 6U;
}

static void telink_epd_read_panel_pin_regs(
    uint8_t pin_mask,
    epd_panel_reg_snapshot_t *out)
{
    static const GPIO_PinTypeDef pins[EPD_REG_PIN_COUNT] = {
        Q420_EPD_BUSY,    /* 0: PA1 */
        Q420_EPD_RESET,   /* 1: PD4 */
        Q420_EPD_PWR_PB5, /* 2: PB5 */
        Q420_EPD_CS,      /* 3: PD2 */
        Q420_EPD_DC,      /* 4: PB7 */
        Q420_EPD_MOSI,    /* 5: PB6 */
        Q420_EPD_CLK,     /* 6: PD7 */
    };
    uint8_t i;
    uint8_t pb_ie = 0U;
    uint8_t pb_ie_loaded = 0U;
    uint8_t spi_sp, spi_ctrl, out_en, spi_en;

    if (out == 0) {
        return;
    }
    pin_mask &= EPD_REG_PIN_MASK_ALL;
    out->pin_mask = pin_mask;
    out->in_mask = 0U;
    out->out_mask = 0U;
    out->oen_mask = 0U;
    out->ie_mask = 0U;
    out->func_mask = 0U;
    out->mux_packed = 0U;
    out->pull_packed = 0U;
    out->spi_mux = 0U;
    out->flags = 0U;

    /* Read-only register observations for selected approved pins. PA7 untouched. */
    for (i = 0U; i < EPD_REG_PIN_COUNT; ++i) {
        uint8_t pbit = (uint8_t)(1U << i);
        GPIO_PinTypeDef pin;
        uint8_t bit;
        uint16_t grp;
        uint8_t shift;
        uint16_t mux_addr;
        uint8_t pull_addr;
        uint8_t mux_val, pull_val;

        if ((pin_mask & pbit) == 0U) {
            continue;
        }
        pin = pins[i];
        bit = (uint8_t)(pin & 0xFFU);
        grp = (uint16_t)(pin & 0xF00U);

        if (reg_gpio_in(pin) & bit)   out->in_mask |= pbit;
        if (reg_gpio_out(pin) & bit)  out->out_mask |= pbit;
        if (reg_gpio_oen(pin) & bit)  out->oen_mask |= pbit; /* 0=out en, 1=dis */
        if (reg_gpio_func(pin) & bit) out->func_mask |= pbit; /* 1=AS_GPIO */

        if (grp == GPIO_GROUPB) {
            /* TLSR8258 Port B input-enable resides in analog register 0xBD. */
            if (!pb_ie_loaded) {
                pb_ie = analog_read(areg_gpio_pb_ie);
                pb_ie_loaded = 1U;
            }
            if (pb_ie & bit) out->ie_mask |= pbit;
        } else {
            if (reg_gpio_ie(pin) & bit) out->ie_mask |= pbit;
        }

        shift = telink_pin_pair_shift(pin);
        mux_addr = (uint16_t)(0x5A8U + ((pin >> 8) << 1) + ((pin & 0xF0U) ? 1U : 0U));
        mux_val = (uint8_t)((REG_ADDR8(mux_addr) >> shift) & 0x03U);
        out->mux_packed |= (uint16_t)((uint16_t)mux_val << (2U * i));

        pull_addr = (uint8_t)(0x0EU + ((pin >> 8) << 1) + ((pin & 0xF0U) ? 1U : 0U));
        pull_val = (uint8_t)((analog_read(pull_addr) >> shift) & 0x03U);
        out->pull_packed |= (uint16_t)((uint16_t)pull_val << (2U * i));
    }

    spi_sp = reg_spi_sp;
    spi_ctrl = reg_spi_ctrl;
    out_en = reg_pin_i2c_spi_out_en;
    spi_en = reg_pin_i2c_spi_en;
    out->spi_mux = (uint8_t)(
        ((spi_sp & FLD_SPI_ENABLE)          ? 0x01U : 0U) |
        ((spi_ctrl & FLD_SPI_SHARE_MODE)    ? 0x02U : 0U) |
        ((out_en & FLD_PIN_PBGROUP_SPI_EN)  ? 0x04U : 0U) |
        ((out_en & FLD_PIN_PDGROUP_SPI_EN)  ? 0x08U : 0U) |
        ((spi_en & FLD_PIN_PB6_SPI_EN)      ? 0x10U : 0U) |
        ((spi_en & FLD_PIN_PD7_SPI_EN)      ? 0x20U : 0U) |
        ((spi_en & FLD_PIN_PB6_I2C_EN)      ? 0x40U : 0U) |
        ((spi_en & FLD_PIN_PD7_I2C_EN)      ? 0x80U : 0U));

    out->flags = (uint8_t)(EPD_REG_VALID_IN | EPD_REG_VALID_OUT |
                           EPD_REG_VALID_OEN | EPD_REG_VALID_IE |
                           EPD_REG_VALID_FUNC_MUX | EPD_REG_VALID_PULL |
                           EPD_REG_VALID_SPI_MUX);
}

static void telink_epd_factory_spi_init(void)
{
    /* Matches factory slot 02: SPI mode 0 / divider 2 / shared PB6,
     * PB7 GPIO D/C, PD4 RESET output with 10k pull-up, PA1 input. */
    epd_panel_hwspi_init_session();
    gpio_write(Q420_EPD_RESET, 1U);
    gpio_set_func(Q420_EPD_RESET, AS_GPIO);
    gpio_setup_up_down_resistor(Q420_EPD_RESET, PM_PIN_PULLUP_10K);
    gpio_set_output_en(Q420_EPD_RESET, 1);
    gpio_set_input_en(Q420_EPD_RESET, 1);
    gpio_set_output_en(Q420_EPD_BUSY, 0);
    gpio_set_func(Q420_EPD_BUSY, AS_GPIO);
    gpio_set_input_en(Q420_EPD_BUSY, 1);
    gpio_setup_up_down_resistor(Q420_EPD_BUSY, PM_PIN_UP_DOWN_FLOAT);
}

static const epd_diag_hal_t telink_epd_hal = {
    .acquire_pins_safe = telink_epd_acquire_pins_safe,
    .release_pins_safe = telink_epd_release_pins_safe,
    .set_cs = telink_epd_set_cs,
    .set_dc = telink_epd_set_dc,
    .set_clk = telink_epd_set_clk,
    .set_mosi = telink_epd_set_mosi,
    .set_reset = telink_epd_set_reset,
    .read_busy = telink_epd_read_busy,
    .delay_half_bit = telink_epd_delay_half_bit,
    .delay_half_bit_us = telink_epd_delay_half_bit_us,
    .get_tick = telink_epd_get_tick,
    /* TLSR8258 system timer is fixed at 16 MHz, even with 24 MHz CPU. */
    .ticks_per_ms = 16000U,
    .set_mosi_input = telink_epd_set_mosi_input,
    .set_mosi_output = telink_epd_set_mosi_output,
    .read_mosi = telink_epd_read_mosi,
    .set_pb5_floating = telink_epd_set_pb5_floating,
    .set_pb5_output_low = telink_epd_set_pb5_output_low,
    .hw_spi_write = epd_panel_hwspi_write_frame,
    .hw_spi_read = epd_panel_hwspi_read_frame,
    .read_panel_pin_mask = telink_epd_read_panel_pin_mask,
    .factory_spi_init = telink_epd_factory_spi_init,
    .factory_spi_release = epd_panel_hwspi_end_session,
    .read_panel_pin_regs = telink_epd_read_panel_pin_regs,
};

void epd_diag_init(void)
{
    /* Never initialize or clock the EPD on boot; gpio_diag_init() leaves pins as inputs. */
    epd_diag_ctx_init(&epd_diag_ctx);
}

uint8_t epd_diag_is_acquired(void)
{
    return epd_diag_ctx_is_acquired(&epd_diag_ctx);
}

uint8_t epd_diag_blocks_gpio(void)
{
    return (epd_diag_ctx_blocks_gpio(&epd_diag_ctx) || epd_script_blocks_resources()) ? 1U : 0U;
}

epd_diag_ctx_t *epd_diag_get_ctx(void)
{
    return &epd_diag_ctx;
}

const epd_diag_hal_t *epd_diag_get_hal(void)
{
    return &telink_epd_hal;
}

uint8_t epd_diag_get_led_activity(uint8_t *event_seq)
{
    return epd_diag_ctx_get_led_activity(&epd_diag_ctx, event_seq);
}

_attribute_ram_code_ uint8_t epd_diag_handle_command(
    const uint8_t *req,
    uint16_t req_len,
    uint8_t *resp,
    uint8_t resp_max_len)
{
    /* Block conflicting Phase 2/3 ops while a script owns the execution resource. */
    if (epd_script_blocks_resources() && req != 0 && req_len >= 1U) {
        uint8_t op = req[0];
        if (op == EPD_DIAG_CMD_ACQUIRE || op == EPD_DIAG_CMD_QUEUE_SPI ||
            op == EPD_DIAG_CMD_SET_RESET || op == EPD_DIAG_CMD_RELEASE ||
            op == EPD_DIAG_CMD_READ_SPI || op == EPD_DIAG_CMD_HARDWARE_SPI ||
            (op == EPD_DIAG_CMD_POWER_PB5 &&
             (req_len < 2U || req[1] != EPD_DIAG_PB5_OP_QUERY)) ||
            op == EPD_TX_CMD_BEGIN || op == EPD_TX_CMD_APPEND ||
            op == EPD_TX_CMD_COMMIT || op == EPD_TX_CMD_ABORT ||
            op == EPD_TX_CMD_SET_TIMING) {
            return epd_diag_error(resp, resp_max_len, EPD_SCR_ERR_BUSY);
        }
    }
    return epd_diag_handle_command_with_hal(
        req, req_len, resp, resp_max_len, &epd_diag_ctx, &telink_epd_hal);
}

_attribute_ram_code_ void epd_diag_process(void)
{
    epd_diag_process_with_hal(&epd_diag_ctx, &telink_epd_hal);
}

_attribute_ram_code_ void epd_diag_on_disconnect(void)
{
    epd_diag_force_release_with_hal(&epd_diag_ctx, &telink_epd_hal);
}

#endif /* EPD_DIAG_HOST_TEST */
