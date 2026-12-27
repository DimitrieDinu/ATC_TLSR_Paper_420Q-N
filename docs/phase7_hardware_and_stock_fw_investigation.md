# Phase 7: Hardware Bring-Up, Live Register Telemetry, and Stock-Firmware Investigation

**Date:** 2026-12-27  
**Branch:** `feature/420q-hwspi-panel-io`  
**Target hardware:** Hanshow Nebular Pro 420Q-N (2 PCBs × 2 panels tested)  
**Factory ground truth:** `hanshow_factory_complete_1MiB.bin` (SHA-256 `efbd929b75567db554bf68905b21605254e42fcdbfea9b03e2c9a6e5170906b2`)

---

## 1. Executive Summary

Live BLE register telemetry (`0x0D` / `0x4D`), physical multimeter measurements on the PCB pads and FPC gold fingers, untouched and patched stock-firmware testing across two PCBs and two panels, and a cross-binary MMIO audit (`420Q` factory, `437Q` factory, and `ATC_BLE_OEPL`) all converge on the same conclusion:

- **The custom BLE diagnostic firmware matches the factory Mode-1 initialization register-for-register.** The earlier `PD2` CS readback discrepancy was confirmed to be an `IE = 0` input-buffer artifact from Telink SDK `spi_masterCSpin_select()`.
- **The EPD controller (`JD79668`) digital core is not powering up on either panel.** Pin 18 (`VDD` / `VDD_15V`, the internal 1.5 V core LDO output) never regulates to 1.5 V; instead it tracks `VBAT` with a fixed ~2.6 V offset (`0.7 V` at `3.34 V` `VBAT`, dropping to `0.3 V` at `2.9 V` `VBAT`).
- **`BUSY` remains floating (`1.0–1.38 V`), `GDR` remains `0 V` (boost never switches), and blind SPI readback returns only `0x00` / `0xFF`.**
- **No undocumented `HS9118` SiP registers exist in firmware.** Both `420Q-N` and `437Q-N` factory images use only standard Telink TLSR8258 MMIO and analog registers.

All firmware, SPI-mode, and power-supply hypotheses have been exhausted. Isolating a dead `25 05 05` panel batch from an `HS9118` SiP hardware fault now requires testing one panel off-board on a standard 24-pin EPD breakout (e.g., DESPI-C02).

---

## 2. Hardware Identification

### 2.1 PCB & MCU/SiP
- **SoC / SiP:** Custom Hanshow **`HS9118`** SiP (TLSR8258-compatible core). Most EPD decoupling and boost components appear integrated inside the SiP package; external components near the EPD circuit are limited to one `2R2` resistor (`RESE`), one flat inductor, one ceramic capacitor, and one two-terminal diode/cap (plus RF antenna matching).
- **Exposed PCB test pads next to 24-pin ZIF connector:** `GDR`, `RESE`, `VSH2`, `GND`, `DC`, `VBAT`, `SDA`, `VDD`, `VSH1`, `VGH`, `VSL`, `VGL`, `VCOM`, `CK`, `RST`, `BUSY`, `CS`.
- **No exposed test pad** was found for `PB5`.

### 2.2 Panels (2 Units Tested)
Both panels arrived displaying static retail images and have never been observed refreshing:

