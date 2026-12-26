# Phase 6: Extended GPIO Register Telemetry & Factory Power-On Investigation

> **Important disclaimer:** Every value returned by `0x0D` / `0x4D` / `0xCD` is an **MCU register observation** (digital/analog register state inside the TLSR8258), **not** a physical PCB voltage measurement. Always verify actual rail and pad voltages (`VDD_EPD`, `PB5`, `PD4`, `PA1`) with a multimeter.

---

## 1. Root Cause of the Original `PD2` (`CS`) Snapshot Mystery

During the previous factory-style hardware-SPI test (`0x0C 01 01`), the legacy `0x4A` digital input snapshot changed from `0x0A` (`RESET=1, CS=1`) to `0x02` (`RESET=1, CS=0`) immediately after `FACTORY_SPI_SETUP`.

Inspection of the bundled Telink SDK (`Firmware/components/drivers/8258/spi.c`) explains this completely:
```c
void spi_masterCSpin_select(GPIO_PinTypeDef CSPin)
{
    gpio_set_func(CSPin, AS_GPIO);   // enable GPIO function
    gpio_set_input_en(CSPin, 0);     // DISABLE input buffer (reg_gpio_pd_ie[2] = 0)!
    gpio_set_output_en(CSPin, 1);    // enable output driver (reg_gpio_pd_oen[2] = 0)
    gpio_write(CSPin, 1);            // drive output latch HIGH (reg_gpio_pd_out[2] = 1)
}
```
Because `spi_masterCSpin_select(GPIO_PD2)` clears `PD2`'s input-enable bit (`IE = 0`), `gpio_read(GPIO_PD2)` reads `0` even while `PD2` is configured as an output driven HIGH (`OUT = 1`, `OEN = 0`, `AS_GPIO = 1`). This was a **measurement artifact of `IE = 0`**, not `CS` being pulled LOW.

---

## 2. Verified TLSR8258 SDK Register Semantics

Verified directly against `Firmware/components/drivers/8258/{gpio_8258.h,gpio_8258.c,register_8258.h,spi.c}`:

| Index | Bit | Pin | Signal | `IN` | `OUT` | `OEN` (0=EN, 1=DIS) | `IE` (1=EN, 0=DIS) | `FUNC` (1=GPIO) | `MUX` (2-bit) | `PULL` (analog 2-bit) |
|---:|---:|---|---|---|---|---|---|---|---|---|
| 0 | `0x01` | `PA1` | BUSY | `0x580[1]` | `0x583[1]` | `0x582[1]` | `0x581[1]` | `0x586[1]` | `0x5A8[3:2]` | `analog 0x0E[3:2]` |
| 1 | `0x02` | `PD4` | RESET | `0x598[4]` | `0x59B[4]` | `0x59A[4]` | `0x599[4]` | `0x59E[4]` | `0x5AF[1:0]` | `analog 0x15[1:0]` |
| 2 | `0x04` | `PB5` | POWER | `0x588[5]` | `0x58B[5]` | `0x58A[5]` | **`analog 0xBD[5]`** | `0x58E[5]` | `0x5AB[3:2]` | `analog 0x11[3:2]` |
| 3 | `0x08` | `PD2` | CS | `0x598[2]` | `0x59B[2]` | `0x59A[2]` | `0x599[2]` | `0x59E[2]` | `0x5AE[5:4]` | `analog 0x14[5:4]` |
| 4 | `0x10` | `PB7` | D/C | `0x588[7]` | `0x58B[7]` | `0x58A[7]` | **`analog 0xBD[7]`** | `0x58E[7]` | `0x5AB[7:6]` | `analog 0x11[7:6]` |
| 5 | `0x20` | `PB6` | SDA | `0x588[6]` | `0x58B[6]` | `0x58A[6]` | **`analog 0xBD[6]`** | `0x58E[6]` | `0x5AB[5:4]` | `analog 0x11[5:4]` |
| 6 | `0x40` | `PD7` | SCK | `0x598[7]` | `0x59B[7]` | `0x59A[7]` | `0x599[7]` | `0x59E[7]` | `0x5AF[7:6]` | `analog 0x15[7:6]` |

