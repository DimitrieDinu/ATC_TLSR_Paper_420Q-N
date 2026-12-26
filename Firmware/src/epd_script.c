#include "epd_script.h"

#ifndef EPD_SCRIPT_HOST_TEST
#include "tl_common.h"
#include "app_config.h"
#include "drivers.h"
#endif

#define SCR_WAIT_NONE  0U
#define SCR_WAIT_DELAY 1U
#define SCR_WAIT_BUSY  2U

/* Reserved sampling tags: 0xFC transition complete, 0xFD global timeout,
 * 0xFE BUSY wait entered, 0xFF BUSY wait expired. */
#define SCR_TAG_BUSY_READY    0xFCU
#define SCR_TAG_GLOBAL_TMO    0xFDU
#define SCR_TAG_BUSY_ENTER    0xFEU
#define SCR_TAG_BUSY_TMO      0xFFU

static uint16_t scr_elapsed_ms(uint32_t start, const epd_diag_hal_t *hal)
{
    uint32_t t;
    if (hal->get_tick == 0 || hal->ticks_per_ms == 0U) return 0U;
    t = (uint32_t)(hal->get_tick() - start) / hal->ticks_per_ms;
    return t > 65535U ? 65535U : (uint16_t)t;
}

static void scr_sample_io(epd_script_ctx_t *ctx, const epd_diag_hal_t *hal, uint8_t tag)
{
    epd_scr_io_sample_t *e;
    uint8_t lv = 0U;
    if (ctx->io_trace_count >= EPD_SCR_IO_TRACE_CAP) {
        ctx->io_trace_overflow = 1U;
        return;
    }
    if (ctx->run_mode == EPD_SCR_MODE_DRY_RUN) {
        /* Dry-run samples never touch physical GPIOs. */
        lv = (uint8_t)(0x80U |
            (ctx->dry_busy_sim ? 0x01U : 0U) |
            (ctx->dry_reset ? 0x02U : 0U) |
            (ctx->dry_cs ? 0x08U : 0U) |
            (ctx->dry_dc ? 0x10U : 0U) |
            (ctx->dry_mosi ? 0x20U : 0U) |
            (ctx->dry_clk ? 0x40U : 0U));
    } else {
        /* Auto-samples are skipped on host fixtures without the read-only HAL. */
        if (hal->read_panel_pin_mask == 0) return;
        lv = (uint8_t)(hal->read_panel_pin_mask() & 0x7FU);
    }
    e = &ctx->io_trace[ctx->io_trace_count++];
    e->elapsed_ms = scr_elapsed_ms(ctx->run_start_tick, hal);
    e->tag = tag;
    e->levels = lv;
}

static void scr_sample_regs(
    epd_script_ctx_t *ctx,
    const epd_diag_hal_t *hal,
    uint8_t tag,
    uint8_t pin_mask)
{
    epd_scr_reg_sample_t *e;
    pin_mask &= EPD_REG_PIN_MASK_ALL;
    if (pin_mask == 0U) {
        return;
    }
    if (ctx->reg_trace_count >= EPD_SCR_REG_TRACE_CAP) {
        ctx->reg_trace_overflow = 1U;
        return;
    }
    if (ctx->run_mode != EPD_SCR_MODE_DRY_RUN && hal->read_panel_pin_regs == 0) {
        return;
    }
    e = &ctx->reg_trace[ctx->reg_trace_count++];
    e->elapsed_ms = scr_elapsed_ms(ctx->run_start_tick, hal);
    e->tag = tag;
    if (ctx->run_mode == EPD_SCR_MODE_DRY_RUN) {
        /* Dry-run never invokes physical register callbacks. */
        uint8_t pb5_driven = (ctx->dry_pb5 == EPD_DIAG_PB5_STATE_DRIVEN_LOW) ? 1U : 0U;
        uint8_t in_m = (uint8_t)(
            (ctx->dry_busy_sim ? 0x01U : 0U) |
            (ctx->dry_reset ? 0x02U : 0U) |
            (pb5_driven ? 0U : 0x04U) |
            ((!ctx->factory_spi_active && ctx->dry_cs) ? 0x08U : 0U) |
            (ctx->dry_dc ? 0x10U : 0U) |
            (ctx->dry_mosi ? 0x20U : 0U) |
            (ctx->dry_clk ? 0x40U : 0U));
        uint8_t out_m = (uint8_t)(
            (ctx->dry_reset ? 0x02U : 0U) |
            (ctx->dry_cs ? 0x08U : 0U) |
            (ctx->dry_dc ? 0x10U : 0U) |
            (ctx->dry_mosi ? 0x20U : 0U) |
            (ctx->dry_clk ? 0x40U : 0U));
        /* Raw Telink OEN: 0=output enabled, 1=output disabled */
        uint8_t oen_m = (uint8_t)(0x01U | (pb5_driven ? 0U : 0x04U));
        uint8_t ie_m = (uint8_t)(ctx->factory_spi_active ? (0x7FU & ~0x08U) : 0x7FU);
        uint8_t func_m = (uint8_t)(ctx->factory_spi_active ? (0x7FU & ~(0x20U | 0x40U)) : 0x7FU);

        e->reg.pin_mask = pin_mask;
        e->reg.in_mask = (uint8_t)(in_m & pin_mask);
        e->reg.out_mask = (uint8_t)(out_m & pin_mask);
        e->reg.oen_mask = (uint8_t)(oen_m & pin_mask);
        e->reg.ie_mask = (uint8_t)(ie_m & pin_mask);
        e->reg.func_mask = (uint8_t)(func_m & pin_mask);
        e->reg.mux_packed = 0U;
        e->reg.pull_packed = 0U;
        e->reg.spi_mux = ctx->factory_spi_active ? 0x3FU : 0x00U;
        e->reg.flags = (uint8_t)(EPD_REG_VALID_SIMULATED | EPD_REG_VALID_IN |
                                 EPD_REG_VALID_OUT | EPD_REG_VALID_OEN |
                                 EPD_REG_VALID_IE | EPD_REG_VALID_FUNC_MUX |
                                 EPD_REG_VALID_SPI_MUX);
    } else {
        hal->read_panel_pin_regs(pin_mask, &e->reg);
        e->reg.pin_mask = pin_mask;
        e->reg.in_mask &= pin_mask;
        e->reg.out_mask &= pin_mask;
        e->reg.oen_mask &= pin_mask;
        e->reg.ie_mask &= pin_mask;
        e->reg.func_mask &= pin_mask;
        e->reg.flags &= (uint8_t)(0xFFU ^ EPD_REG_VALID_SIMULATED);
    }
}

static uint8_t scr_error(uint8_t *resp, uint8_t max_len, uint8_t code)
{
    if (resp == 0 || max_len < 2U) {
        return 0U;
    }
    resp[0] = EPD_DIAG_RSP_ERROR;
    resp[1] = code;
    return 2U;
}