| Attribute | Panel #1 | Panel #2 |
|---|---|---|
| Back marking | `AN0420A300-400BJ668-L04` / `HS19-005327-L2` / `SPQ15S-V01 018526` | `AN0420A300-400BJ668-L04` / `HS19-005327-L2` / `SPQ15S-V01 021138` |
| Production timestamp | `25 05 05 16:04` | `25 05 05 20:35` |
| FPC marking | `AYD-2510` / `HS-E4.2LE-V4.0-C` | `AYD-2510` / `HS-E4.2LE-V4.0-C` |
| Controller IC | **Jadard JD79668** (4.2" 400×300 BWRY; factory profile 11 at `0x3D284`) | Same |

### 2.3 SPI Bus Mode Confirmation
- FPC pin 8 (`BS1`) is tied to **`GND` (`0 V`)**, selecting **4-wire 8-bit SPI** with a separate `D/C#` line.
- Firmware uses **SPI Mode 0** (`CPOL = 0`, `CPHA = 0`, MSB-first), hardware SPI divider `2`, half-duplex shared data (`spi_set_share_mode_en()`) on `PB6` (`SDA`), clock on `PD7` (`SCK`), GPIO `PD2` (`CS#`), and GPIO `PB7` (`D/C#`).
- Continuity was verified from all SPI pads (`CS`, `DC`, `CK`, `SDA`, `RST`, `BUSY`) directly to the corresponding FPC gold fingers.

---

## 3. Custom BLE Firmware Telemetry Verification (MCU Register Observations)

> **Note:** All `0xCD` and `0xCA` trace values below are **MCU register observations**, not physical PCB voltage measurements.

Running `docs/Hanshow420Q_Factory_Mode1_RegTelemetry.xml` (commit `f762214`) against `420Q_02A439` (`A4:C1:38:02:A4:39`) produced:
- Capability query `4C` → `CC 01 03` (factory SPI setup `0x0C` + GPIO register telemetry `0x0D`/`0x4D` supported).
- All 10 register snapshots (tags `00`–`07`, `FE`, `FF`) retrieved cleanly via `0x4D`:
  - **Before factory SPI setup (`00`, `01`):** `PB5` transitioned cleanly to `OEN = 0, OUT = 0` (driven LOW); `PD2` (`CS`) had `IE = 1, OEN = 0, OUT = 1, IN = 1`.
  - **After factory HW-SPI setup (`02`–`07`, `FE`, `FF`):**
    - `PD2` (`CS`) showed **`OUT = 1, OEN = 0, IE = 0, IN = 0`** — confirming that `CS` remained driven HIGH and that the earlier `0x0A → 0x02` snapshot drop was solely caused by Telink SDK `spi_masterCSpin_select()` disabling `PD2`'s input buffer (`IE = 0`).
    - `PD4` (`RESET`) toggled `OUT = 1 → 0 → 1 → 0 → 1` with 10 kΩ pull-up enabled.
    - `PB6` (`SDA`) and `PD7` (`SCK`) were switched to HW-SPI alternate function (`GPIO_FUNC = 0`), while `PB7` (`D/C#`) remained GPIO output (`GPIO_FUNC = 1, OEN = 0`).
    - `PA1` (`BUSY`) remained input-only floating (`OEN = 1, IE = 1, PULL = FLOAT, IN = 0`).
- Script timed out deterministically after 20 s with `0x1C` (`C5 01 07 01 4D 00 15 00 00 1C 00`).

---

## 4. Physical Multimeter Measurements

Voltages were measured on both the PCB test pads and the exposed FPC gold fingers (with the FPC fully seated):

| Signal | FPC Pin | CP2102 (`3.34 V`) + Panel | 2× AA (`2.9 V`) + Panel | Panel Unplugged | Notes |
|---|---:|---|---|---|---|
| `VBAT` / `VDDIO` / `VCI` | 15, 16 | `3.34 V` | `2.9 V` | `3.34 V` | Wired straight to `VBAT`; always powered even when `PB5` is idle |
| `VSS` / `BS1` | 17, 8 | `0 V` | `0 V` | `0 V` | Grounded; `BS1 = 0 V` selects 4-wire SPI |
| `RST` (`RES#`) | 10 | Toggles `0 → 3.3 V` | — | Toggles `0 → 3.3 V` | Verified toggling on FPC finger |
| **`VDD` (`VDD_15V`)** | **18** | **`0.7 V`** | **`0.3 V`** | **`0 V`** | Expected `~1.5 V` regulated output; tracks `VBAT` (~2.6 V drop). Diode test unplugged: `OL`; FPC `VSS–VDD` resistance: `0.5 MΩ` |
| `BUSY` | 9 | `1.3–1.38 V` | `1.0 V` | `1.3 V` (pins released) | Floating high-Z; MCU reads logic `0` |
| `VGH` | 21 | `3.2 V` | `2.8 V` | — | `VBAT` minus one diode drop (boost not switching) |
| `VGL` | 23 | `68 mV` | — | — | Boost inactive |
| `VSH1` | 20 | `2.7 V` | — | — | Passive / unboosted |
| `VCOM` | 24 | `0.94 → 0.87 V` | — | — | Unregulated drift |
| `GDR` | 2 | `0 V` | `0 V` | — | Boost gate drive never activates |

**Key electrical finding:** A healthy JD79668's internal 1.5 V digital core regulator (`VDD`, pin 18) regulates flat at `~1.5 V` once `VCI`/`VDDIO` are present and `RES#` is pulsed HIGH, independent of `VBAT` (`2.9 V` vs `3.34 V`). Observing `VDD` drop from `0.7 V` to `0.3 V` when `VBAT` drops from `3.34 V` to `2.9 V` indicates passive leakage rather than an active 1.5 V regulator.

---

## 5. Stock Firmware & Live SRAM/GPIO Investigation

### 5.1 Untouched Stock Boot Behavior
- Reflashed `hanshow_factory_complete_1MiB.bin` onto PCB #1 and compared against untouched PCB #2.
- Built a read-only SWire SRAM/register reader (`TLSR825xComFlasher_sram.py` with `--halt` and `--read-settle-ms`) and captured two full 64 KiB SRAM snapshots (`sram_factory_live.bin`, `sram_factory_live2.bin`, 0 read failures).
- **Finding:** Untouched stock firmware does **not** trigger a display refresh on cold boot. At `0x25AFC..0x25B00`, it executes `0x2E764` (`0x3A854`, 100 kΩ pull-downs → `0 V`) followed by `0x2E7D8` (`0x39AB8` temperature read + `0x3A5AA`, 10 kΩ pull-ups → `3.3 V`).
- The `BUSY` transition `1.3 V → 0 V → 3.3 V` observed right after reset on untouched stock firmware also occurred with the panel **unplugged** (alongside all SPI pins parking at `3.3 V`) — confirming it was MCU pull-down/pull-up parking, not panel activity.

### 5.2 Patched Stock-Firmware Direct Refresh Test
To test the panel using Hanshow's own stock initialization and refresh functions without RF infrastructure, a reversible 2-sector test patch was run on PCB #1:
- **Hook (`0x25AFC`):** Redirected cold boot (after stock `cpu_wakeup_init`, `clock_init`, and `gpio_init`, before `0x2E764`/`0x2E7D8`) to a trampoline in empty padding at `0x03F000`.
- **Trampoline (`0x03F000`):** Disabled hardware WDT (`0x00800622` bit 7), then called the stock sequence directly:
  `0x3A232` (PB5 config) → `0x3A2E4` (PB5 LOW 10 ms) → `0x3A360` (HW-SPI init) → `0x3A310` (dual RESET pulses) → `0x3D284` (JD79668 profile-11 init) → `PON (0x04)` → `500 ms` → `DRF (0x12 00)`, then halted in place without sending Deep Sleep (`0x07`).
- **Result across all 4 hardware combinations (PCB #1/#2 × Panel #1/#2) and both power sources (`3.34 V` CP2102 and `2.9 V` 2× AA):**
  - No display refresh occurred.
  - `VDD` stayed at `0.7 V` (`3.34 V`) / `0.3 V` (`2.9 V`), `GDR = 0 V`, `VGH = 2.8–3.2 V`, `BUSY = 1.0–1.38 V`.
- **Blind SPI readback:** Temperature readback ignoring `BUSY` (tested under `ATC_BLE_OEPL`) returned only `0x00` and `0xFF`.

---

## 6. Cross-Firmware Binary Audit (`420Q` vs `437Q` vs `ATC_BLE_OEPL`)

To rule out an undocumented `HS9118` SiP power/PMIC register, all peripheral MMIO (`0x00800000..0x00800FFF`) and analog-bus (`0x008000B8`) accesses were audited across:
- `hanshow_factory_complete_1MiB.bin` (420Q-N factory, 1 MiB `EB 60 14`)
- `437qn/DumpTLSR825x.bin` and `437qn/tag-026255-eb6013-DumpTLSR825x.bin` (437Q-N factory, 512 KiB `EB 60 13`)
- `hanshow_420q_full_1MiB.bin` (`ATC_BLE_OEPL`)

Findings:
1. `420Q-N` and `437Q-N` factory binaries are compiled from the **same Hanshow codebase** and share the identical Mode-1 cold-start table at `0x39A04` (`00 01 02 03 05 04 05 FF`).
2. **Zero undocumented `HS9118` registers exist** in either factory binary. Every MMIO address (`0x580..0x5B7` GPIO/mux, `0x08/0x09` SPI, `0x622..0x634` timer/WDT, `0xC00` DMA, `0x406/0xF15` RF, `0x90..0x9D` UART/PWM) and every analog access (`0x008000B8`) is standard Telink TLSR8258 SDK.
3. Alternative factory init paths (Mode 0, Mode 2, `config[14] == 17/22`, and the other 24 profile initializers) were audited and ruled out (`config[14] = 4` in this tag's flash; `400BJ668` confirms JD79668 profile 11 `0x3D284`; all profiles require `VDD = 1.5 V` after hardware RESET before SPI traffic).
4. **`PB5` on this board:** In shared Hanshow firmware, `PB5` is an active-LOW power-enable (historically driving an external P-MOSFET on discrete PCBs). Because `VCI`/`VDDIO` are wired directly to `VBAT` on this `HS9118` board, `PB5` is either legacy/unused on this PCB revision or gates an internal passive/sleep path inside the SiP — it is not withholding `VCI`/`VDDIO`.

---

## 7. Remaining Hypotheses & Recommended Next Steps

Without a standalone EPD breakout or logic analyzer, two possibilities remain indistinguishable while the panels remain plugged into the `HS9118` PCBs:

1. **Dead / factory-reject panel batch (most likely):** Both panels share the same `25 05 05` production date (4 hours apart), have never been seen refreshing, and exhibit identical passive `VDD` leakage (`0.7 V` @ `3.34 V`, `0.3 V` @ `2.9 V`), floating `BUSY`, and `0x00`/`0xFF` SPI readback.
2. **An unobservable `HS9118` SiP hardware/passive issue** affecting `VDD` decoupling or internal panel rails.

### Recommended Hardware Isolation
- Test one `AN0420A300-400BJ668-L04` panel on a standard **24-pin EPD breakout** (e.g., DESPI-C02 with a 1 µF cap on `VDD` and an ESP32/Arduino) to verify whether `VDD` regulates to `1.5 V` and `BUSY` responds off-board.
- Optionally probe `VDD` during power-up/reset with an oscilloscope or logic analyzer to check for transient brownout/collapse.

### PCB #1 Restore Commands (SWire)
From `TlsrComSwireWriter` (unlocks `SR1=0x2C` via blank sector `0x040000`, then restores the two patched sectors):

```powershell
python .\TLSR825xComFlasher.py -p COM6 -b 400000 -c 24 -t 70 es 0x040000 0x1000
python .\TLSR825xComFlasher_transport.py -p COM6 -b 400000 -c 24 -t 70 --read-settle-ms 2 write 0x025000 .\orig_025000_backup.bin --limit 0x050000 --yes
python .\TLSR825xComFlasher_transport.py -p COM6 -b 400000 -c 24 -t 70 --read-settle-ms 2 write 0x03F000 .\orig_03F000_zeros.bin --limit 0x050000 --yes
```
