# 420Q hardware SPI probe / panel I/O interface

Experimental, **not physically validated**. Added as a separate opt-in
path on top of the working BLE diagnostic firmware. No waveforms included.
Based on 420Q factory driver and the architectural separation in Gerard780's
Nebular Pro Q-N research, not its panel-specific command or waveform content.

## Safety and compatibility

- No changes to existing 0x20..0x28 or 0x30..0x36 commands.
- No SPI hardware initialized on boot or merely upon acquiring GPIOs.
- PB5 is **never driven HIGH**. Power remains explicitly managed by 0x28.
- PA1 BUSY input-only, PA7 SWire untouched.
- Hardware probe temporarily remuxes PB6 + PD7 to HW SPI, immediately
  reclaims PB7 as GPIO D/C, and restores SW GPIO mode after every probe.
- SPI busy polling has a bounded 10ms timeout; CS deasserts on failure.
- Run a software SPI test before and after each hardware probe.
- This is a diagnostic backend; not yet the standard screen refresh path.

## BLE command 0x29

Notifications as before on characteristic 0x1F1F. Requires prior **21**
acquire for physical transfers.

| Request hex | Action | Response |
| --- | --- | --- |
| `29 00` | Query availability | `A9 00 01` if enabled |
| `29 01 00 01 41` | HW SPI, D/C=0, send command 0x41 | `A9 00 01` on success |
| `29 01 01 01 00` | HW SPI, D/C=1, send data 0x00 | `A9 00 01` |
| `29 02 40 02 01` | HW SPI, command 0x40, read 2 bytes, separate CS pulse | `A9 STATUS 02 BYTE BYTE` |

Readback framing mirrors the factory split command/read helper; a single
command + multiple bytes is an experiment, not necessarily the factory's
two independent one-byte reads. `29 02 40 01 01` reads one byte.

Normal cleanup: `28 00`, then `25`. Avoid using the hardware backend while
any software-SPI queue or staged transaction is active.

The optional pure data-type `epd_panel_io_t` exists for future
panel state machines. No 437Q reset timings, 535-byte waveforms or geometry
are assumed. Full transfer scheduling will be a subsequent integration step.

## Verification

Run the repository's existing host tests and TC32 target build. CI on the PR
must pass before flashing. This commit itself has **no physical validation**.