static uint16_t scr_read_u16_le(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static void scr_set_led_event(epd_script_ctx_t *ctx, uint8_t ev)
{
    ctx->led_event = ev;
    ctx->led_event_seq++;
}

static void scr_disarm(epd_script_ctx_t *ctx)
{
    ctx->arm_active = 0U;
    ctx->arm_script_id = 0U;
    ctx->arm_start_tick = 0U;
}

static uint8_t scr_is_running(const epd_script_ctx_t *ctx)
{
    return (ctx->state == EPD_SCR_STATE_RUNNING ||
            ctx->state == EPD_SCR_STATE_WAITING) ? 1U : 0U;
}

static uint8_t scr_arm_is_valid(
    epd_script_ctx_t *ctx,
    const epd_diag_hal_t *hal)
{
    if (!ctx->arm_active || ctx->arm_script_id != ctx->script_id) {
        return 0U;
    }
    if (hal->get_tick != 0 && hal->ticks_per_ms != 0U) {
        uint32_t elapsed = (uint32_t)(hal->get_tick() - ctx->arm_start_tick);
        uint32_t limit = (uint32_t)(EPD_SCR_ARM_TIMEOUT_MS * hal->ticks_per_ms);
        if (elapsed >= limit) {
            scr_disarm(ctx);
            return 0U;
        }
    }
    return 1U;
}

static void scr_dry_set_cs(epd_script_ctx_t *ctx, uint8_t lvl)
{
    if (ctx->dry_cs && !lvl) {
        ctx->dry_cs_low_edges++;
    } else if (!ctx->dry_cs && lvl) {
        ctx->dry_cs_high_edges++;
    }
    ctx->dry_cs = lvl ? 1U : 0U;
}

static void scr_dry_set_dc(epd_script_ctx_t *ctx, uint8_t lvl)
{
    uint8_t norm = lvl ? 1U : 0U;
    if (norm != ctx->dry_dc) {
        ctx->dry_dc_changes++;
    }
    ctx->dry_dc = norm;
}

static void scr_dry_write_byte(epd_script_ctx_t *ctx, uint8_t byte)
{
    uint8_t mask;
    for (mask = 0x80U; mask != 0U; mask >>= 1) {
        ctx->dry_clk = 0U;
        ctx->dry_mosi = (byte & mask) ? 1U : 0U;
        ctx->dry_clk = 1U;
    }
    ctx->dry_clk = 0U;
}

static void scr_abort_internal(
    epd_script_ctx_t *ctx,
    epd_diag_ctx_t *diag_ctx,
    const epd_diag_hal_t *hal,
    uint8_t final_state,
    uint8_t err_code)
{
    if (ctx->run_mode == EPD_SCR_MODE_PHYSICAL && scr_is_running(ctx)) {
        /* Disable persistent HW SPI before restoring/floating GPIO ownership. */
        if (ctx->factory_spi_active && hal->factory_spi_release != 0) {
            hal->factory_spi_release();
        }
        /* Delegate ALL physical pin and PB5 cleanup to the shared owner. */
        if (diag_ctx != 0) {
            epd_diag_force_release_with_hal(diag_ctx, hal);
        } else {
            hal->set_cs(1U);
            hal->set_clk(0U);
            hal->release_pins_safe();
        }
    } else if (ctx->run_mode == EPD_SCR_MODE_DRY_RUN) {
        scr_dry_set_cs(ctx, 1U);
        ctx->dry_clk = 0U;
    }
    ctx->factory_spi_active = 0U;
    ctx->cs_low = 0U;
    ctx->implicit_cs = 0U;
    ctx->spi_offset = 0U;
    ctx->wait_kind = SCR_WAIT_NONE;
    ctx->state = final_state;
    /* A failed/aborted run must not expose a partial read as valid data. */
    ctx->read_valid = 0U;
    ctx->read_len = 0U;
    ctx->read_simulated = 0U;
    ctx->read_has_observation = 0U;
    ctx->last_err = err_code;
    ctx->err_offset = ctx->pc;
    scr_disarm(ctx);
    if (final_state == EPD_SCR_STATE_ERROR) {
        scr_set_led_event(ctx, EPD_LED_ACTIVITY_SCR_ERROR);
    }
}

/* Standard CRC16-CCITT (poly 0x1021, init 0xFFFF) */
uint16_t epd_script_crc16(const uint8_t *data, uint16_t len)
{
    uint16_t crc = 0xFFFFU;
    uint16_t i;
    for (i = 0U; i < len; ++i) {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        uint8_t b;
        for (b = 0U; b < 8U; ++b) {
            if (crc & 0x8000U) {
                crc = (uint16_t)((crc << 1) ^ 0x1021U);
            } else {
                crc = (uint16_t)(crc << 1);
            }
        }
    }
    return crc;
}

static uint8_t scr_validate_buffer(
    const epd_script_ctx_t *ctx,
    uint8_t *out_inst_count,
    uint16_t *out_err_off)
{
    if (ctx->rx_len != ctx->expected_len || ctx->expected_len == 0U) {
        *out_err_off = ctx->rx_len;
        return EPD_SCR_ERR_BAD_LENGTH;
    }
    if (ctx->has_crc) {
        uint16_t crc = epd_script_crc16(ctx->buf, ctx->expected_len);
        if (crc != ctx->expected_crc) {
            *out_err_off = 0U;
            return EPD_SCR_ERR_CRC_MISMATCH;
        }
    }

    uint16_t off = 0U;
    uint8_t cs_low = 0U;
    uint8_t selected_spi = EPD_SCR_SPI_SOFTWARE;
    uint8_t inst_count = 0U;
    uint8_t saw_end = 0U;

    while (off < ctx->expected_len) {
        if ((uint16_t)(off + 2U) > ctx->expected_len) {
            *out_err_off = off;
            return EPD_SCR_ERR_TRUNCATED;
        }
        uint8_t op = ctx->buf[off];
        uint8_t len = ctx->buf[off + 1U];
        if ((uint16_t)(off + 2U + len) > ctx->expected_len) {
            *out_err_off = off;
            return EPD_SCR_ERR_TRUNCATED;
        }
        if (inst_count >= EPD_SCR_MAX_INST) {
            *out_err_off = off;
            return EPD_SCR_ERR_MAX_INST;
        }
        const uint8_t *payload = &ctx->buf[off + 2U];

        switch (op) {
        case EPD_SCR_OP_SPI_CMD:
        case EPD_SCR_OP_SPI_DATA:
            if (len == 0U || len > EPD_SCR_MAX_SPI_PER_INST) {
                *out_err_off = off;
                return EPD_SCR_ERR_BAD_LENGTH;
            }
            break;

        case EPD_SCR_OP_DELAY_MS: {
            if (len != 2U) {
                *out_err_off = off;
                return EPD_SCR_ERR_BAD_LENGTH;
            }
            if (cs_low) {
                *out_err_off = off;
                return EPD_SCR_ERR_CS_FORBIDDEN;
            }
            uint16_t ms = scr_read_u16_le(payload);
            if (ms > EPD_SCR_MAX_DELAY_MS) {
                *out_err_off = off;
                return EPD_SCR_ERR_BAD_LENGTH;
            }
            break;
        }

        case EPD_SCR_OP_SPI_READ:
            /* Integrated read does not run inside explicit CS framing: helper
             * handles both the command and read phases atomically. */
            if (len != 5U || cs_low) {
                *out_err_off = off;
                return cs_low ? EPD_SCR_ERR_CS_FORBIDDEN : EPD_SCR_ERR_BAD_LENGTH;
            }
            if (payload[0] == 0U || payload[0] > EPD_DIAG_MAX_READ_LEN ||
                payload[1] > EPD_DIAG_TYPE_DATA ||
                payload[2] > 1U ||
                payload[4] > EPD_DIAG_READ_CS_SPLIT ||
                (!payload[2] && payload[4] == EPD_DIAG_READ_CS_SPLIT) ||
                /* Hardware backend uses CMD+DATA read protocol only. */
                (selected_spi == EPD_SCR_SPI_HARDWARE &&
                 (payload[1] != EPD_DIAG_TYPE_DATA || payload[2] != 1U))) {
                *out_err_off = off;
                return EPD_DIAG_ERR_INVALID_PARAM;
            }
            break;

        case EPD_SCR_OP_SET_SPI_BACKEND:
            if (len != 1U || payload[0] > EPD_SCR_SPI_HARDWARE) {
                *out_err_off = off;
                return EPD_DIAG_ERR_INVALID_PARAM;
            }
            if (cs_low) {
                *out_err_off = off;
                return EPD_SCR_ERR_CS_FORBIDDEN;
            }
            selected_spi = payload[0];
            break;

        case EPD_SCR_OP_FACTORY_SPI_SETUP:
            if (len != 1U || payload[0] > 1U || cs_low) {
                *out_err_off = off;
                return EPD_DIAG_ERR_INVALID_PARAM;
            }
            break;

        case EPD_SCR_OP_SAMPLE_IO:
            if (len != 1U || payload[0] >= SCR_TAG_BUSY_READY) {
                *out_err_off = off;
                return EPD_DIAG_ERR_INVALID_PARAM;
            }
            if (cs_low) {
                *out_err_off = off;
                return EPD_SCR_ERR_CS_FORBIDDEN;
            }
            break;

        case EPD_SCR_OP_SAMPLE_GPIO_REGS:
            if (len != 2U) {
                *out_err_off = off;
                return EPD_SCR_ERR_BAD_LENGTH;
            }
            if (cs_low) {
                *out_err_off = off;
                return EPD_SCR_ERR_CS_FORBIDDEN;
            }
            if (payload[0] >= SCR_TAG_BUSY_READY ||
                payload[1] == 0U ||
                (payload[1] & (uint8_t)(0xFFU ^ EPD_REG_PIN_MASK_ALL)) != 0U) {
                *out_err_off = off;
                return EPD_DIAG_ERR_INVALID_PARAM;
            }
            break;

        case EPD_SCR_OP_SET_PB5:
            /* Power changes with CS active could interrupt an SPI transaction. */
            if (len != 1U) {
                *out_err_off = off;
                return EPD_SCR_ERR_BAD_LENGTH;
            }
            if (cs_low) {
                *out_err_off = off;
                return EPD_SCR_ERR_CS_FORBIDDEN;
            }
            if (payload[0] != EPD_DIAG_PB5_OP_FLOAT &&
                payload[0] != EPD_DIAG_PB5_OP_DRIVE_LOW) {
                *out_err_off = off;
                return EPD_DIAG_ERR_INVALID_PARAM;
            }
            break;

        case EPD_SCR_OP_SET_RESET:
            if (len != 1U) {
                *out_err_off = off;
                return EPD_SCR_ERR_BAD_LENGTH;
            }
            if (cs_low) {
                *out_err_off = off;
                return EPD_SCR_ERR_CS_FORBIDDEN;
            }
            if (payload[0] != 0U && payload[0] != 1U) {
                *out_err_off = off;
                return EPD_DIAG_ERR_INVALID_PARAM;
            }
            break;

        case EPD_SCR_OP_WAIT_BUSY: {
            if (len != 3U) {
                *out_err_off = off;
                return EPD_SCR_ERR_BAD_LENGTH;
            }
            if (payload[0] != 0U && payload[0] != 1U) {
                *out_err_off = off;
                return EPD_DIAG_ERR_INVALID_PARAM;
            }
            uint16_t tmo = scr_read_u16_le(&payload[1]);
            if (tmo == 0U || tmo > EPD_SCR_MAX_BUSY_TIMEOUT_MS) {
                *out_err_off = off;
                return EPD_SCR_ERR_BAD_LENGTH;
            }
            break;
        }

        case EPD_SCR_OP_CS_BEGIN:
            /* HW backend owns CS per frame; explicit framing is SW-only. */
            if (selected_spi == EPD_SCR_SPI_HARDWARE) {
                *out_err_off = off;
                return EPD_SCR_ERR_CS_FORBIDDEN;
            }
            if (len != 0U) {
                *out_err_off = off;
                return EPD_SCR_ERR_BAD_LENGTH;
            }
            if (cs_low) {
                *out_err_off = off;
                return EPD_SCR_ERR_CS_BALANCE;
            }
            cs_low = 1U;
            break;

        case EPD_SCR_OP_CS_END:
            if (len != 0U) {
                *out_err_off = off;
                return EPD_SCR_ERR_BAD_LENGTH;
            }
            if (!cs_low) {
                *out_err_off = off;
                return EPD_SCR_ERR_CS_BALANCE;
            }
            cs_low = 0U;
            break;

        case EPD_SCR_OP_END:
            if (len != 0U) {
                *out_err_off = off;
                return EPD_SCR_ERR_BAD_LENGTH;
            }
            if (cs_low) {
                *out_err_off = off;
                return EPD_SCR_ERR_CS_BALANCE;
            }
            if ((uint16_t)(off + 2U) != ctx->expected_len) {
                *out_err_off = (uint16_t)(off + 2U);
                return EPD_SCR_ERR_BAD_LENGTH;
            }
            saw_end = 1U;
            break;

        default:
            *out_err_off = off;
            return EPD_SCR_ERR_UNKNOWN_OP;
        }

        inst_count++;
        off = (uint16_t)(off + 2U + len);
    }

    if (!saw_end) {
        *out_err_off = ctx->expected_len;
        return EPD_SCR_ERR_MISSING_END;
    }

    *out_inst_count = inst_count;
    *out_err_off = 0U;
    return EPD_DIAG_OK;
}

uint8_t epd_script_is_command(uint8_t opcode)
{
    return (opcode >= EPD_SCR_CMD_CAPS && opcode <= EPD_SCR_CMD_READ_REG_TRACE) ? 1U : 0U;
}

void epd_script_ctx_init(epd_script_ctx_t *ctx)
{
    if (ctx == 0) {
        return;
    }
    ctx->state = EPD_SCR_STATE_EMPTY;
    ctx->script_id = 0U;
    ctx->next_script_id = 1U;
    ctx->run_mode = EPD_SCR_MODE_DRY_RUN;
    ctx->spi_backend = EPD_SCR_SPI_SOFTWARE;
    ctx->has_crc = 0U;
    ctx->expected_crc = 0U;
    ctx->expected_len = 0U;
    ctx->rx_len = 0U;
    scr_disarm(ctx);
    ctx->cs_low = 0U;
    ctx->implicit_cs = 0U;
    ctx->spi_offset = 0U;
    ctx->inst_done = 0U;
    ctx->inst_total = 0U;
    ctx->last_err = EPD_DIAG_OK;
    ctx->wait_kind = SCR_WAIT_NONE;
    ctx->wait_expected = 0U;
    ctx->dry_busy_sim = 0U;
    ctx->last_busy_level = 0U;
    ctx->busy_was_simulated = 0U;
    ctx->pc = 0U;
    ctx->err_offset = 0U;
    ctx->spi_bytes_sent = 0U;
    ctx->read_valid = 0U;
    ctx->read_len = 0U;
    ctx->read_simulated = 0U;
    ctx->read_has_observation = 0U;
    ctx->read_framing = 0U;
    ctx->run_start_tick = 0U;
    ctx->wait_start_tick = 0U;
    ctx->wait_timeout_ticks = 0U;
    ctx->io_trace_count = 0U;
    ctx->io_trace_overflow = 0U;
    ctx->reg_trace_count = 0U;
    ctx->reg_trace_overflow = 0U;
    ctx->factory_spi_active = 0U;
    ctx->run_has_started = 0U;
    ctx->dry_cs = 1U;
    ctx->dry_dc = 0U;
    ctx->dry_clk = 0U;
    ctx->dry_mosi = 0U;
    ctx->dry_reset = 1U;
    ctx->dry_pb5 = EPD_DIAG_PB5_STATE_FLOATING;
    ctx->dry_cs_low_edges = 0U;
    ctx->dry_cs_high_edges = 0U;
    ctx->dry_dc_changes = 0U;
    ctx->led_event = EPD_LED_ACTIVITY_NONE;
    ctx->led_event_seq = 0U;
}

uint8_t epd_script_ctx_blocks_resources(const epd_script_ctx_t *ctx)
{
    if (ctx == 0) {
        return 0U;
    }
    return scr_is_running(ctx);
}

uint8_t epd_script_ctx_get_led_activity(const epd_script_ctx_t *ctx, uint8_t *event_seq)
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
    if (scr_is_running(ctx)) {
        return (ctx->run_mode == EPD_SCR_MODE_PHYSICAL)
            ? EPD_LED_ACTIVITY_EXEC_SCR_PHYS
            : EPD_LED_ACTIVITY_EXEC_DRY;
    }
    return ctx->led_event;
}