Key SDK nuances handled by `telink_epd_read_panel_pin_regs()`:
- **`OEN` polarity:** Raw Telink `reg_gpio_oen` uses `0` = output enabled, `1` = output disabled. Reported verbatim without inversion.
- **Port B `IE`:** On TLSR8258, Port B input-enable lives in **analog register `0xBD`** (`areg_gpio_pb_ie`), not digital `0x589`. (The SDK's inline `gpio_is_input_en()` only reads `reg_gpio_ie()`, so we read `analog_read(areg_gpio_pb_ie)` directly for `PB5`/`PB6`/`PB7`.)
- **Pull resistors:** 2-bit fields in analog registers `0x0E..0x15`: `0=FLOAT`, `1=PU_1M`, `2=PD_100K`, `3=PU_10K`. Read-only via `analog_read()`.
- **SPI peripheral routing (`spi_mux` byte):** Captures `0x0A[7]` (`FLD_SPI_ENABLE`), `0x09[5]` (`FLD_SPI_SHARE_MODE`), `0x5B6[6]` (`PB` SPI out), `0x5B6[7]` (`PD` SPI out), `0x5B7[2]` (`PB6` SPI in), `0x5B7[3]` (`PD7` SPI in), `0x5B7[6]` (`PB6` I2C in), and `0x5B7[7]` (`PD7` I2C in).
- **Safety:** `PA7` (SWire) is never read or written. No register writes occur during sampling.

---

## 3. Protocol Extension (`0x0D`, `0x4C`, `0x4D` / `0xCD`)

All legacy commands (`0x40` CAPS, `0x0B` `SAMPLE_IO`, `0x4A` `READ_IO_TRACE`) remain unchanged and backward compatible.

### Capability Discovery (`0x4C` -> `0xCC`)
- `4C` returns `CC 01 03`:
  - Bit 0 (`0x01`): `EPD_SCR_EXT_CAP_FACTORY_SPI` (opcode `0x0C`)
  - Bit 1 (`0x02`): `EPD_SCR_EXT_CAP_REG_TRACE` (opcode `0x0D` + BLE query `0x4D`/`0xCD`)

### Script Opcode `EPD_SCR_OP_SAMPLE_GPIO_REGS = 0x0D`
- Format: `0D 02 TAG PIN_MASK` (length `= 2`)
  - `TAG`: `0x00..0xFB` (`0xFC..0xFF` reserved for automatic BUSY/timeout snapshots)
  - `PIN_MASK`: `0x01..0x7F` (subset of the 7 approved EPD pins; `0x00` or bit 7 rejected with `0x04` `INVALID_PARAM`)
- Forbidden while explicit `CS_BEGIN` is active (`0x19`/`0x1A` `CS_FORBIDDEN`).
- Permitted during persistent factory HW-SPI sessions (`0x0C 01 01`).
- Physical execution pre-flight rejects if `hal->read_panel_pin_regs == 0` before touching GPIOs.
- Dry-run never invokes physical register callbacks and sets `EPD_REG_VALID_SIMULATED` (`0x80`).
- Automatic snapshots (`PIN_MASK = 0x7F`) are also captured at `0xFE` (BUSY-wait entry), `0xFC` (BUSY satisfied), `0xFF` (BUSY timeout), and `0xFD` (global timeout).
- Buffer capacity: 16 entries (`EPD_SCR_REG_TRACE_CAP = 16`); overflow sets the overflow flag rather than silently overwriting earlier entries. Snapshots survive completion, BUSY timeout, abort, and disconnect until the next `BEGIN`, `RUN`, or `CLEAR`.

### BLE Retrieval Command `EPD_SCR_CMD_READ_REG_TRACE = 0x4D`
- Request: `4D SID INDEX` (3 bytes). Read-only; allowed during `WAITING` and after terminal states.
- Response `0xCD`:
  - If `INDEX == TOTAL`: 5 bytes (`CD VER_FLAGS SID TOTAL INDEX`, with `has_entry = 0`).
  - If `INDEX < TOTAL`: **20 bytes** (fits default ATT MTU with zero truncation):

| Byte(s) | Field | Description |
|---:|---|---|
| `0` | `0xCD` | Response opcode |
| `1` | `VER_FLAGS` | Bits `0..3`: version (`1`); bit `6` (`0x40`): `has_entry`; bit `7` (`0x80`): `overflow` |
| `2` | `SID` | Script ID |
| `3` | `TOTAL` | Total captured snapshots (`0..16`) |
| `4` | `INDEX` | Returned snapshot index (`0..15`) |
| `5` | `TAG` | Script tag (`0x00..0xFB`) or auto tag (`0xFC..0xFF`) |
| `6..7` | `ELAPSED_MS` | Little-endian ms since script start (fixed 16 MHz timer, 32-bit wraparound safe) |
| `8` | `PIN_MASK` | Selected pins (`0x01..0x7F`) |
| `9` | `IN_MASK` | Raw `reg_gpio_in` bit per pin |
| `10` | `OUT_MASK` | Raw `reg_gpio_out` latch bit per pin |
| `11` | `OEN_MASK` | Raw `reg_gpio_oen` bit per pin (`0`=output enabled, `1`=output disabled) |
| `12` | `IE_MASK` | Raw IE bit per pin (`1`=input enabled; analog `0xBD` for PB5/PB6/PB7) |
| `13` | `FUNC_MASK` | Raw `reg_gpio_func` bit per pin (`1`=`AS_GPIO`, `0`=alt function) |
| `14..15` | `MUX_PACKED` | u16 LE, 2 bits/pin (`2*i+1:2*i`) from `0x5A8..0x5AF` |
| `16..17` | `PULL_PACKED` | u16 LE, 2 bits/pin (`2*i+1:2*i`) from analog `0x0E..0x15` |
| `18` | `SPI_MUX` | `0x0A[7]`, `0x09[5]`, `0x5B6[7:6]`, `0x5B7[7:6,3:2]` |
| `19` | `VALIDITY` | Bits `0..6`: field validity (`IN..SPI_MUX`); bit `7` (`0x80`): `SIMULATED` (dry-run) |

Decode responses using:
```bash
python tools/decode_gpio_reg_trace.py <log_file>
```

---

## 4. Persistent HW-SPI (`0x0C`) Lifecycle Audit & Fixes

Review of `Firmware/src/epd_panel_io.c` and `Firmware/src/epd_script.c` uncovered three cleanup/state gaps, all fixed with regression tests:

1. **CS left asserted in persistent session:** `epd_panel_hwspi_write_frame()` and `epd_panel_hwspi_read_frame()` only deasserted `HW_CS` inside `hw_end()`, which was skipped when `hw_session_active == 1`. Both now unconditionally drive `HW_CS = 1` on exit, and `epd_panel_hwspi_read_frame()` clears `FLD_SPI_DATA_OUT_DIS | FLD_SPI_RD` before returning.
2. **`PD2` (`CS`) `IE` not restored on `hw_end()`:** `spi_masterCSpin_select(PD2)` disabled `PD2` `IE=0`, and `hw_end()` did not re-enable `PD2` `IE=1`. `hw_end()` now restores `PD2` to `AS_GPIO`, `IE=1`, `OEN=0`, `OUT=1`.
3. **Teardown order & repeated `0x0C` idempotency:** `epd_script_ctx_t` now tracks `factory_spi_active`. Repeated `0x0C 01 01` is a deterministic no-op; on script completion, BUSY timeout, abort (`0x46`), or BLE disconnect, `factory_spi_release()` is called **before** `epd_diag_force_release_with_hal()` so the SPI peripheral is disabled before `set_clk(0)` and GPIO release/PB5 float.

---

## 5. Factory-vs-Custom Stage-by-Stage Register Comparison

Reference factory image: `hanshow_factory_complete_1MiB.bin` (SHA-256 `efbd929b75567db554bf68905b21605254e42fcdbfea9b03e2c9a6e5170906b2`, Mode 1, table `0x39A04`).

| Stage | Tag | Expected Factory Mode-1 Config | Custom Firmware Config (`Hanshow420Q_Factory_Mode1_RegTelemetry.xml`) | Exact Register Mismatch | Plausible Impact on Power/RESET/BUSY/SPI? | Status |
|---|---|---|---|---|---|---|
| Before PB5 | `00` | All EPD pins floating inputs from `gpio_init(1)` (`OEN=1`, `IE=0`, `AS_GPIO`). | `acquire_pins_safe()` preloads `CS=1`, `RESET=1`, `CLK/SDA/DC=0` (`OEN=0`, `IE=1`, `AS_GPIO`); `PB5` floating (`OEN=1`); `PA1` input (`OEN=1, IE=1, FLOAT`). | `CS/RESET/CLK/SDA/DC` already outputs before `PB5` LOW; `IE=1` on outputs. | **Low / unlikely** (`CS=1` & `RESET=1` are idle states; `PB5` is still off). | **CONFIRMED** (static) |
| After PB5 LOW | `01` | `PB5`: `AS_GPIO`, `OEN=0`, `OUT=0`, `FLOAT` (`0x3A232` + `0x3A2E4`), ~10 ms delay. | `PB5`: `AS_GPIO`, `OEN=0`, `OUT=0`, `IE=1`, `FLOAT`, 10 ms delay. | `PB5 IE=1` (custom) vs `IE=0` (factory). | **None** (`IE` does not affect output drive). | **CONFIRMED** (static) |
| After HW-SPI init | `02` | `0x3A360`: `SPI_EN=1`, `SHARE=1`, `div=2`, `MODE0`; `PB6`/`PD7`=`AS_SPI`, `PB6 IE=1`; `PD2`=`AS_GPIO, OEN=0, OUT=1, IE=0`; `PB7`=`AS_GPIO, OEN=0, FLOAT`; `PD4`=`AS_GPIO, OEN=0, OUT=1, PU_10K`; `PA1`=`AS_GPIO, OEN=1, IE=1, FLOAT`. | `0x0C 01 01` (`telink_epd_factory_spi_init`): identical SPI regs, `PB6`/`PD7`=`AS_SPI`, `PD2`=`AS_GPIO, OEN=0, OUT=1, IE=0`, `PB7`=`AS_GPIO, OEN=0, OUT=0, IE=1`, `PD4`=`AS_GPIO, OEN=0, OUT=1, IE=1, PU_10K`, `PA1`=`AS_GPIO, OEN=1, IE=1, FLOAT`. | Only `IE=1` on `PD4`/`PB7`/`PB5` (readback visibility) and `PB7` explicitly preloaded `OUT=0`. | **None** (identical pad drive, mux, pull, and SPI config). | **CONFIRMED** (static; pending hardware capture via `0x4D`) |
| RESET pulses | `03`–`06` | `0x3A310`: `PD4` HIGH 20 ms → LOW 200 ms → HIGH 20 ms → LOW 200 ms → HIGH 20 ms. | Identical timing using corrected 16 MHz timer (`16000` ticks/ms). | None (loop scheduler jitter <1 ms vs busy-wait). | **None**. | **CONFIRMED** (static; timing previously verified) |
| Before/during BUSY | `07`, `FE`, `FF` | `0x3B2B4`: polls `PA1 == 1` (HIGH=READY) for ~20 s before any SPI byte. | `WAIT_BUSY 01 20000`: polls `PA1 == 1` for 20 s before any SPI byte. | Factory returns silently on timeout; custom safely aborts with `0x1C` and releases hardware. | **None** on `PA1` assertion. | **CONFIRMED** |

---

## 6. Conclusion & Next Required Step

1. **Firmware configuration mismatch is unlikely to explain `PA1` staying LOW:** After correcting the 16 MHz timer, adding pre-RESET factory HW-SPI setup (`0x0C`), fixing persistent HW-SPI teardown, and verifying that `PD2` (`CS`) reading `0` in `0x4A` was simply `IE = 0` while `OUT = 1`, the remaining register differences between factory Mode 1 and custom firmware at `0x3B2B4` entry are limited to `IE = 1` on output pins.
2. **Next required step:**
   - Flash the updated firmware and run [Hanshow420Q_Factory_Mode1_RegTelemetry.xml](Hanshow420Q_Factory_Mode1_RegTelemetry.xml), then decode all `0xCD` responses with `python tools/decode_gpio_reg_trace.py` to confirm `PD2 OUT=1 / OEN=0 / IE=0`, `PB5 OUT=0 / OEN=0`, `PD4` toggling with `PU_10K`, and `PA1 IN=0 / OEN=1 / IE=1` on the physical MCU.
   - Simultaneously perform a **physical multimeter measurement** of **`VDD_EPD`**, **`PB5`**, **`PD4`**, and **`PA1`** relative to GND while the script is in `WAIT_BUSY` (not after cleanup). If `PB5` is ~0 V at the MCU pad yet `VDD_EPD` is 0 V on the panel FPC, the root cause is in the PCB power-switch path or board revision rather than MCU firmware.
