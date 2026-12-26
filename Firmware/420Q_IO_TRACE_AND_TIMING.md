# 420Q: MCU timing fix and script-readable GPIO trace

## Root cause confirmed from bundled Telink SDK

`Firmware/components/drivers/8258/timer.h` defines `sys_tick_per_us = 16`
and documents the system timer as **16 MHz constant**. The target MCU
runs the CPU at 24 MHz (`CLOCK_SYS_CLOCK_HZ`), but `clock_time()` reads
the independent 16 MHz `reg_system_tick`.

The old EPD HAL incorrectly used `CLOCK_SYS_CLOCK_HZ / 1000 = 24000`
for `ticks_per_ms`. This stretched script delays and timeouts by 1.5:
20 second BUSY timeout acted like 30 seconds, 45 second global timeout
acted like 67.5 seconds. Updated HAL to 16000 ticks/ms. Also corrected
the HW SPI 10 ms busy timeout, which previously behaved as ~15 ms.

The nRF Connect log (2026-12-26 19:28..19:29) reached PC 0x001F
(`WAIT_BUSY HIGH`) after 9 instructions and remained WAITING at ~25
seconds; this is consistent with the discovered 30 second effective wait.

## Read-only scripted digital GPIO sampling

Script opcode `0B 01 TAG` captures *digital* panel pin levels, timestamped
relative to the beginning of physical execution in milliseconds.
TAG=00..FB are available to scripts. Captures are limited to 16
entries (overflow flag provided); they survive completion, abort and
error until a new RUN, BEGIN or CLEAR.

Output byte `LEVELS`:

| Bit | Signal | Pin |
| --- | --- | --- |
| 0 | BUSY | PA1, input-only |
| 1 | RESET | PD4 |
| 2 | Power control | PB5 |
| 3 | CS | PD2 |
| 4 | D/C | PB7 |
| 5 | SDA | PB6 |
| 6 | SCK | PD7 |
| 7 | Dry-run simulated sample | Not physical |

Digital HIGH is **not** a voltage measurement. A physically floating PB5
may read HIGH or LOW; PA1 at ~1.3 V cannot be assessed quantitatively.
This code does not access PA7 (SWire), and never changes pin directions
when sampling. Dry run does not access GPIO at all.

Automatic samples are added when WAIT_BUSY starts (TAG FE), when it
becomes satisfied (TAG FC), on WAIT_BUSY timeout (TAG FF), or on global
timeout (TAG FD). These do not inject SPI clocks.

### BLE diagnostics (0x1F1F)

- `40`: CAPS. Byte 11 now includes bit `80` for scripted I/O trace.
- `4A SID START`: trace page; available during WAITING or afterward.
  Reply `CA SID TOTAL START COUNT OVERFLOW`, followed by up to 3
  records `TAG ELAPSED_MS_LO ELAPSED_MS_HI LEVELS`. Maximum 18 bytes.
  Read pages at START=0,3,6,9,12,15 as needed.
- `4B`: timer telemetry, read-only and available while running.
  Reply `CB SID STATE TICKS_PER_MS_LO HI RAW_TICK_0..3
  RUN_ELAPSED_MS_LO HI WAIT_ELAPSED_MS_LO HI` (13 bytes).
  Expect `TICKS_PER_MS = 80 3E` (little-endian 16000).
- `4C`: extended script capabilities (`CC 01 03`: bit 0 = factory SPI `0x0C`,
  bit 1 = register-level GPIO telemetry `0x0D` / `0x4D`).
- `4D SID INDEX`: versioned extended GPIO register snapshot (`CD`, 20 bytes),
  distinguishing `IN`, `OUT`, raw `OEN` (`0`=enabled), `IE` (analog `0xBD` for
  Port B), `FUNC` (`AS_GPIO`), 2-bit `MUX`, 2-bit analog `PULL`, and `SPI_MUX`.
  See `docs/phase6_gpio_reg_telemetry.md` and `tools/decode_gpio_reg_trace.py`.
- `45`: script status.
  BUSY timeout should report state 07, error 1C, and auto-release PB5.
- `46`: emergency abort of a currently executing script.

A sample script must use the existing BEGIN, APPEND, VALIDATE, ARM and
RUN protocol. `0B` is allowed only with CS deasserted; physical runs
containing explicit samples require a pin-reading HAL callback.

## Factory bring-up findings

Previous Ghidra reconstruction in `FACTORY_MODE1_INIT.md` and
`BUSY_READY_ANALYSIS.md` establishes:

- Factory Mode-1: PB5 output LOW, ~10 ms delay.
- Hardware-SPI/pins set up before the reset procedure and before the
  first BUSY poll (but **no SPI clocks** before first BUSY poll).
- RESET driven HIGH and held ~20 ms, LOW ~200 ms, HIGH ~20 ms, LOW
  ~200 ms, HIGH ~20 ms.
- With stock config bytes, PA1 HIGH means READY.
- Factory waits for PA1 HIGH up to approximately 20 seconds.
- Factory GPIO setup for PA1 is equivalent to our custom firmware.

Our prior 54-byte script omitted the first and final 20 ms HIGH reset
interval. Use the new 79-byte GPIO-trace script for a more faithful
GPIO/reset timing experiment. This is **not** complete profile-11 display
initialization, and does not include factory waveform data.

## Physical investigation checklist

Measure with a multimeter while the script executes (not merely after
cleanup): PB5 (must be near ground while driven LOW), PD4 (switches
HIGH/LOW with reset), PA1, and the panel's VDD_EPD supply. Record
voltages and test points; compare against logic trace. Do not directly
drive PA1, use unknown power pins, or touch PA7/SWire.

If PB5 and RESET are correct but panel VDD is absent, inspect the
power path/FPC. If VDD and RESET are correct but PA1 never asserts HIGH,
investigate controller supply/reset and FPC. Reading all-zero SPI is
not sufficient to establish a responding panel.

Script and timer code compile/test coverage should be checked by the
repository CI; a passing build does not constitute physical validation.
