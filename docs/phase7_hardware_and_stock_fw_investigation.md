# Phase 7: Hardware Bring-Up, Live Register Telemetry, and Stock-Firmware Investigation

**Date:** 2026-12-27  
**Branch:** `feature/420q-hwspi-panel-io`  
**Target hardware:** Hanshow Nebular Pro 420Q-N (2 PCBs × 2 panels tested)  
**Factory ground truth:** `hanshow_factory_complete_1MiB.bin` (SHA-256 `efbd929b75567db554bf68905b21605254e42fcdbfea9b03e2c9a6e5170906b2`)  
**Reference datasheet:** Jadard **JD79668AA Data Sheet** v1.0.4 (application schematic p. 9, GPIO timing p. 10, pin definitions pp. 12–13, DC characteristics p. 66)

---

## 1. Executive Summary

**Current diagnosis:** Reproducible EPD bring-up failure with abnormally low `VDD_15V` (FPC pin 18) and floating `BUSY_N` (FPC pin 9). The root cause remains **unresolved** between (a) the panel/controller silicon, (b) the `VDD_15V` decoupling / interface passives, and (c) the board-side `HS9118` SiP circuit. Off-board isolation on a verified 24-pin EPD adapter is required before attributing the fault to a defective panel batch.

Key verified and reported observations:

- **BLE register telemetry (verified MCU register state):** The custom BLE diagnostic firmware (`0x0D` / `0x4D`) configures `PB5`, `PD4`, `PA1`, `PD2`, `PB7`, `PB6`, and `PD7` consistently with the reconstructed factory Mode-1 register configuration at the sampled timestamps, delivers two RESET pulses, and times out cleanly after 20 s waiting for `PA1` (`BUSY_N`) HIGH (`0x1C`). The earlier `PD2` (`CS`) readback drop (`0x0A → 0x02`) was confirmed to be an `IE = 0` input-buffer artifact from Telink SDK `spi_masterCSpin_select()`, not `CS` driving LOW.
- **Physical multimeter observations (reported, DC steady-state):** With `VDDIO` (pin 15) and `VDD` (pin 16) at `3.34 V` (CP2102) or `2.90 V` (2× AA) and `RST_N` (pin 10) toggling `0 → 3.3 V`, pin 18 (`VDD_15V`, nominal `1.5 V`, spec `1.35–1.65 V`) measured **`0.70 V`** at `3.34 V` supply and **`0.30 V`** at `2.90 V` supply. `BUSY_N` measured `1.3–1.38 V` (`~1.0 V` on AA), `GDR` measured `0 V` DC, and no display refresh occurred.
- **Stock-firmware & SRAM-traced probe (execution confirmed on both PCBs):** Untouched stock firmware on cold boot runs a temperature/park path (`0x2E764` / `0x2E7D8`) and does not refresh a retail image. An SRAM-instrumented blind probe (`0x025AFC → 0x03F000`, `patch_03F000_trampoline_trace.bin`, SHA-256 `70e20314fc8b5787178467a7c24697e9acf723f465780be8232a28aa2d2e83fc`) was flashed to **both PCB #1 and PCB #2** and verified by live SWire SRAM readback (`0x0084E000`: `A5 01 02 03 04 05 FF ...` on both boards). This proves the stock sequence executed through `PB5` config (`0x3A232`), `PB5` LOW (`0x3A2E4`), HW-SPI init (`0x3A360`), and dual RESET (`0x3A310`), then blocked identically inside `0x3D284` (`0x3B510 → 0x3B470 → 0x3B2B4` `WAIT_BUSY`) because `BUSY_N` (`PA1`) never asserted HIGH.
- **Static cross-binary MMIO audit:** Across `420Q-N` factory, `437Q-N` factory, and `ATC_BLE_OEPL`, no additional MMIO or analog-bus addresses beyond standard Telink TLSR8258 registers were identified in statically resolved literal-pool access paths. (This does not logically rule out dynamically computed addresses or pure analog/SiP hardware behavior.)

---

## 2. Hardware Identification & Pin Mapping

