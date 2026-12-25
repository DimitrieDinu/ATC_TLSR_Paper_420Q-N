# Phase 5B — Hanshow 420Q-M PB5 EPD Power Control

## Status

Software-only implementation. Neither the TC32 firmware build nor the host-side
C unit tests could be executed in this agent session due to a stale shell
working directory (`ATC_TLSR_Paper` not found). Rebuild with `Firmware/makeit.exe`
and run the host unit tests locally before flashing hardware.

---

## 1. Background and Pin Ownership

Investigation 7 established on the factory 420Q-M image
(`firmware/hanshow_factory_complete_1MiB.bin`):

- The factory EPD power-enable GPIO is **`GPIO_PB5`** (`0x120`), **not** `PC5`.
- Factory cold-start (`0x3A232` / `0x3A2E4`) configures `PB5` as a floating
  output and drives it **LOW** (~10 ms delay) before SPI initialization and
  `PD4` hardware reset.
- Stock `BUSY` (`PA1`) is active-low: `0` = busy or unpowered, `1` = ready.
- Hardware testing confirmed that pulsing `PD4` RESET without configuring `PB5`
  leaves `PA1` LOW (`A3 00`).

### Existing PB5 usage audit

- **Active diagnostic firmware** (`main.c`, `app.c`, `ble.c`, `app_att.c`,
  `led.c`, `gpio_diag.c`, `epd_diag.c`, `epd_script.c`): **no conflict**.
  None of these modules configure, read, or drive `GPIO_PB5`.
- **Unused legacy code** (`main.h` defines `#define EPD_CLK GPIO_PB5` for
  legacy Stellar MN@ E31H drivers in `epd_spi.c` / `epd.c`): compiled by
  `project.mk` but never called in the BLE diagnostic build.

`PC5`, `PA7` (SWire / Blue LED), `PB4`/`PD3` (status LEDs), and NFC pins remain
completely untouched.

---

## 2. BLE Protocol (`0x28` / `0xA8`)

Characteristic: GATT RxTx UUID `00001f1f-0000-1000-8000-00805f9b34fb`
(service `00001f10-0000-1000-8000-00805f9b34fb`), WRITE + NOTIFY.

### Request

```text
28 OP
```

Exact length: **2 bytes**.

| `OP` | Name | Behavior |
|---|---|---|
| `00` | `EPD_DIAG_PB5_OP_FLOAT` | Disable `PB5` output driver and configure as floating GPIO input (high-Z). Requires acquired diagnostic context. |
| `01` | `EPD_DIAG_PB5_OP_DRIVE_LOW` | Preload `PB5` output latch LOW and enable output driver, matching factory EPD power-on behavior. Requires acquired diagnostic context. |
| `02` | `EPD_DIAG_PB5_OP_QUERY` | Report diagnostic driver's tracked `PB5` state without modifying the GPIO. Permitted whether acquired or not. |

> **Intentional omission:** Driving `PB5` HIGH as an output is **not**
> implemented in Phase 5B. Factory power-off polarity (`0x3A290`) and PCB
> power-switch pull-up/gate behavior must be verified first.

### Response (success)

```text
A8 STATUS STATE
```

Length: **3 bytes**.

| Field | Value | Meaning |
|---|---|---|
| `STATUS` | `00` | Success (`EPD_DIAG_OK`) |
| `STATE` | `00` | Floating / released by diagnostics (`EPD_DIAG_PB5_STATE_FLOATING`) |
| `STATE` | `01` | Driven LOW by diagnostics (`EPD_DIAG_PB5_STATE_DRIVEN_LOW`) |
| `STATE` | `02` | Not acquired / unknown (`EPD_DIAG_PB5_STATE_UNKNOWN`) |

**Important:** `STATE` reflects the **diagnostic driver's software state only**,
not a measured voltage or electrical verification of the EPD power rail.

### Error Responses

All errors use the existing `FF ERROR_CODE` format:

| Error | Code | Cause |
|---|---|---|
| `EPD_DIAG_ERR_INVALID_LEN` | `0x01` | Request length != 2 bytes |
| `EPD_DIAG_ERR_FORBIDDEN` | `0x03` | HAL `PB5` callback unavailable |
| `EPD_DIAG_ERR_INVALID_PARAM` | `0x04` | `OP` not in `{0x00, 0x01, 0x02}` |
| `EPD_DIAG_ERR_NOT_ACQ` | `0x07` | `OP` `00` or `01` issued while diagnostic GPIO context is not acquired |
| `EPD_DIAG_ERR_TX_BUSY` | `0x0A` | `OP` `00` or `01` issued while a Phase 2 SPI queue job or Phase 3 transaction (physical or dry-run) is active |
| `EPD_SCR_ERR_BUSY` | `0x16` | `OP` `00` or `01` issued while a Phase 4 script owns the execution resource |

---

## 3. GPIO Lifecycle and Cleanup Semantics