uint8_t epd_script_handle_command_with_hal(
    const uint8_t *req,
    uint16_t req_len,
    uint8_t *resp,
    uint8_t resp_max_len,
    epd_script_ctx_t *ctx,
    epd_diag_ctx_t *diag_ctx,
    const epd_diag_hal_t *hal)
{
    if (req == 0 || resp == 0 || ctx == 0 || hal == 0 || resp_max_len < 2U) {
        return 0U;
    }
    if (req_len == 0U) {
        return scr_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
    }

    uint8_t cmd = req[0];

    switch (cmd) {
    case EPD_SCR_CMD_CAPS: {
        if (req_len != 1U) {
            return scr_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (resp_max_len < 12U) {
            return 0U;
        }
        resp[0] = EPD_SCR_RSP_CAPS;
        resp[1] = EPD_SCR_VERSION;
        resp[2] = (uint8_t)(EPD_SCR_BUF_CAP & 0xFFU);
        resp[3] = (uint8_t)((EPD_SCR_BUF_CAP >> 8) & 0xFFU);
        resp[4] = EPD_SCR_MAX_APPEND;
        resp[5] = EPD_SCR_MAX_INST;
        resp[6] = EPD_SCR_MAX_SPI_PER_TICK;
        resp[7] = (uint8_t)(EPD_SCR_MAX_DELAY_MS & 0xFFU);
        resp[8] = (uint8_t)((EPD_SCR_MAX_DELAY_MS >> 8) & 0xFFU);
        resp[9] = (uint8_t)(EPD_SCR_MAX_BUSY_TIMEOUT_MS & 0xFFU);
        resp[10] = (uint8_t)((EPD_SCR_MAX_BUSY_TIMEOUT_MS >> 8) & 0xFFU);
        resp[11] = (uint8_t)(EPD_SCR_CAP_DRY_RUN | EPD_SCR_CAP_CRC16 | EPD_SCR_CAP_EXPLICIT_ARM | EPD_SCR_CAP_PB5_SCRIPT | EPD_SCR_CAP_INLINE_READ | EPD_SCR_CAP_READ_OBSERVE | EPD_SCR_CAP_SPI_BACKEND | EPD_SCR_CAP_IO_TRACE);
        return 12U;
    }

    case EPD_SCR_CMD_EXT_CAPS: {
        /* CC version flags: 0x01 = pre-reset factory SPI 0x0C,
         * 0x02 = register-level GPIO telemetry 0x0D / 0x4D. */
        if (req_len != 1U) {
            return scr_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (resp_max_len < 3U) return 0U;
        resp[0] = EPD_SCR_RSP_EXT_CAPS;
        resp[1] = 1U;
        resp[2] = (uint8_t)(EPD_SCR_EXT_CAP_FACTORY_SPI | EPD_SCR_EXT_CAP_REG_TRACE);
        return 3U;
    }

    case EPD_SCR_CMD_BEGIN: {
        if (req_len != 3U && req_len != 5U) {
            return scr_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (scr_is_running(ctx)) {
            return scr_error(resp, resp_max_len, EPD_SCR_ERR_BUSY);
        }
        uint16_t total_len = scr_read_u16_le(&req[1]);
        if (total_len == 0U || total_len > EPD_SCR_BUF_CAP) {
            return scr_error(resp, resp_max_len, EPD_SCR_ERR_BAD_LENGTH);
        }
        if (resp_max_len < 4U) {
            return 0U;
        }
        ctx->script_id = ctx->next_script_id++;
        if (ctx->next_script_id == 0U) {
            ctx->next_script_id = 1U;
        }
        ctx->expected_len = total_len;
        ctx->rx_len = 0U;
        if (req_len == 5U) {
            ctx->has_crc = 1U;
            ctx->expected_crc = scr_read_u16_le(&req[3]);
        } else {
            ctx->has_crc = 0U;
            ctx->expected_crc = 0U;
        }
        ctx->state = EPD_SCR_STATE_UPLOADING;
        ctx->inst_total = 0U;
        ctx->inst_done = 0U;
        ctx->pc = 0U;
        ctx->err_offset = 0U;
        ctx->last_err = EPD_DIAG_OK;
        ctx->spi_bytes_sent = 0U;
        ctx->read_valid = 0U;
        ctx->read_len = 0U;
        ctx->read_simulated = 0U;
        ctx->read_has_observation = 0U;
        ctx->read_framing = 0U;
        ctx->busy_was_simulated = 0U;
        ctx->io_trace_count = 0U;
        ctx->io_trace_overflow = 0U;
        ctx->reg_trace_count = 0U;
        ctx->reg_trace_overflow = 0U;
        ctx->factory_spi_active = 0U;
        ctx->run_has_started = 0U;
        scr_disarm(ctx);

        resp[0] = EPD_SCR_RSP_BEGIN;
        resp[1] = ctx->script_id;
        resp[2] = ctx->state;
        resp[3] = EPD_DIAG_OK;
        return 4U;
    }

    case EPD_SCR_CMD_APPEND: {
        if (req_len < 6U) {
            return scr_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (scr_is_running(ctx)) {
            return scr_error(resp, resp_max_len, EPD_SCR_ERR_BUSY);
        }
        uint8_t sid = req[1];
        uint16_t off = scr_read_u16_le(&req[2]);
        uint8_t len = req[4];
        if (sid != ctx->script_id ||
            (ctx->state != EPD_SCR_STATE_UPLOADING &&
             ctx->state != EPD_SCR_STATE_VALIDATED)) {
            return scr_error(resp, resp_max_len, EPD_SCR_ERR_BAD_ID);
        }
        if (len == 0U || len > EPD_SCR_MAX_APPEND ||
            req_len != (uint16_t)(5U + len)) {
            return scr_error(resp, resp_max_len, EPD_SCR_ERR_BAD_LENGTH);
        }
        /* Idempotent retry of the immediately preceding packet. */
        if ((uint16_t)(off + len) == ctx->rx_len && off < ctx->rx_len) {
            uint8_t i;
            uint8_t same = 1U;
            for (i = 0U; i < len; ++i) {
                if (ctx->buf[off + i] != req[5U + i]) {
                    same = 0U;
                    break;
                }
            }
            if (!same) {
                return scr_error(resp, resp_max_len, EPD_SCR_ERR_BAD_OFFSET);
            }
        } else if (off != ctx->rx_len ||
                   (uint16_t)(off + len) > ctx->expected_len) {
            return scr_error(resp, resp_max_len, EPD_SCR_ERR_BAD_OFFSET);
        } else {
            uint8_t i;
            for (i = 0U; i < len; ++i) {
                ctx->buf[off + i] = req[5U + i];
            }
            ctx->rx_len = (uint16_t)(off + len);
            /* Any modification invalidates validation and expires physical arming. */
            ctx->state = EPD_SCR_STATE_UPLOADING;
            ctx->inst_total = 0U;
            scr_disarm(ctx);
        }
        if (resp_max_len < 6U) {
            return 0U;
        }
        resp[0] = EPD_SCR_RSP_APPEND;
        resp[1] = ctx->script_id;
        resp[2] = (uint8_t)(ctx->rx_len & 0xFFU);
        resp[3] = (uint8_t)((ctx->rx_len >> 8) & 0xFFU);
        resp[4] = ctx->state;
        resp[5] = EPD_DIAG_OK;
        return 6U;
    }

    case EPD_SCR_CMD_VALIDATE: {
        if (req_len != 2U) {
            return scr_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (scr_is_running(ctx)) {
            return scr_error(resp, resp_max_len, EPD_SCR_ERR_BUSY);
        }
        if (req[1] != ctx->script_id || ctx->script_id == 0U) {
            return scr_error(resp, resp_max_len, EPD_SCR_ERR_BAD_ID);
        }
        uint8_t inst_count = 0U;
        uint16_t err_off = 0U;
        uint8_t err = scr_validate_buffer(ctx, &inst_count, &err_off);
        if (err != EPD_DIAG_OK) {
            if (resp_max_len < 6U) {
                return 0U;
            }
            ctx->state = EPD_SCR_STATE_ERROR;
            ctx->last_err = err;
            ctx->err_offset = err_off;
            scr_disarm(ctx);
            resp[0] = EPD_SCR_RSP_VALIDATE;
            resp[1] = ctx->script_id;
            resp[2] = ctx->state;
            resp[3] = (uint8_t)(err_off & 0xFFU);
            resp[4] = (uint8_t)((err_off >> 8) & 0xFFU);
            resp[5] = err;
            return 6U;
        }
        if (resp_max_len < 7U) {
            return 0U;
        }
        ctx->state = EPD_SCR_STATE_VALIDATED;
        ctx->inst_total = inst_count;
        ctx->last_err = EPD_DIAG_OK;
        ctx->err_offset = 0U;
        resp[0] = EPD_SCR_RSP_VALIDATE;
        resp[1] = ctx->script_id;
        resp[2] = ctx->state;
        resp[3] = ctx->inst_total;
        resp[4] = (uint8_t)(ctx->expected_len & 0xFFU);
        resp[5] = (uint8_t)((ctx->expected_len >> 8) & 0xFFU);
        resp[6] = EPD_DIAG_OK;
        return 7U;
    }

    case EPD_SCR_CMD_RUN: {
        if (req_len != 3U) {
            return scr_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        uint8_t sid = req[1];
        uint8_t mode = req[2];
        if (sid != ctx->script_id || ctx->script_id == 0U) {
            return scr_error(resp, resp_max_len, EPD_SCR_ERR_BAD_ID);
        }
        if (mode != EPD_SCR_MODE_DRY_RUN &&
            mode != EPD_SCR_MODE_PHYSICAL &&
            mode != EPD_SCR_MODE_ARM_PHYSICAL) {
            return scr_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_PARAM);
        }
        if (scr_is_running(ctx)) {
            return scr_error(resp, resp_max_len, EPD_SCR_ERR_BUSY);
        }
        if (ctx->state != EPD_SCR_STATE_VALIDATED) {
            return scr_error(resp, resp_max_len, EPD_SCR_ERR_NOT_VALIDATED);
        }

        if (mode == EPD_SCR_MODE_ARM_PHYSICAL) {
            if (resp_max_len < 5U) {
                return 0U;
            }
            ctx->arm_active = 1U;
            ctx->arm_script_id = ctx->script_id;
            if (hal->get_tick != 0) {
                ctx->arm_start_tick = hal->get_tick();
            }
            resp[0] = EPD_SCR_RSP_RUN;
            resp[1] = ctx->script_id;
            resp[2] = ctx->state;
            resp[3] = mode;
            resp[4] = EPD_DIAG_OK;
            return 5U;
        }

        /* Reject if Phase 2 or Phase 3 currently owns the SPI/GPIO bus. */
        if (diag_ctx != 0 && epd_diag_ctx_blocks_gpio(diag_ctx)) {
            return scr_error(resp, resp_max_len, EPD_SCR_ERR_BUSY);
        }

        if (mode == EPD_SCR_MODE_PHYSICAL) {
            if (!scr_arm_is_valid(ctx, hal)) {
                return scr_error(resp, resp_max_len, EPD_SCR_ERR_NOT_ARMED);
            }
            /* Do not consume the arm token until all backend checks pass.
             * A rejected run must never configure GPIOs. */
            /* Legacy scripts remain compatible with HALs without PB5 support.
             * For PB5 scripts, reject missing callbacks before any GPIO activity. */
            uint16_t inspect_off = 0U;
            while (inspect_off < ctx->expected_len) {
                uint8_t sop = ctx->buf[inspect_off];
                uint8_t slen = ctx->buf[inspect_off + 1U];
                if (sop == EPD_SCR_OP_SET_SPI_BACKEND &&
                    ctx->buf[inspect_off + 2U] == EPD_SCR_SPI_HARDWARE &&
                    (hal->hw_spi_write == 0 || hal->hw_spi_read == 0 ||
                     diag_ctx == 0)) {
                    return scr_error(resp, resp_max_len, EPD_DIAG_ERR_FORBIDDEN);
                }
                /* SW-SPI reads need GPIO turnaround. HW reads use the
                 * independent peripheral callbacks. */
                if (sop == EPD_SCR_OP_SPI_READ &&
                    (diag_ctx == 0 || hal->set_mosi_input == 0 ||
                     hal->set_mosi_output == 0 || hal->read_mosi == 0) &&
                    hal->hw_spi_read == 0) {
                    return scr_error(resp, resp_max_len, EPD_DIAG_ERR_FORBIDDEN);
                }
                if (sop == EPD_SCR_OP_FACTORY_SPI_SETUP &&
                    (hal->factory_spi_init == 0 || hal->factory_spi_release == 0 ||
                     diag_ctx == 0)) {
                    return scr_error(resp, resp_max_len, EPD_DIAG_ERR_FORBIDDEN);
                }
                if (sop == EPD_SCR_OP_SAMPLE_IO &&
                    hal->read_panel_pin_mask == 0) {
                    return scr_error(resp, resp_max_len, EPD_DIAG_ERR_FORBIDDEN);
                }
                if (sop == EPD_SCR_OP_SAMPLE_GPIO_REGS &&
                    hal->read_panel_pin_regs == 0) {
                    return scr_error(resp, resp_max_len, EPD_DIAG_ERR_FORBIDDEN);
                }
                if (sop == EPD_SCR_OP_SET_PB5) {
                    if ((ctx->buf[inspect_off + 2U] == EPD_DIAG_PB5_OP_DRIVE_LOW &&
                         hal->set_pb5_output_low == 0) ||
                        (ctx->buf[inspect_off + 2U] == EPD_DIAG_PB5_OP_FLOAT &&
                         hal->set_pb5_floating == 0) || diag_ctx == 0) {
                        return scr_error(resp, resp_max_len, EPD_DIAG_ERR_FORBIDDEN);
                    }
                }
                inspect_off = (uint16_t)(inspect_off + 2U + slen);
            }
            scr_disarm(ctx);
            hal->acquire_pins_safe();
            if (diag_ctx != 0) {
                diag_ctx->state = EPD_DIAG_STATE_ACQUIRED;
                diag_ctx->pb5_state = EPD_DIAG_PB5_STATE_UNKNOWN;
            }
        } else {
            ctx->dry_cs = 1U;
            ctx->dry_dc = 0U;
            ctx->dry_clk = 0U;
            ctx->dry_mosi = 0U;
            ctx->dry_reset = 1U;
            ctx->dry_pb5 = EPD_DIAG_PB5_STATE_FLOATING;
            ctx->dry_cs_low_edges = 0U;
            ctx->dry_cs_high_edges = 0U;
            ctx->dry_dc_changes = 0U;
        }

        if (resp_max_len < 5U) {
            return 0U;
        }
        ctx->run_mode = mode;
        ctx->spi_backend = EPD_SCR_SPI_SOFTWARE;
        ctx->state = EPD_SCR_STATE_RUNNING;
        ctx->pc = 0U;
        ctx->err_offset = 0U;
        ctx->inst_done = 0U;
        ctx->spi_bytes_sent = 0U;
        ctx->read_valid = 0U;
        ctx->read_len = 0U;
        ctx->read_simulated = 0U;
        ctx->read_has_observation = 0U;
        ctx->read_framing = 0U;
        ctx->spi_offset = 0U;
        ctx->io_trace_count = 0U;
        ctx->io_trace_overflow = 0U;
        ctx->reg_trace_count = 0U;
        ctx->reg_trace_overflow = 0U;
        ctx->factory_spi_active = 0U;
        ctx->run_has_started = 1U;
        ctx->cs_low = 0U;
        ctx->implicit_cs = 0U;
        ctx->wait_kind = SCR_WAIT_NONE;
        ctx->busy_was_simulated = 0U;
        ctx->last_err = EPD_DIAG_OK;
        if (hal->get_tick != 0) {
            ctx->run_start_tick = hal->get_tick();
        }
        resp[0] = EPD_SCR_RSP_RUN;
        resp[1] = ctx->script_id;
        resp[2] = ctx->state;
        resp[3] = ctx->run_mode;
        resp[4] = EPD_DIAG_OK;
        return 5U;
    }

    case EPD_SCR_CMD_STATUS: {
        if (req_len != 1U) {
            return scr_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (resp_max_len < 11U) {
            return 0U;
        }
        uint8_t flags = 0U;
        if (ctx->busy_was_simulated) {
            flags |= EPD_SCR_FLAG_BUSY_SIMULATED;
        }
        if (scr_arm_is_valid(ctx, hal)) {
            flags |= EPD_SCR_FLAG_PHYS_ARMED;
        }
        if (ctx->cs_low) {
            flags |= EPD_SCR_FLAG_CS_LOW;
        }
        if (ctx->last_busy_level) {
            flags |= EPD_SCR_FLAG_LAST_BUSY_HIGH;
        }
        if (ctx->spi_backend == EPD_SCR_SPI_HARDWARE) {
            flags |= EPD_SCR_FLAG_HW_SPI_SELECTED;
        }
        uint16_t report_pc = (ctx->state == EPD_SCR_STATE_ERROR) ? ctx->err_offset : ctx->pc;
        resp[0] = EPD_SCR_RSP_STATUS;
        resp[1] = ctx->script_id;
        resp[2] = ctx->state;
        resp[3] = ctx->run_mode;
        resp[4] = (uint8_t)(report_pc & 0xFFU);
        resp[5] = (uint8_t)((report_pc >> 8) & 0xFFU);
        resp[6] = ctx->inst_done;
        resp[7] = (uint8_t)(ctx->spi_bytes_sent & 0xFFU);
        resp[8] = (uint8_t)((ctx->spi_bytes_sent >> 8) & 0xFFU);
        resp[9] = ctx->last_err;
        resp[10] = flags;
        return 11U;
    }

    case EPD_SCR_CMD_ABORT: {
        if (req_len != 1U && req_len != 2U) {
            return scr_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (req_len == 2U && req[1] != ctx->script_id) {
            return scr_error(resp, resp_max_len, EPD_SCR_ERR_BAD_ID);
        }
        /* ABORT only interrupts active execution. Never overwrite a terminal
         * result (especially COMPLETED) or a staged script's state. */
        if (!scr_is_running(ctx)) {
            return scr_error(resp, resp_max_len, EPD_DIAG_ERR_TX_BAD_STATE);
        }
        if (resp_max_len < 4U) {
            return 0U;
        }
        scr_abort_internal(ctx, diag_ctx, hal, EPD_SCR_STATE_ABORTED, EPD_SCR_ERR_ABORTED);
        resp[0] = EPD_SCR_RSP_ABORT;
        resp[1] = ctx->script_id;
        resp[2] = ctx->state;
        resp[3] = EPD_DIAG_OK;
        return 4U;
    }

    case EPD_SCR_CMD_READ_OBSERVE: {
        /* Read-only GPIO sample metadata:
         * C9 SID STATE MODE VALID FRAMING PRE POST ONES TRANSITIONS.
         * Values FF indicate unavailable measurements. */
        if (req_len != 2U) {
            return scr_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (ctx->script_id == 0U || req[1] != ctx->script_id) {
            return scr_error(resp, resp_max_len, EPD_SCR_ERR_BAD_ID);
        }
        if (scr_is_running(ctx)) {
            return scr_error(resp, resp_max_len, EPD_SCR_ERR_BUSY);
        }
        if (resp_max_len < 10U) {
            return 0U;
        }
        resp[0] = EPD_SCR_RSP_READ_OBSERVE;
        resp[1] = ctx->script_id;
        resp[2] = ctx->state;
        resp[3] = ctx->run_mode;
        resp[4] = ctx->read_has_observation;
        resp[5] = ctx->read_framing;
        resp[6] = ctx->read_has_observation ?
            ctx->read_observation.sda_before_clocks : 0xFFU;
        resp[7] = ctx->read_has_observation ?
            ctx->read_observation.sda_after_clocks : 0xFFU;
        resp[8] = ctx->read_has_observation ?
            ctx->read_observation.ones_count : 0U;
        resp[9] = ctx->read_has_observation ?
            ctx->read_observation.transitions : 0U;
        return 10U;
    }

    case EPD_SCR_CMD_READ_RESULT: {
        /* Stable result snapshot; never performs physical I/O. Response:
         * C8 SCRIPT_ID STATE MODE RX_LEN FLAGS RX[0..7].
         * FLAGS bit0: valid; bit1: simulated. */
        if (req_len != 2U) {
            return scr_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (ctx->script_id == 0U || req[1] != ctx->script_id) {
            return scr_error(resp, resp_max_len, EPD_SCR_ERR_BAD_ID);
        }
        if (scr_is_running(ctx)) {
            return scr_error(resp, resp_max_len, EPD_SCR_ERR_BUSY);
        }
        if (resp_max_len < (uint8_t)(6U + ctx->read_len)) {
            return 0U;
        }
        resp[0] = EPD_SCR_RSP_READ_RESULT;
        resp[1] = ctx->script_id;
        resp[2] = ctx->state;
        resp[3] = ctx->run_mode;
        resp[4] = ctx->read_valid ? ctx->read_len : 0U;
        resp[5] = (uint8_t)((ctx->read_valid ? 1U : 0U) |
                            (ctx->read_simulated ? 2U : 0U));
        uint8_t i;
        for (i = 0U; i < resp[4]; ++i) {
            resp[6U + i] = ctx->read_buf[i];
        }
        return (uint8_t)(6U + resp[4]);
    }

    case EPD_SCR_CMD_READ_IO_TRACE: {
        /* CA SID TOTAL START COUNT FLAGS (TAG ELAPSED_L ELAPSED_H PINS)* */
        uint8_t start, n, i;
        if (req_len != 3U) {
            return scr_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (ctx->script_id == 0U || req[1] != ctx->script_id) {
            return scr_error(resp, resp_max_len, EPD_SCR_ERR_BAD_ID);
        }
        start = req[2];
        if (start > ctx->io_trace_count) {
            return scr_error(resp, resp_max_len, EPD_SCR_ERR_BAD_OFFSET);
        }
        if (resp_max_len < 6U) return 0U;
        n = (uint8_t)(ctx->io_trace_count - start);
        if (n > 3U) n = 3U; /* 6 + 3 * 4 = 18 bytes <= default ATT MTU */
        resp[0] = EPD_SCR_RSP_READ_IO_TRACE;
        resp[1] = ctx->script_id;
        resp[2] = ctx->io_trace_count;
        resp[3] = start;
        resp[4] = n;
        resp[5] = ctx->io_trace_overflow;
        for (i = 0U; i < n; ++i) {
            const epd_scr_io_sample_t *e = &ctx->io_trace[start + i];
            resp[6U + 4U * i] = e->tag;
            resp[7U + 4U * i] = (uint8_t)e->elapsed_ms;
            resp[8U + 4U * i] = (uint8_t)(e->elapsed_ms >> 8);
            resp[9U + 4U * i] = e->levels;
        }
        return (uint8_t)(6U + 4U * n);
    }

    case EPD_SCR_CMD_READ_REG_TRACE: {
        /* 4D SID INDEX -> CD VER|FLAGS SID TOTAL INDEX [15B reg sample]
         * VER|FLAGS: bits0..3=version(1), bit6=has_entry, bit7=overflow.
         * Available during WAITING and after COMPLETED/ERROR/ABORTED. */
        uint8_t idx;
        uint8_t ver_flags;
        if (req_len != 3U) {
            return scr_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (ctx->script_id == 0U || req[1] != ctx->script_id) {
            return scr_error(resp, resp_max_len, EPD_SCR_ERR_BAD_ID);
        }
        idx = req[2];
        if (idx > ctx->reg_trace_count) {
            return scr_error(resp, resp_max_len, EPD_SCR_ERR_BAD_OFFSET);
        }
        ver_flags = (uint8_t)((EPD_SCR_REG_TRACE_VERSION & 0x0FU) |
                              (ctx->reg_trace_overflow ? 0x80U : 0U));
        if (idx == ctx->reg_trace_count) {
            if (resp_max_len < 5U) return 0U;
            resp[0] = EPD_SCR_RSP_READ_REG_TRACE;
            resp[1] = ver_flags;
            resp[2] = ctx->script_id;
            resp[3] = ctx->reg_trace_count;
            resp[4] = idx;
            return 5U;
        }
        if (resp_max_len < 20U) return 0U;
        {
            const epd_scr_reg_sample_t *e = &ctx->reg_trace[idx];
            resp[0] = EPD_SCR_RSP_READ_REG_TRACE;
            resp[1] = (uint8_t)(ver_flags | 0x40U);
            resp[2] = ctx->script_id;
            resp[3] = ctx->reg_trace_count;
            resp[4] = idx;
            resp[5] = e->tag;
            resp[6] = (uint8_t)(e->elapsed_ms & 0xFFU);
            resp[7] = (uint8_t)(e->elapsed_ms >> 8);
            resp[8] = e->reg.pin_mask;
            resp[9] = e->reg.in_mask;
            resp[10] = e->reg.out_mask;
            resp[11] = e->reg.oen_mask;
            resp[12] = e->reg.ie_mask;
            resp[13] = e->reg.func_mask;
            resp[14] = (uint8_t)(e->reg.mux_packed & 0xFFU);
            resp[15] = (uint8_t)(e->reg.mux_packed >> 8);
            resp[16] = (uint8_t)(e->reg.pull_packed & 0xFFU);
            resp[17] = (uint8_t)(e->reg.pull_packed >> 8);
            resp[18] = e->reg.spi_mux;
            resp[19] = e->reg.flags;
        }
        return 20U;
    }

    case EPD_SCR_CMD_CLOCK_STATUS: {
        /* CB SID STATE TICKS/MS(2) RAW_TICK(4) RUN_MS(2) WAIT_MS(2) */
        uint32_t now;
        uint16_t run_ms = 0U, wait_ms = 0U;
        if (req_len != 1U) {
            return scr_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (resp_max_len < 13U) return 0U;
        now = hal->get_tick != 0 ? hal->get_tick() : 0U;
        if (ctx->run_has_started && hal->ticks_per_ms != 0U) {
            uint32_t t = (uint32_t)(now - ctx->run_start_tick) / hal->ticks_per_ms;
            run_ms = t > 65535U ? 65535U : (uint16_t)t;
            if (ctx->state == EPD_SCR_STATE_WAITING) {
                t = (uint32_t)(now - ctx->wait_start_tick) / hal->ticks_per_ms;
                wait_ms = t > 65535U ? 65535U : (uint16_t)t;
            }
        }
        resp[0] = EPD_SCR_RSP_CLOCK_STATUS;
        resp[1] = ctx->script_id;
        resp[2] = ctx->state;
        resp[3] = (uint8_t)hal->ticks_per_ms;
        resp[4] = (uint8_t)(hal->ticks_per_ms >> 8);
        resp[5] = (uint8_t)now;
        resp[6] = (uint8_t)(now >> 8);
        resp[7] = (uint8_t)(now >> 16);
        resp[8] = (uint8_t)(now >> 24);
        resp[9] = (uint8_t)run_ms;
        resp[10] = (uint8_t)(run_ms >> 8);
        resp[11] = (uint8_t)wait_ms;
        resp[12] = (uint8_t)(wait_ms >> 8);
        return 13U;
    }

    case EPD_SCR_CMD_CLEAR: {
        if (req_len != 1U) {
            return scr_error(resp, resp_max_len, EPD_DIAG_ERR_INVALID_LEN);
        }
        if (scr_is_running(ctx)) {
            return scr_error(resp, resp_max_len, EPD_SCR_ERR_BUSY);
        }
        if (resp_max_len < 3U) {
            return 0U;
        }
        epd_script_ctx_init(ctx);
        resp[0] = EPD_SCR_RSP_CLEAR;
        resp[1] = ctx->state;
        resp[2] = EPD_DIAG_OK;
        return 3U;
    }

    default:
        return scr_error(resp, resp_max_len, EPD_DIAG_ERR_UNKNOWN_CMD);
    }
}

void epd_script_process_with_hal(
    epd_script_ctx_t *ctx,
    epd_diag_ctx_t *diag_ctx,
    const epd_diag_hal_t *hal)
{
    if (ctx == 0 || hal == 0 || !scr_is_running(ctx)) {
        return;
    }

    uint8_t is_dry = (ctx->run_mode == EPD_SCR_MODE_DRY_RUN) ? 1U : 0U;

    /* Global execution timeout */
    if (hal->get_tick != 0 && hal->ticks_per_ms != 0U) {
        uint32_t elapsed = (uint32_t)(hal->get_tick() - ctx->run_start_tick);
        uint32_t limit = (uint32_t)(EPD_SCR_GLOBAL_TIMEOUT_MS * hal->ticks_per_ms);
        if (elapsed >= limit) {
            scr_sample_io(ctx, hal, SCR_TAG_GLOBAL_TMO);
            scr_sample_regs(ctx, hal, SCR_TAG_GLOBAL_TMO, EPD_REG_PIN_MASK_ALL);
            scr_abort_internal(ctx, diag_ctx, hal, EPD_SCR_STATE_ERROR, EPD_SCR_ERR_GLOBAL_TIMEOUT);
            return;
        }
    }

    /* Handle active DELAY_MS or WAIT_BUSY yield */
    if (ctx->wait_kind == SCR_WAIT_DELAY) {
        if (hal->get_tick == 0 || hal->ticks_per_ms == 0U ||
            (uint32_t)(hal->get_tick() - ctx->wait_start_tick) >= ctx->wait_timeout_ticks) {
            uint8_t len = ctx->buf[ctx->pc + 1U];
            ctx->wait_kind = SCR_WAIT_NONE;
            ctx->state = EPD_SCR_STATE_RUNNING;
            ctx->inst_done++;
            ctx->pc = (uint16_t)(ctx->pc + 2U + len);
        } else {
            return;
        }
    } else if (ctx->wait_kind == SCR_WAIT_BUSY) {
        uint8_t lvl = is_dry ? (ctx->dry_busy_sim ? 1U : 0U) : (hal->read_busy() ? 1U : 0U);
        if (is_dry) {
            ctx->busy_was_simulated = 1U;
        }
        ctx->last_busy_level = lvl;
        if (lvl == ctx->wait_expected) {
            scr_sample_io(ctx, hal, SCR_TAG_BUSY_READY);
            scr_sample_regs(ctx, hal, SCR_TAG_BUSY_READY, EPD_REG_PIN_MASK_ALL);
            uint8_t len = ctx->buf[ctx->pc + 1U];
            ctx->wait_kind = SCR_WAIT_NONE;
            ctx->state = EPD_SCR_STATE_RUNNING;
            ctx->inst_done++;
            ctx->pc = (uint16_t)(ctx->pc + 2U + len);
        } else if (hal->get_tick != 0 && hal->ticks_per_ms != 0U &&
                   (uint32_t)(hal->get_tick() - ctx->wait_start_tick) >= ctx->wait_timeout_ticks) {
            scr_sample_io(ctx, hal, SCR_TAG_BUSY_TMO);
            scr_sample_regs(ctx, hal, SCR_TAG_BUSY_TMO, EPD_REG_PIN_MASK_ALL);
            scr_abort_internal(ctx, diag_ctx, hal, EPD_SCR_STATE_ERROR, EPD_SCR_ERR_BUSY_TIMEOUT);
            return;
        } else {
            return;
        }
    }

    /* Execute instructions up to SPI byte budget per main_loop() iteration. */
    uint8_t spi_budget = EPD_SCR_MAX_SPI_PER_TICK;
    while (spi_budget > 0U && ctx->pc < ctx->expected_len && ctx->state == EPD_SCR_STATE_RUNNING) {
        uint8_t op = ctx->buf[ctx->pc];
        uint8_t len = ctx->buf[ctx->pc + 1U];
        const uint8_t *payload = &ctx->buf[ctx->pc + 2U];

        switch (op) {
        case EPD_SCR_OP_CS_BEGIN:
            if (is_dry) {
                ctx->dry_clk = 0U;
                scr_dry_set_cs(ctx, 0U);
            } else {
                hal->set_clk(0U);
                hal->set_cs(0U);
            }
            ctx->cs_low = 1U;
            ctx->implicit_cs = 0U;
            ctx->inst_done++;
            ctx->pc = (uint16_t)(ctx->pc + 2U);
            break;

        case EPD_SCR_OP_CS_END:
            if (is_dry) {
                ctx->dry_clk = 0U;
                scr_dry_set_cs(ctx, 1U);
            } else {
                hal->set_clk(0U);
                hal->set_cs(1U);
            }
            ctx->cs_low = 0U;
            ctx->implicit_cs = 0U;
            ctx->inst_done++;
            ctx->pc = (uint16_t)(ctx->pc + 2U);
            break;

        case EPD_SCR_OP_FACTORY_SPI_SETUP:
            if (payload[0]) {
                if (!ctx->factory_spi_active) {
                    if (!is_dry) {
                        hal->factory_spi_init();
                    }
                    ctx->factory_spi_active = 1U;
                }
            } else {
                if (ctx->factory_spi_active) {
                    if (!is_dry) {
                        hal->factory_spi_release();
                    }
                    ctx->factory_spi_active = 0U;
                }
            }
            ctx->inst_done++;
            ctx->pc = (uint16_t)(ctx->pc + 2U + len);
            break;

        case EPD_SCR_OP_SET_SPI_BACKEND:
            /* Validation guarantees backend switches only with CS HIGH. */
            ctx->spi_backend = payload[0];
            ctx->inst_done++;
            ctx->pc = (uint16_t)(ctx->pc + 2U + len);
            break;

        case EPD_SCR_OP_SPI_CMD:
        case EPD_SCR_OP_SPI_DATA: {
            uint8_t dc = (op == EPD_SCR_OP_SPI_DATA) ? 1U : 0U;
            if (ctx->spi_backend == EPD_SCR_SPI_HARDWARE) {
                /* A complete frame per instruction; HW HAL owns CS.
                 * Do not bitbang CLK, and never toggle CS separately. */
                if (!is_dry) {
                    uint8_t err = hal->hw_spi_write(dc, payload, len);
                    if (err != EPD_DIAG_OK) {
                        scr_abort_internal(ctx, diag_ctx, hal, EPD_SCR_STATE_ERROR, err);
                        return;
                    }
                }
                ctx->spi_bytes_sent = (uint16_t)(ctx->spi_bytes_sent + len);
                ctx->inst_done++;
                ctx->pc = (uint16_t)(ctx->pc + 2U + len);
                /* A single bounded peripheral operation per scheduler turn. */
                return;
            }
            if (ctx->spi_offset == 0U) {
                if (is_dry) {
                    ctx->dry_clk = 0U;
                    scr_dry_set_dc(ctx, dc);
                    if (!ctx->cs_low) {
                        scr_dry_set_cs(ctx, 0U);
                        ctx->cs_low = 1U;
                        ctx->implicit_cs = 1U;
                    }
                } else {
                    hal->set_clk(0U);
                    hal->set_dc(dc);
                    if (!ctx->cs_low) {
                        hal->set_cs(0U);
                        ctx->cs_low = 1U;
                        ctx->implicit_cs = 1U;
                    }
                }
            }
            while (spi_budget > 0U && ctx->spi_offset < len) {
                uint8_t b = payload[ctx->spi_offset];
                if (is_dry) {
                    scr_dry_write_byte(ctx, b);
                } else {
                    epd_diag_spi_write_byte_phys(b, diag_ctx, hal);
                }
                ctx->spi_offset++;
                ctx->spi_bytes_sent++;
                spi_budget--;
            }
            if (ctx->spi_offset >= len) {
                if (ctx->implicit_cs) {
                    if (is_dry) {
                        ctx->dry_clk = 0U;
                        scr_dry_set_cs(ctx, 1U);
                    } else {
                        hal->set_clk(0U);
                        hal->set_cs(1U);
                    }
                    ctx->cs_low = 0U;
                    ctx->implicit_cs = 0U;
                }
                ctx->spi_offset = 0U;
                ctx->inst_done++;
                ctx->pc = (uint16_t)(ctx->pc + 2U + len);
            }
            break;
        }

        case EPD_SCR_OP_SPI_READ: {
            /* Bounded, synchronous read (<9 bytes). Called from the main
             * processing loop, not from BLE ATT callback. The read helper
             * manages SDA turnaround and CS, then restores MOSI output. */
            uint8_t rx_len = payload[0];
            if (is_dry) {
                uint8_t i;
                for (i = 0U; i < rx_len; ++i) {
                    ctx->read_buf[i] = 0U; /* placeholder, never actual data */
                }
                ctx->read_simulated = 1U;
            } else {
                uint8_t err;
                if (ctx->spi_backend == EPD_SCR_SPI_HARDWARE) {
                    err = hal->hw_spi_read(payload[3], rx_len, payload[4], ctx->read_buf);
                } else {
                    err = epd_diag_spi_read_frame_phys_observed(
                        payload[2], payload[3], payload[1], rx_len,
                        payload[4], ctx->read_buf, diag_ctx, hal,
                        &ctx->read_observation);
                }
                if (err != EPD_DIAG_OK) {
                    ctx->read_valid = 0U;
                    ctx->read_len = 0U;
                    scr_abort_internal(ctx, diag_ctx, hal,
                                       EPD_SCR_STATE_ERROR, err);
                    return;
                }
                ctx->read_simulated = 0U;
            }
            ctx->read_has_observation = (is_dry || ctx->spi_backend == EPD_SCR_SPI_HARDWARE) ? 0U : 1U;
            ctx->read_framing = payload[4];
            ctx->read_len = rx_len;
            ctx->read_valid = 1U;
            ctx->spi_bytes_sent = (uint16_t)(ctx->spi_bytes_sent + payload[2] + rx_len);
            ctx->inst_done++;
            ctx->pc = (uint16_t)(ctx->pc + 2U + len);
            /* Consume the remaining per-loop budget after the synchronous
             * transaction so it cannot be followed by extra SPI this tick. */
            return;
        }

        case EPD_SCR_OP_SAMPLE_IO:
            scr_sample_io(ctx, hal, payload[0]);
            ctx->inst_done++;
            ctx->pc = (uint16_t)(ctx->pc + 2U + len);
            break;

        case EPD_SCR_OP_SAMPLE_GPIO_REGS:
            scr_sample_regs(ctx, hal, payload[0], payload[1]);
            ctx->inst_done++;
            ctx->pc = (uint16_t)(ctx->pc + 2U + len);
            break;

        case EPD_SCR_OP_SET_PB5:
            if (is_dry) {
                ctx->dry_pb5 = payload[0] == EPD_DIAG_PB5_OP_DRIVE_LOW
                    ? EPD_DIAG_PB5_STATE_DRIVEN_LOW
                    : EPD_DIAG_PB5_STATE_FLOATING;
            } else if (diag_ctx != 0) {
                if (payload[0] == EPD_DIAG_PB5_OP_DRIVE_LOW) {
                    hal->set_pb5_output_low();
                    diag_ctx->pb5_state = EPD_DIAG_PB5_STATE_DRIVEN_LOW;
                } else {
                    hal->set_pb5_floating();
                    diag_ctx->pb5_state = EPD_DIAG_PB5_STATE_FLOATING;
                }
            } else {
                scr_abort_internal(ctx, diag_ctx, hal, EPD_SCR_STATE_ERROR,
                                   EPD_DIAG_ERR_FORBIDDEN);
                return;
            }
            ctx->inst_done++;
            ctx->pc = (uint16_t)(ctx->pc + 2U + len);
            break;

        case EPD_SCR_OP_SET_RESET:
            if (is_dry) {
                ctx->dry_reset = payload[0] ? 1U : 0U;
            } else {
                hal->set_reset(payload[0] ? 1U : 0U);
            }
            ctx->inst_done++;
            ctx->pc = (uint16_t)(ctx->pc + 2U + len);
            break;

        case EPD_SCR_OP_DELAY_MS: {
            uint16_t ms = scr_read_u16_le(payload);
            if (ms == 0U || hal->get_tick == 0 || hal->ticks_per_ms == 0U) {
                ctx->inst_done++;
                ctx->pc = (uint16_t)(ctx->pc + 2U + len);
            } else {
                ctx->wait_kind = SCR_WAIT_DELAY;
                ctx->wait_start_tick = hal->get_tick();
                ctx->wait_timeout_ticks = (uint32_t)ms * hal->ticks_per_ms;
                ctx->state = EPD_SCR_STATE_WAITING;
                return;
            }
            break;
        }

        case EPD_SCR_OP_WAIT_BUSY: {
            uint8_t exp = payload[0];
            uint16_t tmo_ms = scr_read_u16_le(&payload[1]);
            uint8_t lvl = is_dry ? (ctx->dry_busy_sim ? 1U : 0U) : (hal->read_busy() ? 1U : 0U);
            if (is_dry) {
                ctx->busy_was_simulated = 1U;
            }
            ctx->last_busy_level = lvl;
            if (lvl == exp) {
                scr_sample_io(ctx, hal, SCR_TAG_BUSY_READY);
                scr_sample_regs(ctx, hal, SCR_TAG_BUSY_READY, EPD_REG_PIN_MASK_ALL);
                ctx->inst_done++;
                ctx->pc = (uint16_t)(ctx->pc + 2U + len);
            } else {
                scr_sample_io(ctx, hal, SCR_TAG_BUSY_ENTER);
                scr_sample_regs(ctx, hal, SCR_TAG_BUSY_ENTER, EPD_REG_PIN_MASK_ALL);
                ctx->wait_kind = SCR_WAIT_BUSY;
                ctx->wait_expected = exp;
                ctx->wait_start_tick = (hal->get_tick != 0) ? hal->get_tick() : 0U;
                ctx->wait_timeout_ticks = (uint32_t)tmo_ms * hal->ticks_per_ms;
                ctx->state = EPD_SCR_STATE_WAITING;
                return;
            }
            break;
        }

        case EPD_SCR_OP_END:
            if (!is_dry) {
                /* Disable persistent HW SPI before restoring/floating GPIO ownership. */
                if (ctx->factory_spi_active && hal->factory_spi_release != 0) {
                    hal->factory_spi_release();
                }
                /* Completion must also float PB5 when the script powered the EPD. */
                if (diag_ctx != 0) {
                    epd_diag_force_release_with_hal(diag_ctx, hal);
                } else {
                    hal->set_cs(1U);
                    hal->set_clk(0U);
                    hal->release_pins_safe();
                }
            } else {
                scr_dry_set_cs(ctx, 1U);
                ctx->dry_clk = 0U;
            }
            ctx->factory_spi_active = 0U;
            ctx->cs_low = 0U;
            ctx->implicit_cs = 0U;
            ctx->inst_done++;
            ctx->pc = (uint16_t)(ctx->pc + 2U);
            ctx->state = EPD_SCR_STATE_COMPLETED;
            ctx->last_err = EPD_DIAG_OK;
            scr_set_led_event(ctx,
                (!is_dry && ctx->read_valid)
                    ? EPD_LED_ACTIVITY_DONE_SCR_READ
                    : EPD_LED_ACTIVITY_DONE_SCR);
            return;

        default:
            scr_abort_internal(ctx, diag_ctx, hal, EPD_SCR_STATE_ERROR, EPD_SCR_ERR_UNKNOWN_OP);
            return;
        }
    }
}

void epd_script_on_disconnect_with_hal(
    epd_script_ctx_t *ctx,
    epd_diag_ctx_t *diag_ctx,
    const epd_diag_hal_t *hal)
{
    if (ctx == 0 || hal == 0) {
        return;
    }
    scr_disarm(ctx);
    if (scr_is_running(ctx)) {
        scr_abort_internal(ctx, diag_ctx, hal, EPD_SCR_STATE_ABORTED, EPD_SCR_ERR_ABORTED);
    }
}

#ifndef EPD_SCRIPT_HOST_TEST

RAM static epd_script_ctx_t epd_script_ctx;

void epd_script_init(void)
{
    epd_script_ctx_init(&epd_script_ctx);
}

uint8_t epd_script_blocks_resources(void)
{
    return epd_script_ctx_blocks_resources(&epd_script_ctx);
}

uint8_t epd_script_get_led_activity(uint8_t *event_seq)
{
    return epd_script_ctx_get_led_activity(&epd_script_ctx, event_seq);
}

_attribute_ram_code_ uint8_t epd_script_handle_command(
    const uint8_t *req,
    uint16_t req_len,
    uint8_t *resp,
    uint8_t resp_max_len)
{
    return epd_script_handle_command_with_hal(
        req, req_len, resp, resp_max_len,
        &epd_script_ctx, epd_diag_get_ctx(), epd_diag_get_hal());
}

_attribute_ram_code_ void epd_script_process(void)
{
    epd_script_process_with_hal(
        &epd_script_ctx, epd_diag_get_ctx(), epd_diag_get_hal());
}

_attribute_ram_code_ void epd_script_on_disconnect(void)
{
    epd_script_on_disconnect_with_hal(
        &epd_script_ctx, epd_diag_get_ctx(), epd_diag_get_hal());
}

#endif /* EPD_SCRIPT_HOST_TEST */
