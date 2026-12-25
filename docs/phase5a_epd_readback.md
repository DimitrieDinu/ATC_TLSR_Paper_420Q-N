# Phase 5A — EPD SPI readback (safety follow-up)

## Status

Software-only implementation. The MCU firmware must be rebuilt and host tests rerun locally;
neither an electrical capture nor a physical panel read has been performed by this update.

## BLE protocol

Diagnostic GATT RxTx characteristic UUID `00001f1f-0000-1000-8000-00805f9b34fb`
(with responses on the existing notification characteristic).

```text
27 RX_LEN [DC [MODE [CMD_BYTE [CS_FRAMING]]]]
```

- `RX_LEN`: 1–8.
- `DC`: 0 command, 1 data (default 1).
- `MODE`: 0 physical (default), 1 dry run.
- `CMD_BYTE`: optional command written at DC=0 before reading.
- `CS_FRAMING`: optional; 0 continuous CS (default, backward compatible);
  1 split CS between command and read (requires CMD_BYTE).
- Success: `A7 00 MODE RX_LEN BYTE...`
- Error: `FF ERROR_CODE`; no partial read bytes are returned.

Examples (hexadecimal):

```text
20                         # capability query
21                         # acquire EPD GPIO ownership
27 01 01 01 40 01          # DRY RUN: split-CS command 0x40 + 1-byte read
27 01 01 00 40 01          # PHYSICAL: split-CS command 0x40 + 1-byte read
27 01 01 00 40 00          # PHYSICAL: continuous-CS alternative
25                         # release ownership
```

**Important:** these are transport examples, not a complete temperature-read
procedure. Real CMD 0x40 data can require CMD 0x41 and BUSY sequencing first.
An arbitrary bare read or read of an uninitialized panel can return misleading
values. No factory refresh should be inferred from these commands alone.

## CS/D-C/SDA lifecycle

The firmware now supports two explicit command-to-read CS frames. For
`CS_FRAMING=1`, it asserts CS for the command, deasserts it, switches SDA
to input, then asserts CS for the read. For `CS_FRAMING=0`, CS stays
asserted between the command and read. The default retains compatibility with
existing Phase 5A clients.

For both variants, on read completion or detected read failure:
1. Leave CLK low.
2. Deassert CS while SDA/PB6 is still configured as **input**.
3. Return D/C to low (idle).
4. Restore PB6 to output, preloading the output latch low.

This order prevents driving SDA while the controller is still selected.
No RESET toggles or power changes are done by readback.

The factory read-helper reconstruction in Investigation 6 shows D/C and CS
restoration around readback, but does not prove that **every** command/read
sequence uses one universal CS frame; the explicit option permits experiments
without changing firmware.

## Timing / readiness

Readback is synchronous inside the BLE command handler, but is constrained to
eight bytes and software SPI half-bit timing 2–50 microseconds. The intentional
software-delay component is at most approximately 6.4 milliseconds for 8
read bytes at 50 microseconds/half-bit, plus command overhead, GPIO operations,
interrupts, and BLE scheduling. **This is not a measured total blocking bound.**
Do not repeatedly issue reads at high frequency until timing has been checked
on hardware. To make longer or BUSY-gated transactions nonblocking, schedule
them from the main loop in a later phase.

The primitive does not poll BUSY. Query existing BUSY diagnostics and sequence
controller-specific commands only after the actual expected BUSY polarity and
timing are known.

## Tests and verification

`tests/test_epd_diag.c` exercises valid reads, invalid request lengths and
parameters, ownership conflicts, dry-run isolation, continuous-CS mode,
split-CS mode, and cleanup after an injected read failure.

Run the repository's existing host test command and firmware build on the
target development machine. Review and inspect the resulting binary size before
flashing. The GitHub edits alone do **not** prove successful compilation,
real GPIO timing, or panel-level communication.