1. **Boot & BLE connection (`epd_diag_init()` / `ble_connect_callback()`):**
   `PB5` is **never** configured or driven. `pb5_state` initializes to
   `02` (`UNKNOWN`).
2. **Acquire (`21`):**
   `telink_epd_acquire_pins_safe()` configures only `CS`, `RESET`, `CLK`,
   `MOSI`, `D/C`, and `BUSY`. It does **not** touch `PB5`. `28 02` returns
   `A8 00 02` until `28 01` or `28 00` is explicitly sent.
3. **Drive LOW (`28 01`):**
   `telink_epd_set_pb5_output_low()` writes output latch `0` **before**
   enabling the output driver (`gpio_write(PB5, 0)` → `AS_GPIO` →
   `PM_PIN_UP_DOWN_FLOAT` → `input_en(1)` → `output_en(1)`), preventing any
   transient HIGH glitch.
4. **Release PB5 (`28 00`):**
   `telink_epd_set_pb5_floating()` disables the output driver **first**
   (`output_en(0)` → `gpio_write(PB5, 0)` → `AS_GPIO` →
   `PM_PIN_UP_DOWN_FLOAT` → `input_en(1)`). `PB5` is never driven HIGH.
5. **Diagnostic release (`25`), Phase 3 abort/timeout, or BLE disconnect (`epd_diag_on_disconnect()`):**
   - SPI/control pins (`CS`, `CLK`, `MOSI`, `D/C`, `RESET`) are floated first
     via `release_pins_safe()` to avoid back-powering the panel through logic
     inputs.
   - If `pb5_state == 01` (`DRIVEN_LOW`), `set_pb5_floating()` is invoked to
     return `PB5` to floating high-Z (never driven HIGH).
   - `pb5_state` resets to `02` (`UNKNOWN`).
   - If `28 01` was never called during the session, `PB5` is not touched on
     release or disconnect.

---

## 4. Known Electrical Uncertainties & Interpretation Limits

- **Float vs. drive-HIGH power-off:** Returning `PB5` to floating input assumes
  an external pull-up (e.g. gate resistor on a P-channel MOSFET) turns the power
  switch off. If the board lacks a pull-up or has slow gate discharge, the rail
  may remain partially energized until explicitly driven HIGH or discharged.
- **No direct rail sensing:** `A8 00 01` confirms only that `PB5` was driven
  LOW by the MCU; it does not prove `VDD_EPD` rose to nominal voltage.
- **Interpreting `BUSY` (`23`):**
  - Observing `A3 01` after `28 01` + `PD4` reset supports controller power-up
    and readiness, but does **not** independently prove SPI communication.
  - A persistent `A3 00` does **not** prove `PB5` is electrically disconnected
    (the panel could still be busy, held in reset, have inverted polarity on a
    different revision, or need additional settling time).
- **Inrush / brownout:** Driving `PB5` LOW powers the EPD rail. If battery
  voltage is low, power-switch inrush could dip `VDD` and reset the MCU; test
  with a healthy supply/battery.

---

## 5. Build and Test Commands

### Host-side unit tests (run from repository root)

```powershell
gcc -Wall -Wextra -Werror -DEPD_DIAG_HOST_TEST tests/test_epd_diag.c Firmware/src/epd_diag.c -o test_epd_diag.exe && .\test_epd_diag.exe
gcc -Wall -Wextra -Werror -DEPD_DIAG_HOST_TEST -DEPD_SCRIPT_HOST_TEST tests/test_epd_script.c Firmware/src/epd_script.c Firmware/src/epd_diag.c -o test_epd_script.exe && .\test_epd_script.exe
```

### Target firmware build (run from `Firmware/`)

```powershell
cd Firmware
.\makeit.exe
```

Verify that `ATC_Paper.bin` is freshly generated with zero compiler/linker
errors and fits within the application flash region.

---

## 6. Manual Test Sequence (nRF Connect)

Import `docs/nrf_macro_phase5b_pb5_power.xml` in nRF Connect for Mobile
(Android), or send the following hex commands manually to characteristic
`00001f1f-0000-1000-8000-00805f9b34fb` (notifications enabled):

```text
01       # Ping -> expect 81 50 4F 4E 47
21       # Acquire GPIO -> expect A1 01 00
23       # Read BUSY before PB5 power-on -> record baseline (expect A3 00)
28 01    # Drive PB5 LOW -> expect A8 00 01
         # Wait 100 ms
23       # Read BUSY after power-on -> record A3 00 or A3 01
24 00    # PD4 RESET LOW -> expect A4 00 00
         # Wait 50 ms
24 01    # PD4 RESET HIGH -> expect A4 01 00
         # Wait 50 ms
23       # Read BUSY (1st post-reset check) -> record A3 xx
         # Wait 100 ms
23       # Read BUSY (2nd post-reset check) -> record A3 xx
28 00    # Float PB5 -> expect A8 00 00
25       # Release diagnostics -> expect A5 00 00
```
