#include "epd_diag.h"

#ifndef EPD_DIAG_HOST_TEST
#include "tl_common.h"
#include "app_config.h"
#include "drivers.h"
#include "drivers/8258/gpio_8258.h"
#include "gpio_diag.h"

/*
 * Canonical verified Hanshow 420Q-N EPD GPIO mapping.
 * DO NOT use Telink hardware SPI group B6B7D2D7 (conflicts with PB7 = D/C).
 * DO NOT touch PA7 (SWire), PB4/PD3 (LEDs), PC5 (unverified enable), or NFC pins.
 */
#define Q420_EPD_CLK    GPIO_PD7
#define Q420_EPD_MOSI   GPIO_PB6
#define Q420_EPD_DC     GPIO_PB7
#define Q420_EPD_RESET  GPIO_PD4
#define Q420_EPD_BUSY   GPIO_PA1 /* Input only */
#define Q420_EPD_CS     GPIO_PD2

/* Conservative software SPI half-bit delay in microseconds. */
#define Q420_SPI_HALF_BIT_US 5U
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

static void epd_diag_clear_queue(epd_diag_ctx_t *ctx)
{
    ctx->queue_head = 0U;
    ctx->queue_tail = 0U;
    ctx->queue_count = 0U;
    ctx->active_started = 0U;
    ctx->active_offset = 0U;
}

static uint8_t epd_diag_pending_bytes(const epd_diag_ctx_t *ctx)
{
    uint16_t total = 0U;
    for (uint8_t i = 0U; i < ctx->queue_count; ++i) {
        uint8_t idx = (uint8_t)((ctx->queue_tail + i) % EPD_DIAG_QUEUE_CAP);
        total += ctx->queue[idx].len;
    }
    if (ctx->active_started && ctx->queue_count > 0U && total >= ctx->active_offset) {
        total -= ctx->active_offset;
    }
    return (total > 255U) ? 255U : (uint8_t)total;
}

static void epd_diag_spi_write_byte_msb(uint8_t byte, const epd_diag_hal_t *hal)
{
    /* SPI Mode 0 (CPOL=0, CPHA=0), MSB-first */
    for (uint8_t mask = 0x80U; mask != 0U; mask >>= 1) {
        hal->set_clk(0U);
        hal->set_mosi((byte & mask) ? 1U : 0U);
        hal->delay_half_bit();
        hal->set_clk(1U);
        hal->delay_half_bit();
    }
    hal->set_clk(0U);
}

uint8_t epd_diag_is_command(uint8_t opcode)
{
    return (opcode >= EPD_DIAG_CMD_CAPS && opcode <= EPD_DIAG_CMD_STATUS);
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
}

uint8_t epd_diag_ctx_is_acquired(const epd_diag_ctx_t *ctx)
{
    if (ctx == 0) {
        return false;
    }
    return (ctx->state == EPD_DIAG_STATE_ACQUIRED ||
            ctx->state == EPD_DIAG_STATE_BUSY);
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
        for (uint8_t i = 0U; i < data_len; ++i) {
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

    default:
        return epd_diag_error(resp, resp_max_len, EPD_DIAG_ERR_UNKNOWN_CMD);
    }
}

void epd_diag_process_with_hal(epd_diag_ctx_t *ctx, const epd_diag_hal_t *hal)
{
    if (ctx == 0 || hal == 0 || ctx->state != EPD_DIAG_STATE_BUSY) {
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
        epd_diag_spi_write_byte_msb(job->data[ctx->active_offset], hal);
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
    if (epd_diag_ctx_is_acquired(ctx)) {
        /* Deassert CS before floating the output drivers. */
        hal->set_cs(1U);
        hal->set_clk(0U);
        hal->release_pins_safe();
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

static void telink_epd_set_cs(uint8_t level)    { gpio_write(Q420_EPD_CS, level ? 1U : 0U); }
static void telink_epd_set_dc(uint8_t level)    { gpio_write(Q420_EPD_DC, level ? 1U : 0U); }
static void telink_epd_set_clk(uint8_t level)   { gpio_write(Q420_EPD_CLK, level ? 1U : 0U); }
static void telink_epd_set_mosi(uint8_t level)  { gpio_write(Q420_EPD_MOSI, level ? 1U : 0U); }
static void telink_epd_set_reset(uint8_t level) { gpio_write(Q420_EPD_RESET, level ? 1U : 0U); }
static uint8_t telink_epd_read_busy(void)       { return gpio_read(Q420_EPD_BUSY) ? 1U : 0U; }
static void telink_epd_delay_half_bit(void)     { WaitUs(Q420_SPI_HALF_BIT_US); }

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

_attribute_ram_code_ uint8_t epd_diag_handle_command(
    const uint8_t *req,
    uint16_t req_len,
    uint8_t *resp,
    uint8_t resp_max_len)
{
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
