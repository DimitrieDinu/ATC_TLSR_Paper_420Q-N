# Phase 5C — PB5 control inside EPD scripts

## Status

Source implementation and host tests are committed; **target build, host-test execution, and hardware validation have not been performed by this change**. Do not flash before locally building and reviewing the generated binary. No factory profile has been uploaded or run.

## Why this change is necessary

Phase 5B's standalone `28 01` command requires manual diagnostic GPIO acquisition. Phase 4 physical scripts refuse to start while that acquisition owns the SPI pins; releasing diagnostic ownership floats PB5. Phase 5C therefore adds **opt-in PB5 control within the existing physical script**. Physical scripts acquire and release GPIO themselves, and now the shared diagnostic release path also floats PB5.

## New bytecode instruction

```text
08 01 01   SET_PB5: drive LOW (factory-observed enable operation)
08 01 00   SET_PB5: floating input (high impedance)
```

This changes **only** the script interpreter bytecode; the BLE script command protocol (`40`..`47`) and Phase 5B manual PB5 command (`28`) remain unchanged.

- The validator requires an exact one-byte operand of `00` or `01` and forbids PB5 changes within `CS_BEGIN`..`CS_END`.
- Physical execution requires a previously validated script, explicit physical arm (`44 SID 02`) and physical run (`44 SID 01`).
- Before any physical script begins, required PB5 HAL callbacks are checked. Scripts without PB5 instructions remain compatible with older mock HALs.
- Dry-run (`44 SID 00`) updates only the simulated `dry_pb5` state; it never touches physical PB5.
- PB5 is **not** changed automatically at boot, connection, script validation, or physical script start.
- Physical script completion, abort, timeout, and BLE disconnect now route through `epd_diag_force_release_with_hal()`: deassert CS, release SPI/control pins, then float PB5 if script left it driven LOW.
- The previous `WAIT_BUSY` instruction (`05 03 LEVEL TIMEOUT_LO TIMEOUT_HI`) is already optional. For the stock profile, GPIO PA1 HIGH (`LEVEL=01`) is the expected ready state; a stuck LOW will cause a timeout if the script waits for HIGH.

**Warning:** A completed physical script releases PB5. Do not assume the controller remains enabled while performing independent BLE commands afterward. If you need electrical observations while enabled, use the existing standalone Phase 5B `21` / `28 01` / `23` / `28 00` / `25` commands, or include an optional BUSY wait in the script and inspect its terminal status.

## Minimal bytecode example — *not* full factory init

```text
08 01 01           # PB5 LOW
03 02 0A 00        # delay 10 ms
04 01 00           # RESET LOW
03 02 46 00        # delay 70 ms
04 01 01           # RESET HIGH
03 02 14 00        # delay 20 ms
01 01 41           # command 0x41 (illustrative only)
02 01 00           # data 0x00
FF 00              # END: automatic GPIO/PB5 release
```

This example demonstrates framing only. It is **not a verified 420Q startup script**. The factory 400x300 profile-11 register sequence and full startup order need an independent comparison against Investigation 5/7 before a physical run. Do **not** add CMD 0x04, CMD 0x12, framebuffer data, or display high-voltage tests just to see whether it reacts.

## Limits and safety

- 512 script bytes, 64 instructions; max 16 SPI bytes per instruction; max four SPI bytes per main-loop iteration.
- Per-delay and per-BUSY wait limits: 2000 ms; global physical script timeout 10 s.
- PB5 is driven LOW or floated only; never driven HIGH.
- Host tests cover validation, dry-run isolation, physical execution, cleanup after completion, BUSY timeout and disconnect, callback preflight, and legacy behavior.
- Tests must be **executed** locally before claiming a pass; committed assertions alone do not prove a successful build or hardware readiness.

## Local validation

From the repository root, when a native host C compiler is available:

```powershell
gcc -std=c99 -Wall -Wextra -DEPD_DIAG_HOST_TEST -DEPD_SCRIPT_HOST_TEST tests/test_epd_script.c Firmware/src/epd_script.c Firmware/src/epd_diag.c -o tests/epd_script_test.exe
.\\tests\\epd_script_test.exe
```

Build target firmware from `Firmware`:

```powershell
.\\makeit.exe
```

**Do not use the GitHub-committed `ATC_Paper.bin` as evidence that the new Phase 5C code is already built.** It predates the new source edits until locally rebuilt.