### 2.1 PCB & MCU/SiP
- **SoC / SiP:** Custom Hanshow **`HS9118`** SiP (TLSR8258-compatible core). External components near the EPD circuit are limited to one `2R2` resistor (`RESE`), one flat inductor, one ceramic capacitor, and one two-terminal diode/cap (plus RF matching); remaining EPD passives appear integrated inside the SiP or panel glass.
- **Exposed PCB test pads next to 24-pin ZIF connector:** `GDR`, `RESE`, `VSH2`, `GND`, `DC`, `VBAT`, `SDA`, `VDD`, `VSH1`, `VGH`, `VSL`, `VGL`, `VCOM`, `CK`, `RST`, `BUSY`, `CS`. (`PB5` has no exposed test pad.)

### 2.2 Signal Mapping (FPC Pin ↔ PCB Silkscreen ↔ JD79668AA Datasheet)

> **Terminology note:** On the JD79668AA datasheet, **pin 16** is primary `2.3–3.6 V` `VDD` (often labeled `VCI` on generic 24-pin diagrams), whereas **pin 18** is the internal `1.5 V` core regulator pin **`VDD_15V`** (silkscreened `VDD` on the Hanshow PCB). The table below maps all three naming conventions explicitly to avoid confusion.

| FPC Pin | PCB Silkscreen | JD79668AA Signal | MCU GPIO (Mode 1) | Function |
|---:|---|---|---|---|
| 2 | `GDR` | `GDR` | — | Booster MOSFET gate drive |
| 3 | `RESE` | `RESE` | — | Booster current-sense resistor (`2R2`) |
| 8 | *(tied to GND)* | `BS` / `BS1` | — | `0 V` (GND) → **4-wire 8-bit SPI** |
| 9 | `BUSY` | `BUSY_N` | `PA1` (input-only) | `0` = busy, `1` = ready |
| 10 | `RST` | `RST_N` | `PD4` | Active-LOW hardware reset |
| 11 | `DC` | `DC` | `PB7` | Command (`0`) / Data (`1`) |
| 12 | `CS` | `CSB` | `PD2` | Active-LOW SPI chip select |
| 13 | `CK` | `SCL` | `PD7` | SPI clock (Mode 0, div 2) |
| 14 | `SDA` | `SDA` | `PB6` | Bidirectional half-duplex SPI data |
| 15 | `VBAT` | `VDDIO` | — | I/O logic supply (`2.3–3.6 V`) |
| 16 | `VBAT` | `VDD` (`VCI`) | — | Primary supply (`2.3–3.6 V`) |
| 17 | `GND` | `VSS` | — | Ground (`0 V`) |
| **18** | **`VDD`** | **`VDD_15V`** | — | **Internal 1.5 V core LDO output (spec `1.35–1.65 V`, external cap to GND)** |
| 21 | `VGH` | `VGP` / `VGH` | — | Positive gate supply |
| 23 | `VGL` | `VGN` / `VGL` | — | Negative gate supply |

Continuity was verified from the PCB SPI pads (`CS`, `DC`, `CK`, `SDA`, `RST`, `BUSY`) to the corresponding FPC fingers. `BS1 = GND` matches the firmware's 4-wire 8-bit SPI Mode 0 (`CPOL = 0, CPHA = 0`) configuration with `spi_set_share_mode_en()`.

### 2.3 Panels (2 Units Tested)
Both panels arrived displaying static retail images and have never been observed refreshing:

