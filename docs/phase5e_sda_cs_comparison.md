# Phase 5E — SDA/CS readback A/B and visible read indication

## Source status

Phase 5E is **committed to `hanshow-420q-ble`**. Host tests were added but have **not been executed**, and the TC32 target binary has **not been built or flashed** from this environment. Stop if your local build fails; do not flash an old Phase 5D binary.

## Motivating measurement

The Phase 5D unified physical script completed (`C5 01 05 01 A9 00 30 35 00 00 00`), yet temperature read returned `C8 01 05 01 02 01 00 00`. PB5 was held asserted through the read. The panel might be returning zeros, or SDA might be electrically idle/held LOW, or CS/data turnaround timing might be incompatible.

**No exact factory edge-timing match is claimed.** Factory `0x3B470/0x3ACB8` and MCU hardware-SPI read helper `0x33DAC` are not yet fully recovered from the original code. Earlier analysis establishes the `CMD41/DATA00/CMD40` workflow, but the factory waits for BUSY, which our PA1 diagnostics still report LOW. Both Phase 5E variants omit the BUSY wait.

## New C9 read observation packet

`49 SCRIPT_ID` reads an observation mailbox; no GPIO operations occur on query.

```text
C9 SID STATE MODE VALID FRAMING SDA_PRE SDA_POST ONES TRANSITIONS
```

- `VALID=1`: a successful *physical* inline read captured the metadata. `VALID=0`: no physical observation; SDA_PRE/SDA_POST = `FF`.
- `FRAMING`: 0 = command and read under one CS assertion; 1 = CS HIGH between command and read. Meaningful only if `VALID=1`.
- `SDA_PRE`, `SDA_POST`: sampled on PB6 while configured input at CLK LOW, immediately before/after the programmed read clocks, CS asserted.
- `ONES`: number of HIGH samples among the 8×RX_LEN clocked bits. 2 bytes => 0..16.
- `TRANSITIONS`: number of changes between consecutive clocked samples (not including the two extra idle samples).

Both idle samples are extra **GPIO reads**, not extra clock edges or a new SPI transaction. A result of `00 00`, `ONES=0`, `TRANSITIONS=0` is consistent with SDA held LOW but does not establish whether the panel was intentionally driving it.

The original `48 SID` read-result packet is unchanged; `49` is supplemental.

After build/flash, `40` capability flag byte at the end must be **`3F`** (was `1F` in 5D). A blank or error response to `49` is not a successful 5E test.

## Physical A/B macros

Generated from the exact profile-11 init bytecode used in Phase 5D. Each script is 169 bytes, 48 instructions, 53 SPI accounted bytes including read.

| Variant | File | Read opcode tail | CRC16 |
|---|---|---|---|
| A: split CS | `phase5e_split_cs_full.xml` | `09 05 02 01 01 40 01` | `7099` |
| B: continuous CS | `phase5e_continuous_cs_full.xml` | `09 05 02 01 01 40 00` | `47A9` |

Both scripts send PB5 LOW, RESET pulses, the 16 factory profile-11 register commands, then `CMD41`, `DATA00`, and `CMD40` with 2-byte read under one GPIO ownership session. Both omit `CMD04` and `CMD12`.

Both macros CLEAR and create script ID 01; perform validate, dry-run, physical arm/run, `45` status, `48` raw read, and **`49` observations**, then query PB5/BUSY after cleanup. They are separate runs (reinitialization is identical), not a single-session multi-read comparison. Do not rely on an nRF macro to branch on error responses: it cannot. Stop manually if an expected response fails.

Expected physical final status: `C5 01 05 01 A9 00 30 35 00 00 00`.

## LED indication

The physical script still reports the active pattern during its processing. An inline read runs synchronously and can finish before the LED task obtains another timeslice. After a successful physical inline-read script, the read-completion event keeps the green LED ON and the red LED blinking at 100ms half-period for 800ms **after PB5 and GPIO cleanup**. Earlier plain-script completion still uses its prior 500ms solid-both completion indication. Blue/SWire PA7 stays untouched.

## Testing

Regression checks were added to `tests/test_epd_script.c` (physical/dry observations and readback, SDA samples during PB5 LOW), and `tests/test_led.c` (read-completion pattern). Execute the repository's host test build locally and then compile the target with `Firmware/makeit.exe`. No local test result is claimed.

Potential next steps if both variants read `00 00` and C9 reports all LOW: use controlled SDA pull tests or a logic analyzer to distinguish high-impedance/short from protocol faults. Inspect factory `0x3ACB8` and `0x33DAC` before changing clock-edge sampling or extra turnaround clocks. **Never change multiple protocol variables in a single A/B test.**
