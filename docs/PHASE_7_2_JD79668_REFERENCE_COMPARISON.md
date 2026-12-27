# Phase 7.2 — JD79668 Reference Driver Comparison and BUSY Investigation

**Date:** 2026-12-27  
**Repository / Branch:** `DimitrieDinu/ATC_TLSR_Paper_420Q-N` (`feature/420q-hwspi-panel-io`)  
**Target hardware:** Hanshow Nebular Pro-420Q-N (`HSEL4Q_04_20M_33`, `HS9118` SiP, 1 MiB JEDEC `EB 60 14`, panel `AN0420A300-400BJ668-L04` / FPC `AYD-2510` `HS-E4.2LE-V4.0-C`)  
**Scope:** Static source/disassembly/datasheet cross-check against the Good Display `GDEM042F52` reference driver and Jadard `JD79668AA` v1.0.4 datasheet, combined with verified Phase 7 / 7.1 live SRAM telemetry. No blind refresh or hardware flashing was performed in this phase.

---

## 1. Evidence and Source Inventory

| Artifact / Source | Location / Identifier | Role & Verification Status |
|---|---|---|
| Hanshow 420Q-N factory flash dump | `firmware/hanshow_factory_complete_1MiB.bin`<br>SHA-256 `efbd929b75567db554bf68905b21605254e42fcdbfea9b03e2c9a6e5170906b2` | Primary binary ground truth; disassembled directly via `tc32-elf-objdump -D -b binary -m tc32 -M force-thumb`. *(Not to be confused with `hanshow_420q_full_1MiB.bin`, which is an `ATC_BLE_OEPL` capture.)* |
| Good Display `GDEM042F52` Arduino demo | `A32-GDEM042F52-20240618/A32-GDEM042F52/A32-GDEM042F52-F-20250213/GDEM042F52_Arduino/`<br>`Display_EPD_W21.cpp`, `Display_EPD_W21.h`, `Display_EPD_W21_spi.cpp`, `Display_EPD_W21_spi.h`, `GDEM042F52_Arduino.ino`, `Ap_29demo.h` | Verified directly from source lines (`EPD_init`, `EPD_init_Fast`, `EPD_update`, `EPD_sleep`, `lcd_chkstatus`, `PIC_display`). |
| Jadard `JD79668AA` Datasheet v1.0.4 (2023/06/20, 81 pp.) | `ABUIABA9GAAgutuhvAYo9cXl6AE.pdf` (inside `A32-GDEM042F52-20240618.zip`) | Verified directly: pp. 9–16 (application circuit, GPIO timing, power block, pins, 3/4-wire SPI), pp. 19–36 (`R00H`–`R41H`), pp. 59–69 (power-on/off/DSLP sequences, MTP defaults, DC/AC specs). |
| Prior Phase 7 & 7.1 reports & traces | `docs/phase7_hardware_and_stock_fw_investigation.md`, `TlsrComSwireWriter/patch_03F000_trampoline_trace.bin`, `patch_03F000_phase71_probe.bin` | Live SRAM traces (`A5 01 02 03 04 05` on PCB #1 & #2; Phase 7.1 `71 0B 01 55 85 D2 03 00 5A ...` on PCB #2) and DC multimeter readings. |
| Custom BLE diagnostic firmware | `Firmware/src/epd_script.{h,c}`, `Firmware/src/epd_diag.{h,c}`, `Firmware/src/epd_panel_io.{h,c}` | Inspected for Task 5 scriptable diagnostic implications. |

---

## 2. Full Good Display `GDEM042F52` Reference Sequences

**SPI transport (`GDEM042F52_Arduino.ino:6–13`, `Display_EPD_W21_spi.cpp:1–25`):**
- `SPI_MODE0` (`CPOL=0, CPHA=0`), `MSBFIRST`, `10 MHz` (`SPISettings(10000000, MSBFIRST, SPI_MODE0)`).
- Every `EPD_W21_WriteCMD(cmd)` pulses `CS=0, DC=0`, shifts 1 byte, `CS=1`.
- Every `EPD_W21_WriteDATA(val)` pulses `CS=0, DC=1`, shifts 1 byte, `CS=1`.
- `lcd_chkstatus()` (`Display_EPD_W21.cpp:149–155`): unbounded spin `while (isEPD_W21_BUSY != 1) {}` (`0` = BUSY, `1` = READY).
- 2-bpp pixel encoding (`Display_EPD_W21.h:5–8`): `black = 0x00`, `white = 0x01`, `yellow = 0x02`, `red = 0x03`, `400 × 300 / 4 = 30,000` bytes (`ALLSCREEN_BYTES`).

### 2.1 Good Display Normal Initialization (`EPD_init()`, `Display_EPD_W21.cpp:4–56`)
1. `delay(20)`
2. `RST = 0`, `delay(40)`, `RST = 1`, `delay(50)`
3. **No pre-command `lcd_chkstatus()` wait.**
4. Register writes:
   - `4D 78`
   - `00 0F 29` (`PSR`: 400×300, `UD=1` scan up, `SHL=1`, `SHD_N=1`, `RST_N=1`; `FOPT=1`, `TS_AUTO=1`, `VC_LUTZ=1`)
   - `06 0D 12 24 25 12 29 10` (`BTST`)
   - `30 08` (`PLL`: `Dyna=1`, `FR=000` 12.5 Hz)
   - `50 37` (`CDI`: `VBD=001` white border, `DDX=1`, `CDI=0111`)
   - `61 01 90 01 2C` (`TRES`: 400 × 300)
   - `AE CF`
   - `B0 13`
   - `BD 07`
   - `BE FE`
   - `E9 01`
5. `04` (`PON`: Power ON)
6. **`lcd_chkstatus()`** — waits for `BUSY_N == 1` (READY).

### 2.2 Good Display Fast Initialization (`EPD_init_Fast()`, `Display_EPD_W21.cpp:59–133`)
1. `delay(100)`
2. `RST = 0`, `delay(50)`, `RST = 1`, `delay(50)`
3. **`lcd_chkstatus()`** — **explicitly waits for `BUSY_N == 1` after hardware RESET, before any SPI command.**
4. Register writes:
   - `4D 78`
   - `00 0F 29` (`PSR`)
   - `01 07 00` (`PWR` — 2-byte form: `VSC_EN=1, VDS_EN=1, VDG_EN=1`, `VGPN=00` ±20 V)
   - `03 10 54 44` (`POFS`)
   - `06 0F 0A 2F 25 22 2E 21` (`BTST`)
   - `50 37` (`CDI`)
   - `61 01 90 01 2C` (`TRES`: 400 × 300)
   - `E3 22` (`PWS`)
   - `B6 6F`
   - `B4 D0`
   - `E9 01`
   - `30 08` (`PLL`)
5. `04` (`PON`)
6. **`lcd_chkstatus()`** — waits for `BUSY_N == 1`.
7. Fast-temperature override / trigger:
   - `E0 02` (`CCSET`: enable forced temperature / fast mode)
   - `E6 5A` (forced temperature value)
   - `A5 00`
8. **`lcd_chkstatus()`** — waits for `BUSY_N == 1`.

### 2.3 Good Display Image Transfer, Refresh, and Shutdown (`Display_EPD_W21.cpp:134–273`)
- **Pixel transfer (`PIC_display` / `Display_All_*`):** `10` (`DTM`) followed by 30,000 data bytes (2 bpp MSB-first).
- **Refresh (`EPD_update`):** `12 00` (`DRF`) → `lcd_chkstatus()`.
- **Shutdown (`EPD_sleep`):** `02 00` (`POF`) → `lcd_chkstatus()` → `07 A5` (`DSLP`).

---

## 3. Reconstructed Hanshow 420Q-N Profile-11 Sequence (Verified From TC32 Binary)

Verified directly from `hanshow_factory_complete_1MiB.bin` with live SRAM config `0x00843C00..0x00843C1F` captured in Phase 7.1 (`model = 0x01A4 (420)`, `W = 0x0190 (400)`, `H = 0x012C (300)`, `config[10] = 0x00`, `config[14] = 0x0B (11)`, `config[15] = 0x28`, `0x843C10 = 0x01` (Mode 1), `0x843C11 = 0x55` (`BUSY_N` HIGH = READY), `0x843C14 = 0x03`).

**SPI transport (`0x3A360`, `0x3AE60`, `0x3AF6C`):**
- Mode 1 HW-SPI (`SPI_MODE0`, divider `2`, `SPI_GPIO_GROUP_B6B7D2D7`, `spi_set_share_mode_en()`, `PB7` restored to GPIO `DC`, `PD2` GPIO `CSB`, `PD4` `RST_N` 10 kΩ pull-up, `PA1` `BUSY_N` floating input).
- Every `0x3AE60(cmd)` sets `DC=0`, asserts `CS=0`, writes 1 byte via HW-SPI, deasserts `CS=1`.
- Every `0x3AF6C(data)` sets `DC=1`, asserts `CS=0`, writes 1 byte via HW-SPI, deasserts `CS=1`.
- Soft-SPI read (`0x3AB9C` / `0x3ADB8` / `0x3ACB8`) enables `PB6` input buffer via TLSR8258 analog register `0xBD` bit 6 before clocking in bytes.

### 3.1 Cold-Start Bring-Up (`0x39A04`: `00 01 02 03 05 04 05 FF`)
1. **Slot `00` (`0x3A232`):** Configure `PB5` output.
2. **Slot `01` (`0x3A2E4`):** Drive `PB5` LOW (`0x3A18C`), delay `0x3AB1E(1000)` = **10.0 ms** (`0x3AB1E` uses `10 µs` ticks at fixed 16 MHz).
3. **Slot `02` (`0x3A360`):** Initialize HW-SPI and EPD GPIOs (Mode 1).
4. **Slot `03` (`0x3A310`):** Dual hardware RESET on `PD4`:
   - `RST = 1`, delay `0x3AB1E(2000)` (**20 ms**)
   - `RST = 0`, delay `0x3AB1E(20000)` (**200 ms**)
   - `RST = 1`, delay `0x3AB1E(2000)` (**20 ms**)
   - `RST = 0`, delay `0x3AB1E(20000)` (**200 ms**)
   - `RST = 1`, delay `0x3AB1E(2000)` (**20 ms**)
5. **Slot `05` (`0x3B2B4` — Gate 1, pre-profile `WAIT_BUSY`):**
   - Delay `1.0 ms` (`0x3AB1E(100)`), then poll `PA1` up to `20,001` iterations × `1.0 ms` (**~20.07 s timeout**). Returns `void` even on timeout.

### 3.2 Profile-11 Initializer (`0x3D284`, via `0x39BA8[11] = 0x0003D285`)
1. `4D 78` (`0x3D286..3D290`)
2. `AE 8F` (`0x3D292..3D29C`)
3. `BD 80` (`0x3D29E..3D2A8`)
4. `B6 0F` (`0x3D2AA..3D2B4`)
5. `00 07 29` (`PSR`: `UD=0` scan down; `0x3D2B6..3D2C6`)
6. `01 07 00` (`PWR`: 2-byte form; `0x3D2C8..3D2D8`)
7. `03 10 54 44` (`POFS`; `0x3D2DA..3D2F0`)
8. **Booster helper `0x3C36C(profile=11, cfg14=3, W=400, H=300)` (`0x3D2F2..3D30C`):**
   - `0x3C2D6()` returns `1` for profile 11.
   - Because live `[0x00843C14] == 3`, branch `0x3C39C` **skips** the `0x92` OTP check (`0x3C1C0`).
   - At `0x3C760` (`r4 == 11`), checks 16-bit model `[0x00843C00..01]` (`0x01A4` = 420) against `0x0136` (310); takes the `!=` branch (`0x3C7A4`):
   - Sends **`06 0F 00 3F 0A 25 2D 18`** (`BTST`).
9. `30 08` (`PLL`; `0x3D30E..3D318`)
10. **CDI helper `0x3BDD2((config[10] >> 3) & 0xF)` (`0x3D31A..3D322`):** With live `config[10] = 0x00`, sends **`50 37`** (`0x3BE1C`).
11. `F0 7D` (`0x3D324..3D32E`)
12. `61 01 90 01 2C` (`TRES`: `(400+7)>>8`, `(400+7)&0xF8`, `300>>8`, `300&0xFF`; `0x3D330..3D368`)
13. `65 00 00 00 00` (`GSST`; `0x3D36A..3D386`)
14. `E3 22` (`PWS`; `0x3D388..3D392`)
15. `E7 1C` (`0x3D394..3D39E`)
16. `E9 01` (`0x3D3A0..3D3AA`)
17. **Temperature sensor path `0x3B510 → 0x3B470` (`0x3D3AC`):**
    - Sets `[0x00843C12] = 1` (initialized state).
    - Because `config[15] = 0x28` (`0x3B51C`), calls `0x3B470`:
    - Sends `41 00` (`TSE`: internal temp sensor, +0 °C).
    - Sends `40` (`TSC`: trigger temperature conversion).
    - Calls **`0x3B2B4` (Gate 2 — post-`0x40` `WAIT_BUSY`, ~20.07 s timeout, returns `void`)**.
    - Calls `0x3AB9C` / `0x3ACB8` to read 2 temperature bytes over soft-SPI.

### 3.3 Pixel Data, Refresh (`0x3DF4C`), and Deep Sleep (`0x3DE2C`)
- **Pixel data (`0x3C246`):** `10` (`DTM`), 30,000 bytes (2 bpp MSB-first: `00` black, `01` white, `10` yellow, `11` red).
- **Refresh (`0x3DF4C`):** Because `0x3C2D6() == 1` for profile 11 (`0x3DF52`), sends **`17 A5`** (`AUTO`: internal `PON → DRF → POF`, datasheet p. 33) — **not** `04` + `12 00` — sets `[0x00843C12] = 2`, delays, and checks `PA1` status bit (`config[10]` bit 2).
- **Deep sleep (`0x3DE2C`):**
  - If `[0x00843C12] == 1` (temp-only session, e.g. `0x39AB8`): sends `4D 78`, `B6 0F`, `0x3DDF0`, `02 00` (`POF`), `0x3B2B4`, delays `10 ms`, then sends **`07 A5`** (`DSLP`).
  - If `[0x00843C12] == 2` (after `17 A5` AUTO refresh): delays `2 s`, then sends **`07 A5`** (`DSLP`), followed by `0x3A5AA` (10 kΩ pull-up pin parking).

---

## 4. Chronological Comparison and Parameter Differences

| Stage / Command | Hanshow 420Q-N Profile 11 (`0x3D284`) | Good Display Normal (`EPD_init`) | Good Display Fast (`EPD_init_Fast`) | Significance |
|---|---|---|---|---|
| Power control | `PB5` LOW + 10 ms (`0x3A2E4`) | None (always powered) | None (always powered) | On `HSEL4Q_04_20M_33`, `VDDIO`/`VDD` are wired directly to `VBAT`. |
| Hardware RESET | `H 20 ms → L 200 ms → H 20 ms → L 200 ms → H 20 ms` | `20 ms → L 40 ms → H 50 ms` | `100 ms → L 50 ms → H 50 ms` | All exceed JD79668AA `>1.5 ms` minimum (p. 61). |
| Pre-SPI `BUSY_N` wait | **Yes** (`0x3B2B4`, 20.07 s timeout, slot `05`) | **No** | **Yes** (`lcd_chkstatus()`, unbounded) | Good Display fast and Hanshow both expect `BUSY_N == 1` immediately after RESET. |
| `4D` | `78` | `78` | `78` | Identical Jadard init key. |
| `AE` | `8F` | `CF` | — | Undocumented Jadard trim/panel register. |
| `B0` / `B4` / `BE` | — | `B0 13`, `BE FE` | `B4 D0` | Panel-specific Jadard undocumented trim. |
| `BD` | `80` | `07` | — | Undocumented Jadard trim. |
| `B6` | `0F` | — | `6F` | Undocumented Jadard trim. |
| `00` (`PSR`) | `07 29` (`UD=0` scan down) | `0F 29` (`UD=1` scan up) | `0F 29` (`UD=1` scan up) | Only `UD` (bit 3) differs; `FOPT=1, TS_AUTO=1, VC_LUTZ=1` identical. |
| `01` (`PWR`) | `07 00` (2 bytes) | — (relies on MTP/defaults) | `07 00` (2 bytes) | Both use 2-byte short form (`VDG/VDS/VSC` internal, ±20 V). |
| `03` (`POFS`) | `10 54 44` | — | `10 54 44` | Identical to Good Display fast. |
| `06` (`BTST`) | `0F 00 3F 0A 25 2D 18` | `0D 12 24 25 12 29 10` | `0F 0A 2F 25 22 2E 21` | **Panel/inductor-specific; preserve Hanshow values.** |
| `30` (`PLL`) | `08` | `08` | `08` | Identical (`Dyna=1`, 12.5 Hz base). |
| `50` (`CDI`) | `37` | `37` | `37` | Identical (white border, `DDX=1`). |
| `61` (`TRES`) | `01 90 01 2C` | `01 90 01 2C` | `01 90 01 2C` | Identical (400 × 300). |
| `65` (`GSST`) | `00 00 00 00` | — | — | Default `(0, 0)` start. |
| `E3` (`PWS`) | `22` | — | `22` | Identical to Good Display fast. |
| `E7` / `F0` | `E7 1C`, `F0 7D` | — | — | Hanshow / MTP (`0xF83 = 0x1C`) registers. |
| `E9` | `01` | `01` | `01` | Identical. |
| Temp read in init | `41 00` → `40` → `0x3B2B4` → read 2 B (before `PON`/`AUTO`) | None | `E0 02`, `E6 5A`, `A5 00` → `BUSY` (after `04 PON`) | Key structural difference; see Section 6. |
| Power ON / Refresh | `17 A5` (`AUTO`: `PON→DRF→POF`) | `04` (`PON`) in init; `12 00` (`DRF`) in update | `04` (`PON`) in init; `12 00` (`DRF`) in update | Both valid per JD79668AA pp. 26, 32–33. |
| Deep sleep | `07 A5` (with `02 00` if no `AUTO`) | `02 00` → `BUSY` → `07 A5` | `02 00` → `BUSY` → `07 A5` | Identical `07 A5` check code. |

---

## 5. Verified Factory `BUSY` / Timeout Call Graph

```text
Cold boot (0x25A8C..0x25AF4)
 └─ loads flash config -> 0x3B340(0x23) sets [0x00843C0E]=0x0B (profile 11), [0x00843C0F]=0x28

Cold-start table (0x39A04: 00 01 02 03 05 04 05 FF)
 ├─ 00: 0x3A232 (PB5 cfg)
 ├─ 01: 0x3A2E4 (PB5 LOW 10 ms)
 ├─ 02: 0x3A360 (Mode-1 HW-SPI + GPIO init)
 ├─ 03: 0x3A310 (Dual RESET on PD4)
 ├─ 05: 0x3B2B4 [GATE 1: post-RESET READY wait; void, 20.074 s timeout]
 ├─ 04: profile dispatch via 0x39BA8[11] = 0x0003D285 -> 0x3D284 (Profile 11 init)
 │       ├─ 4D, AE, BD, B6, 00, 01, 03
 │       ├─ 0x3C36C -> 06 0F 00 3F 0A 25 2D 18 (skips 0x92 OTP because [0x843C14]==3)
 │       ├─ 30, 0x3BDD2 (50 37), F0, 61, 65, E3, E7, E9
 │       └─ 0x3B510 -> 0x3B470 (41 00, 40)
 │              └─ 0x3B2B4 [GATE 2: post-TSC conversion wait; void, 20.074 s timeout]
 │              └─ 0x3AB9C / 0x3ACB8 (soft-SPI read 2 temp bytes)
 └─ 05: 0x3B2B4 [GATE 3: post-init READY wait]
```

**Verified timeout behavior of `0x3B2B4` (`hanshow_factory_complete_1MiB.bin:0x3B2B4..0x3B304`):**
- Checks `[0x00843C11] == 0xAA` (live value is `0x55`, so takes the `PA1 == 0` loop at `0x3B2E2`).
- Initial `0x3AB1E(100)` (`1.0 ms`), then loops up to `r5 = 0x00004E21` (`20,001`) iterations of `0x3AB1E(100)` + `0x3A1A4(2)` (`gpio_read(PA1)`).
- **Returns `void` (`tpop {r4, r5, pc}`):** there is **no error return code** and no abort. On timeout, the caller unconditionally continues to the next operation.
- **Live proof (Phase 7.1 completed trace on PCB #2, `stage = 0x5A`):**
  - Gate 1 (`0x3B2B4` after RESET): `tick_post - tick_pre = 321,179,824` ticks = **`20.0737 s`**; returned cleanly with `PA_IN = 0x01` (`PA1 = 0`).
  - Dynamic call to `0x0003D285` (`0x3D284`): `tick_end - tick_post = 321,206,200` ticks = **`20.0754 s`** (`~1.65 ms` SPI writes + `20.074 s` Gate 2 timeout inside `0x3B470`); returned cleanly with `PA_IN = 0x01` (`PA1 = 0`) and reached `stage = 0x5A`.
- *(Distinction from earlier runs: the 3-second PCB #1/#2 forced-profile runs (`A5 01 02 03 04 05`) and the first 5-second Phase 7.1 run (`stage = 05`) had simply not yet elapsed the 20.07 s timeout window; the 28-second+ Phase 7.1 run proved both gates time out and return rather than hanging permanently.)*

---

## 6. Datasheet-Supported Conclusions (`JD79668AA` v1.0.4)

### Explicitly established by the datasheet
1. **Primary power and `VDD_15V` regulation (pp. 9, 11, 13, 61, 66):**
   - `VDD` (pin 16), `VDDIO` (pin 15), and `VDDP` require `2.3–3.6 V` (typ `3.3 V`).
   - `VDD_15V` (pin 18) is the internal 1.5 V core LDO pin (`1.35 V min / 1.50 V typ / 1.65 V max`, p. 66), decoupled to GND by `C5 = 0.1 µF / 25 V` (p. 9).
   - **Figure 4 (`DSLP sequence`, p. 61)** explicitly shows `VDD_15` dropping to `VSS` in Deep Sleep (`0x07 A5`) and **rising back to 1.5 V immediately upon a hardware `RST_N` LOW (`> 1.5 ms`) → HIGH pulse**, before any SPI command is issued.
2. **Expected `BUSY_N` behavior (pp. 10, 12, 20, 26, 32, 33, 35, 59, 61):**
   - `BUSY_N` is a push-pull Type 1 digital output (`VOH ≥ VIO - 0.4 V`, `VOL ≤ 0.4 V`, pp. 12, 14, 66): `0` = busy, `1` = ready.
   - After `VDD`/`VDDIO` power-up and `RST_N` rising edge, `BUSY_N` drops briefly (during reset / MTP load / `TS_AUTO` if bit 3 of `R00H` byte 2 is `1`) and **must return to `1` (`≈ VDDIO`) before `PON` (`0x04`), `DRF` (`0x12`), `AUTO` (`0x17`), `TSC` (`0x40`), `POF` (`0x02`), or `DSLP` (`0x07`) are active** — every one of those commands carries the explicit restriction: *"This command only actives when BUSY_N = '1'."*
3. **SPI framing & read timing (pp. 15–16, 68–69):**
   - Pulsing `CSB` HIGH between command and parameter bytes (as both Good Display and Hanshow do) is explicitly permitted (`"CSB can be 'H' between parameter/command"`, p. 16).
   - `TSCYCW ≥ 100 ns` (10 MHz max write), `TSCYCR ≥ 250 ns` (4 MHz max read), `SDA` must be floated by the host during read data phase (and on TLSR8258, `PB6` input enable requires analog register `0xBD` bit 6).
4. **`R41H` (`TSE`) restriction vs. observed Hanshow practice (p. 36):**
   - The datasheet states for `R41H`: *"This command only actives after R04H(PON)"*.
   - However, Hanshow's `0x3C` library (`0x3D284 → 0x3B510 → 0x3B470`) issues `41 00` + `40` before `17 A5` (`AUTO`), and independent community testing on working `0x3C`-library tags (`gerard780/nebular-pro-qn-atc-oepl#7`) confirmed `41 00, 40, BUSY, read 2 B` returns `26 °C` on healthy hardware — **provided Gate 1 (`BUSY_N == 1` after `RST_N`) is already satisfied**.

### What remains inferred (not proven by datasheet alone)
- Whether a missing/open or shorted `C5` (`0.1 µF`) capacitor inside the `HS9118` SiP could hold `VDD_15V` at `0.70 V` (`3.34 V` `VBAT`) / `0.30 V` (`2.90 V` `VBAT`) rather than causing oscillation.
- Whether `PB5` inside `HS9118` gates an internal passive/ground return path (since `VDDIO`/`VDD` pins 15–16 are wired directly to `VBAT`).

---

## 7. Hypotheses Ranked by Evidence

| Rank | Hypothesis | Supporting Evidence | Remaining Uncertainty |
|---:|---|---|---|
| **1 (Strongest)** | **Electrical / controller startup failure preventing `VDD_15V` regulation (panel COG or board `VDD_15V` net/passives)** | `VDD_15V` (pin 18) is `0.70 V` @ `3.34 V` and `0.30 V` @ `2.90 V` (tracks `VBAT` instead of regulating to `1.35–1.65 V`); `BUSY_N` floats at `1.0–1.38 V` instead of driving `VOH ≥ VIO - 0.4 V` or `VOL ≤ 0.4 V`; both Gate 1 (post-RESET) and Gate 2 (post-`0x40`) time out at 20.07 s on live factory firmware; independent working `0x3C`-library tags wake `BUSY_N` HIGH with the exact same `PB5` + dual-RESET sequence. | Cannot yet separate defective `25 05 05` panel silicon from a fault on the `HS9118` board's `VDD_15V` decoupling / passive circuit without off-board testing. |
| **2 (Moderate)** | **Transient `VDD_15V` / `VBAT` startup brownout or brief `BUSY_N` pulse missed by DC multimeter & coarse checkpoints** | DC multimeter cannot capture millisecond-scale `VDD_15V` startup collapse, `GDR` switching bursts, or a brief `BUSY_N` HIGH pulse right after `RST_N` rising edge. | Testable immediately with high-rate SRAM `PA1` sampling (Section 8) or an oscilloscope. |
| **3 (Low / Ruled Out for Gate 1)** | **Firmware sequencing / profile / SPI-mode / `R41H`-before-`PON` mismatch** | Ruled out for Gate 1: `VDD_15V` must regulate and `BUSY_N` must assert HIGH after `RST_N` **before any SPI command is sent** (JD79668AA Fig. 4 p. 61; Good Display `EPD_init_Fast` line 67; Phase 7.1 proved live profile 11 `0x0003D285`, Mode 1, `BUSY` HIGH=READY, and exact 20.07 s timeout return). | Still worth verifying `BUSY_N` right after `0x04` (`PON`) once `VDD_15V` is healthy. |

---

## 8. Safe Instrumentation Design & BLE Diagnostic Firmware Implications

### 8.1 Minimal Reversible Factory SRAM Timeline (Phase 7.2 Proposal — Not Yet Flashed)
To test Hypothesis #2 (brief `BUSY_N` pulse or transient edge during/after `RST_N` missed by static checkpoints) without blind refreshes or modifying booster settings:
- **Buffer:** `0x0084E000..0x0084E1FF` (512 bytes; empirically verified unused by factory startup and retained across `-t 70` SWire activation on both PCB #1 and PCB #2).
- **Hook:** Same reversible 2-sector patch (`0x025AFC → 0x03F000`, preserving `orig_025000_backup.bin` and `orig_03F000_zeros.bin`).
- **Sampling plan (read-only on `PA1`, no `17 A5` / `12 00` refresh):**
  1. Record `0x843C00..1F` config + original WDT `[0x00800622]` (disable WDT only for bounded capture).
  2. Sample `PA_IN` (`0x00800580`) + 16 MHz `reg_system_tick` (`0x00800740`) into a ring/timeline at:
     - Before `PB5` LOW (`stage 01`)
     - After `PB5` LOW 10 ms (`stage 02`)
     - After `0x3A360` HW-SPI (`stage 03`)
     - Immediately after `0x3A310` dual RESET, then **every 1 ms for 200 ms** (packed 1 bit per ms = 25 bytes!) to catch any brief post-RESET `BUSY_N` pulse (`stage 04`).
     - During `0x3B2B4` (record `timeout_taken` flag: `1` if `tick_post - tick_pre >= 19.5 s` and `PA1 == 0`, else `0`; `stage 05`).
     - Before/after `0x3D284` (`stage 06`), plus a 2-byte temperature readback capture from `[0x00843Cxx]` (`stage 07`), then halt (`stage 5A`) without issuing refresh.

### 8.2 Implications for Custom BLE Diagnostic Firmware (`Firmware/src/epd_script.*`)
Per project rules, any diagnostic capability added to the BLE firmware must be script-accessible (with capability bit, backward compatibility, and host unit tests):
1. **PB6 (`SDA`) analog `IE` (`0xBD` bit 6) verification for soft-SPI readback (`0x09`):** Ensure `EPD_SCR_OP_SPI_READ` (`0x09`) explicitly enables and restores `PB6` input enable (`analog 0xBD` bit 6) when reading temperature (`0x40`) or revision (`0x70`) in software SPI mode, and records `PB6` `IE` state in `0x0D`/`0x4D` register telemetry.
2. **Non-fatal / bounded `WAIT_BUSY` option or periodic `PA1` edge capture:** Currently `EPD_SCR_OP_WAIT_BUSY` (`0x05`) aborts script execution on timeout (`0x1C`). A future optional script opcode (or flag bit gated by a new `0x4C` extended capability bit) that samples `PA1` edge transitions (`rising_count`, `falling_count`, `min/max` state) over a bounded window without aborting would allow testing Good Display's `EPD_init()` (no pre-SPI `BUSY` wait) vs `EPD_init_Fast()` (pre-SPI `BUSY` wait) purely over BLE without SWire patching.
3. **Preserve `0x17 A5` (`AUTO`) support:** Already expressible via existing `EPD_SCR_OP_SPI_CMD (0x17)` + `EPD_SCR_OP_SPI_DATA (0xA5)` once a healthy panel is present; no protocol break required.

---

## 9. Remaining Uncertainties and Next Actions

1. **Restore both PCBs to untouched factory flash** when not actively probing (PCB #2 already verified `True / True / True` on `0x025000`, `0x03F000`, `0x040000`) and **keep panels unpowered** between tests to avoid further DC-bias pixel-row drift.
2. **Optional zero-hardware test (Section 8.1):** Run the 1 ms × 200 ms post-RESET `PA1` timeline probe to confirm whether `BUSY_N` ever briefly pulses HIGH after `RST_N`.
3. **Decisive hardware isolation (highest priority):** Test one `AN0420A300-400BJ668-L04` panel off-board on a verified **3.3 V** 24-pin EPD breakout implementing the JD79668AA application circuit (`C5 = 0.1 µF` on pin 18 `VDD_15V`, `BS1 = GND`, `L1 = 47 µH`, `R1 = 2.2 Ω`, `Q1` NMOS, `D1–D3` Schottky). Do **not** connect 5 V logic directly and do **not** inject external 1.5 V into pin 18.
   - If `VDD_15V` regulates to `1.35–1.65 V` and `BUSY_N` goes HIGH off-board → fault is in the `HS9118` board's passive/power circuit.
   - If `VDD_15V` still fails to regulate off-board → panel/controller IC (`25 05 05` batch) is confirmed defective.