| Attribute | Panel #1 | Panel #2 |
|---|---|---|
| Back marking | `AN0420A300-400BJ668-L04` / `HS19-005327-L2` / `SPQ15S-V01 018526` | `AN0420A300-400BJ668-L04` / `HS19-005327-L2` / `SPQ15S-V01 021138` |
| Production timestamp | `25 05 05 16:04` | `25 05 05 20:35` |
| FPC marking | `AYD-2510` / `HS-E4.2LE-V4.0-C` | `AYD-2510` / `HS-E4.2LE-V4.0-C` |
| Inferred controller | **Jadard JD79668 / JD79668AA** (4.2" 400×300 BWRY; factory profile 11 at `0x3D284`) | Same |

---

## 3. Custom BLE Firmware Telemetry Verification (MCU Register Observations)

> **Scope restriction:** All `0xCD` and `0xCA` trace values are **MCU register observations at sampled timestamps**. They do not measure analog PCB voltages, signal edge shapes, or full factory execution timing equivalence.

Running `docs/Hanshow420Q_Factory_Mode1_RegTelemetry.xml` (commit `f762214`) on `420Q_02A439` (`A4:C1:38:02:A4:39`) recorded:
- Capability query `4C` → `CC 01 03` (factory HW-SPI setup `0x0C` + GPIO register telemetry `0x0D`/`0x4D`).
- All 10 register snapshots (tags `00`–`07`, `FE`, `FF`) via `0x4D`:
  - `PB5`: `OEN = 0, OUT = 0` (driven LOW).
  - `PD2` (`CS`): `OUT = 1, OEN = 0, IE = 0, IN = 0` after factory HW-SPI setup — resolving the earlier `0x0A → 0x02` snapshot discrepancy as an `IE = 0` readback artifact from `spi_masterCSpin_select()`.
  - `PD4` (`RST_N`): `OUT = 1 → 0 → 1 → 0 → 1` with 10 kΩ pull-up.
  - `PB6` (`SDA`) and `PD7` (`SCL`): HW-SPI alternate function (`GPIO_FUNC = 0`); `PB7` (`DC`): GPIO output (`GPIO_FUNC = 1, OEN = 0`).
  - `PA1` (`BUSY_N`): input-only floating (`OEN = 1, IE = 1, PULL = FLOAT, IN = 0`).
- Script ended cleanly at `WAIT_BUSY` with timeout `0x1C` (`C5 01 07 01 4D 00 15 00 00 1C 00`) after ~20 s; no SPI bytes were transmitted on this gated path.

---

## 4. Physical Multimeter Measurements (Reported, DC Steady-State)

> **Instrument limitation:** Measurements below were taken with a DC multimeter on PCB test pads and seated FPC gold fingers. A DC multimeter cannot rule out brief switching pulses on `GDR`, transient `VDD_15V` startup blips, or short brownouts.

| Signal (FPC Pin) | CP2102 (`3.34 V`) + Panel | 2× AA (`2.90 V`) + Panel | Panel Unplugged | Notes |
|---|---:|---:|---:|---|
| `VDDIO` / `VDD` (15, 16) | `3.34 V` | `2.90 V` | `3.34 V` | Wired straight to `VBAT`; always present regardless of `PB5` |
| `VSS` / `BS1` (17, 8) | `0 V` | `0 V` | `0 V` | Grounded |
| `RST_N` (10) | Toggles `0 → 3.3 V` | not recorded | Toggles `0 → 3.3 V` | Verified toggling on FPC finger |
| **`VDD_15V` (18)** | **`0.70 V`** | **`0.30 V`** | **`0 V`** | Below `1.35–1.65 V` operating spec; tracks `VBAT` (~2.6 V drop). Unplugged diode test: `OL`; unplugged FPC `VSS–VDD_15V` resistance: `0.5 MΩ` |
| `BUSY_N` (9) | `1.30–1.38 V` | `1.0 V` | `1.3 V` (pins released) | Indeterminate logic level; MCU reads `0` |
| `VGH` / `VGP` (21) | `3.2 V` | `2.8 V` | — | Near `VBAT` minus one diode drop |
| `VGL` / `VGN` (23) | `68 mV` | — | — | No sustained negative boost |
| `VSH1` (20) | `2.7 V` | — | — | No sustained high-voltage boost |
| `VCOM` (24) | `0.94 → 0.87 V` | — | — | Drifting / unregulated |
| `GDR` (2) | `0 V` | `0 V` | — | No sustained DC gate drive |

The ~0.4 V drop in `VDD_15V` (`0.70 V → 0.30 V`) tracking the ~0.44 V drop in `VBAT` (`3.34 V → 2.90 V`) suggests the 1.5 V regulator is not actively regulating under these test conditions. However, without isolating the pin-18 decoupling capacitor, PCB trace/SiP net, and supply impedance under transient load, this observation alone cannot distinguish failed controller silicon from an external passive/loading/connection fault.

---

## 5. Stock-Firmware Testing, Patch Manifest & TC32 Disassembly

### 5.1 Untouched Stock Cold-Boot Behavior & Live SRAM Snapshots
- Reflashed `hanshow_factory_complete_1MiB.bin` onto PCB #1; kept PCB #2 on its untouched factory flash.
- Captured two 64 KiB SRAM snapshots (`sram_factory_live.bin`, `sram_factory_live2.bin`, 0 SWire failures) using `TLSR825xComFlasher_sram.py --halt`.
- On cold boot (`0x25AFC..0x25B00`), untouched stock firmware does **not** refresh the display: it calls `0x2E764` (`0x3A854`, 100 kΩ pull-downs → `0 V`) and `0x2E7D8` (`0x39AB8` temperature read + `0x3A5AA`, 10 kΩ pull-ups → `3.3 V`). The `1.3 V → 0 V → 3.3 V` transition observed on `BUSY_N` after reset on untouched stock boot also occurred with the panel **unplugged** (alongside all SPI pins parking at `3.3 V`), indicating MCU pull-down/pull-up parking rather than panel activity.

### 5.2 Patch Artifact Manifest (All Files 4,096 Bytes, Verified Against 1 MiB Factory Dump)

All three `orig_*` backups match the corresponding 4 KiB sector of `hanshow_factory_complete_1MiB.bin` byte-for-byte:

| Sector Base | Factory Fill | Original Backup & SHA-256 | Patch Binary & SHA-256 | Changed Bytes | Status |
|---|---|---|---|---:|---|
| `0x025000` | Code | `orig_025000_backup.bin`<br>`2b17c2efd56f3e739b0e57aa4fb43568a4701a2f30a2cbea36c9d84295844b50` | `patch_025000_boot_refresh.bin`<br>`ae743f5f9090946ce257c00657b244e0f440ae54ce490ecc18fb118a48f6c204` | 3 | Active hook on PCB #1 |
| `0x03F000` | All `0x00` | `orig_03F000_zeros.bin`<br>`ad7facb2586fc6e966c004d7d1d16b024f5805ff7cb47c7a85dabd8b48892ca7` | `patch_03F000_trampoline.bin`<br>`a3a41ef443c3a79066eab97a3282457518671e3fbd1f0845f86c89a471fbde74` | 80 | Active blind-probe trampoline on PCB #1 |
| `0x040000` | All `0xFF` | `orig_040000_blank.bin`<br>`f47a8ec3e9aff2318d896942282ad4fe37d6391c82914f54a5da8a37de1300c6` | `patch_040000_trampoline.bin`<br>`c8625a42125cd1b47503bea9e785e59a963b7b508002ffdedf44b78c492e90b8` | 47 | **Superseded** earlier variant on 256 KiB XIP boundary; sector later erased to `0xFF` during unlock (`es 0x040000 0x1000`) |

### 5.3 Verified TC32 Disassembly (`tc32-elf-objdump -D -b binary -m tc32 -M force-thumb`)

**Hook at `0x025AFC` (`patch_025000_boot_refresh.bin`):**
```text
Factory: 0x025AFC:  9008 9e32   tjl 0x2e764
Patched: 0x025AFC:  9019 9a80   tjl 0x3f000   ; redirects before 0x2E764 / 0x2E7D8
```

**Active blind forced-refresh probe (`patch_03F000_trampoline.bin`):**
```text
0x03F000:  6500        tpush    {lr}
0x03F002:  0b13        tloadr   r3, [pc, #76]   ; literal 0x00800622 (at 0x03F050)
0x03F004:  481a        tloadrb  r2, [r3, #0]
0x03F006:  a180        tmovs    r1, #0x80       ; FLD_TMR_WD_EN
0x03F008:  038a        tbclrs   r2, r1          ; disable hardware WDT
0x03F00A:  401a        tstorerb r2, [r3, #0]
0x03F00C:  97fb 9911   tjl      0x3a232         ; PB5 power config
0x03F010:  97fb 9968   tjl      0x3a2e4         ; PB5 LOW (~10 ms)
0x03F014:  97fb 99a4   tjl      0x3a360         ; HW-SPI & EPD GPIO init
0x03F018:  97fb 997a   tjl      0x3a310         ; dual RESET pulses
0x03F01C:  97fe 9932   tjl      0x3d284         ; JD79668 profile-11 init (skips 0x3B2B4 BUSY gate)
0x03F020:  a004        tmovs    r0, #0x04       ; PON
0x03F022:  97fb 9f1d   tjl      0x3ae60         ; epd_write_cmd
0x03F026:  a0c3        tmovs    r0, #0xc3
0x03F028:  f200        tshftls  r0, r0, #8      ; 0xC300 = 49,920
0x03F02A:  97fb 9d78   tjl      0x3ab1e         ; delay
0x03F02E:  a012        tmovs    r0, #0x12       ; DRF
0x03F030:  97fb 9f16   tjl      0x3ae60         ; epd_write_cmd
0x03F034:  a000        tmovs    r0, #0x00
0x03F036:  97fb 9f99   tjl      0x3af6c         ; epd_write_data
0x03F03A:  a0c2        tmovs    r0, #0xc2
0x03F03C:  f080        tshftls  r0, r0, #2      ; 0x0308 = GPIO_PD3
0x03F03E:  97fb 98a5   tjl      0x3a18c         ; GPIO/LED call
0x03F042:  87fe        tj.n     0x3f042         ; halt in place (no Deep Sleep 0x07)
```

**Superseded experimental trampoline (`patch_040000_trampoline.bin`):**
```text
0x040000:  tpush {lr}; tjl 0x20d44; tjl 0x3a232; tjl 0x3a2e4; tjl 0x3a360;
           tjl 0x3a310; tjl 0x3b2b4 (BUSY); tjl 0x3d284; tjl 0x3b2b4;
           tjl 0x3df4c; tjl 0x3b2b4; tjl 0x3de2c; tpop {pc}
```

> **Live SRAM execution proof (`patch_03F000_trampoline_trace.bin`, SHA-256 `70e20314fc8b5787178467a7c24697e9acf723f465780be8232a28aa2d2e83fc`):**
> To independently prove execution, an instrumented version of the `0x03F000` trampoline writing sequential stage breadcrumbs to unused SRAM `0x0084E000` was flashed to PCB #1 (verified full-sector readback), power-cycled with RTS disconnected for 3 s, and read back after `-t 70` halt:
> - Flash hook readback (`0x025AF8..0x025B07`): `00 A8 05 C1 19 90 80 9A 08 90 6A 9E FB 97 1E 99` (confirms `tjl 0x3f000` at `0x025AFC`).
> - SRAM marker readback (`0x0084E000..0x0084E00F`): **`A5 01 02 03 04 05 FF FF FF FF FF FF FF FF FF FF`**.
> - **Decoded execution trace:**
>   - `A5`: trampoline entered
>   - `01`: hardware WDT disabled (`[0x00800622] &= ~0x80`)
>   - `02`: returned from `0x3A232` (`PB5` config)
>   - `03`: returned from `0x3A2E4` (`PB5` LOW ~10 ms)
>   - `04`: returned from `0x3A360` (HW-SPI & EPD GPIO init)
>   - `05`: returned from `0x3A310` (dual RESET pulses)
>   - Stopped inside `0x3D284` (stage `06` never written): disassembly of `0x3D284` confirms that after sending the JD79668 profile-11 init registers (`0x4D 78`, `0xAE 8F`, `0xBD 80`, `0xB6 0F`, `0x00 07 29`, `0x01 07 00`, `0x03 10 54 44`, `0x30 08`, `0xF0 7D`, `0x61 ...`, `0x65 00 00 00 00`, `0xE3 22`, `0xE7 1C`, `0xE9 01`), `0x3D3AC` calls `0x3B510 → 0x3B470` (`0x41 00`, `0x40` temp sensor) → **`0x3B2B4` (`WAIT_BUSY` for `PA1` HIGH)**. Because `BUSY_N` never asserted HIGH, execution blocked inside `0x3B2B4` before reaching `PON`/`DRF`/`PD3`.

### 5.4 Per-Board / Per-Panel Test Matrix

| PCB | Flashed Firmware | Panel Tested | Supply | Observed Outcome |
|---|---|---|---|---|
| PCB #1 | Custom BLE diag (`ATC_Paper.bin`, `0x0D`/`0x4D`) | Panel #1 | CP2102 (`3.34 V`) | `0xCD` register parity verified; `BUSY_N` LOW → `0x1C` timeout at 20 s; `VDD_15V = 0.70 V` |
| PCB #1 | `ATC_BLE_OEPL` (`hanshow_420q_full_1MiB.bin`) | Panel #1 | CP2102 (`3.34 V`) | No refresh; blind SPI temp readback returned `0x00` / `0xFF` |
| PCB #1 | Untouched stock (`hanshow_factory_complete_1MiB.bin`) | Panel #1, Panel #2 | CP2102 (`3.34 V`) | Cold-boot park (`1.3 → 0 → 3.3 V`); `VDD_15V = 0.70 V`; no refresh (none expected on cold boot) |
| PCB #1 | Stock + `0x025AFC → 0x03F000` traced probe | Panel #1, Panel #2 | CP2102 (`3.34 V`) & 2× AA (`2.90 V`) | **Execution proven via `0x84E000` (`A5 01 02 03 04 05`)**; blocked in `0x3D284 → 0x3B510 → 0x3B470 → 0x3B2B4` (`WAIT_BUSY`); `VDD_15V = 0.70 / 0.30 V`, `GDR = 0 V`, `VGH = 3.2 / 2.8 V`, `BUSY_N = 1.38 / 1.0 V` |
| PCB #2 | Untouched stock | Panel #1, Panel #2 | CP2102 (`3.34 V`) | Cold-boot park (`3.3 V` on SPI pins); `VDD_15V = 0.70 V`; no refresh (none expected on cold boot) |
| PCB #2 | Stock + `0x025AFC → 0x03F000` traced probe (`SR2=0x38` OTP lock bits) | Panel #2 | CP2102 (`3.34 V`) | **Execution proven via `0x84E000` (`A5 01 02 03 04 05`)**; blocked identically in `0x3D284 → 0x3B510 → 0x3B470 → 0x3B2B4` (`WAIT_BUSY`); no refresh |
| PCB #2 | Stock + Phase 7.1 profile-autodetect probe (`patch_03F000_phase71_probe.bin`) | Panel #2 | CP2102 (`3.34 V`) | **Full completion (`stage = 0x5A`)**: `profile_id = 0x0B (11)` → `0x0003D285` (`0x3D284`), `transport = 0x01`, `busy_pol = 0x55`, `400×300` 4-color; pre-init `0x3B2B4` timed out in **`20.074 s`**; dynamically invoked `0x0003D285` executed and returned in **`20.075 s`**; `PA_IN = 0x01` (`PA1 = 0`) at all 3 checkpoints |

### 5.5 Phase 7.1: Live Factory Profile Autodetection & Full Callback Execution Proof (`patch_03F000_phase71_probe.bin`)

To eliminate any assumption that profile 11 (`0x3D284`) was merely inferred statically — and to prove both **profile chosen** and **profile executed to return** — a second trampoline (`patch_03F000_phase71_probe.bin`, SHA-256 `d7c86684fa957035b5a055c94021d05fa34a9ea11b1ec28b5e6e2c29e793c76b`) was executed on PCB #2 after real factory boot (`0x25A8C..0x25AF4`) loaded flash config and ran `0x3B340`. It dynamically read `config[14]` (`[0x00843C0E]`), indexed Hanshow's callback table `0x00039BA8[profile_id]`, snapshotted all 32 bytes of `0x00843C00..0x00843C1F`, and executed `0x3A232 → 0x3A2E4 → 0x3A360 → 0x3A310 → 0x3B2B4 → fn()` via `tjex r3`.

Raw 64-byte SWire SRAM readback (`0x0084E000..0x0084E03F`, completed run on PCB #2):
```text
84E000  71 0B 01 55 85 D2 03 00 5A 01 01 EB 10 18 7A 05
84E010  C0 E8 9E 18 01 FF FF FF 78 20 C4 2B FF FF FF FF
84E020  A4 01 00 90 01 2C 01 00 04 01 00 00 00 00 0B 28
84E030  01 55 00 00 03 00 00 00 00 00 00 00 00 00 00 00
```

Decoded live factory state and timing (fixed 16 MHz system timer):
- **Magic / Final stage:** `0x71`, **`stage = 0x5A`** (every stage `01 → 02 → 03 → 04 → 05 → 06 → 07 → 5A` completed and halted cleanly).
- **Live selected profile (`[0x00843C0E]`):** **`0x0B` (11)** → table `0x39BA8[11]` = **`0x0003D285`** (`0x3D284 | 1`, JD79668 initializer).
- **Live panel geometry (`0x00843C00..0F`):** model `0x01A4` (**420**), width `0x0190` (**400**), height `0x012C` (**300**), colors `0x04` (**4-color BWRY**), sub-type `0x28`.
- **Live transport mode (`[0x00843C10]`):** **`0x01`** (Mode 1 HW-SPI); **BUSY polarity (`[0x00843C11]`):** **`0x55`** (`!= 0xAA`, `PA1` HIGH = READY).
- **Original WDT register (`[0x00800622]`):** `0xEB` (`FLD_TMR_WD_EN` bit 7 = `1`).
- **Pre-init `0x3B2B4` (`WAIT_BUSY`) timing:**
  - `tick_pre`  (`+0x0C..0F`) = `0x057A1810` (`5.743 s` post-boot)
  - `tick_post` (`+0x10..13`) = `0x189EE8C0` (`25.817 s` post-boot)
  - **Duration:** `0x1324D0B0` = `321,179,824` ticks = **`20.0737 s`** (matches `20,001 × 1 ms` timeout).
- **Dynamically invoked `0x0003D285` (`0x3D284`) timing:**
  - `tick_end` (`+0x18..1B`) = `0x2BC42078` (`45.892 s` post-boot)
  - **Duration:** `0x132537B8` = `321,206,200` ticks = **`20.0754 s`** (`~1.65 ms` for the JD79668 SPI register sequence + `20.074 s` for its internal `0x3B510 → 0x3B470 → 0x3B2B4` timeout).
- **Live `PA_IN` (`0x00800580`) at all 3 checkpoints:** **`0x01`** before `0x3B2B4`, **`0x01`** after `0x3B2B4`, **`0x01`** after `0x3D284` returned (`bit 1` = `PA1`/`BUSY_N` stayed **`0`** throughout).

This decisively proves both **profile selection** and **full callback execution/return** on the live factory firmware, ruling out profile-selection, transport-mode, BUSY-polarity, and silent crash/hang hypotheses.

---

## 6. Static Cross-Firmware MMIO Audit (`420Q` vs `437Q` vs `ATC_BLE_OEPL`)

Audited statically resolved 32-bit literal-pool references in `0x00800000..0x00800FFF` and analog-bus accesses (`0x008000B8`) across `hanshow_factory_complete_1MiB.bin` (420Q-N), `437qn/DumpTLSR825x.bin` & `tag-026255-eb6013-DumpTLSR825x.bin` (437Q-N), and `hanshow_420q_full_1MiB.bin` (`ATC_BLE_OEPL`):

- `420Q-N` and `437Q-N` factory images share the same Hanshow codebase and identical Mode-1 cold-start table at `0x39A04` (`00 01 02 03 05 04 05 FF`).
- **No additional MMIO or analog-bus addresses beyond standard Telink TLSR8258 registers** (`0x580..0x5B7` GPIO/mux, `0x08/0x09` SPI, `0x622..0x634` timer/WDT, `0xC00` DMA, `0x406/0xF15` RF, `0x90..0x9D` UART/PWM, and standard SDK `0x008000B8` pull/IE/sleep calls) were identified in the statically resolved access paths. *(Caveat: static literal-pool scanning cannot rule out dynamically computed register addresses or unmapped SiP hardware behavior.)*
- Alternative factory init paths (Mode 0, Mode 2, `config[14] == 17/22`, other profile initializers) were reviewed and ruled out. *(Note on naming: an earlier flash-config inspection noted a flash field value of `4`, whereas the live runtime EPD struct at SRAM `0x00843C0E` populated by `0x3B340(0x23)` is confirmed to be **`0x0B` (11)** → `0x0003D285` = `0x3D284` JD79668, as captured in Section 5.5.)*
- **`PB5` on this board:** Driven active-LOW in shared Hanshow firmware (`0x3A232`/`0x3A2E4`). Because `VDDIO`/`VDD` (pins 15–16) are wired directly to `VBAT` on this PCB, `PB5` is either legacy/unused on the `HS9118` revision or controls an internal SiP passive/sleep path rather than switching `VDDIO`/`VDD`.

---

## 7. Next Steps & Safe Restore Procedure

### 7.1 Recommended Minimal Isolation Sequence
1. **Verify PCB #1 flash state & restore:** Read back sectors `0x025000`, `0x03F000`, and `0x040000` and compare SHA-256 against the factory backups in Section 5.2 before and after restoring.
2. **If re-testing the `0x03F000` probe:** Add a verified SRAM execution marker (readable via `TLSR825xComFlasher_sram.py --halt`) before interpreting panel silence.
3. **Isolate `VDD_15V` off-board:** Test one `AN0420A300-400BJ668-L04` panel on a pin-verified 24-pin EPD breakout implementing the JD79668AA application circuit (including external `VDD_15V` decoupling capacitor, booster passives, and `BS1 = GND`).
   - **Safety:** Use a **3.3 V logic interface only** (do not connect 5 V GPIO directly). **Do not inject 1.5 V externally into `VDD_15V` (pin 18).**
4. **Dynamic capture (when oscilloscope/logic analyzer is available):** Capture `VDD_15V`, `RST_N`, `BUSY_N`, `GDR`, and `VBAT` during reset/power-on to rule out transient brownout or short startup blips.

### 7.2 PCB #1 SWire Restore Commands (With Readback Verification)

From `TlsrComSwireWriter` (unlocks `SR1=0x2C` via blank sector `0x040000`, restores `0x025000` and `0x03F000`, and verifies `0x040000` remains erased `0xFF`):

```powershell
# 1. Unlock lower flash protection (erases blank 0x040000 sector to all 0xFF)
python .\TLSR825xComFlasher.py -p COM6 -b 400000 -c 24 -t 70 es 0x040000 0x1000

# 2. Restore the two patched sectors from exact factory backups
python .\TLSR825xComFlasher_transport.py -p COM6 -b 400000 -c 24 -t 70 --read-settle-ms 2 write 0x025000 .\orig_025000_backup.bin --limit 0x050000 --yes
python .\TLSR825xComFlasher_transport.py -p COM6 -b 400000 -c 24 -t 70 --read-settle-ms 2 write 0x03F000 .\orig_03F000_zeros.bin --limit 0x050000 --yes

# 3. Read back all three sectors and verify SHA-256 matches Section 5.2 before declaring PCB #1 restored
python .\TLSR825xComFlasher.py -p COM6 -b 400000 -c 24 -t 70 rf 0x025000 0x1000 verify_025000.bin
python .\TLSR825xComFlasher.py -p COM6 -b 400000 -c 24 -t 70 rf 0x03F000 0x1000 verify_03F000.bin
python .\TLSR825xComFlasher.py -p COM6 -b 400000 -c 24 -t 70 rf 0x040000 0x1000 verify_040000.bin
Get-FileHash verify_025000.bin, verify_03F000.bin, verify_040000.bin -Algorithm SHA256
```
