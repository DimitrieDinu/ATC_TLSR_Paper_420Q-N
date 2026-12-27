# 420Q factory-style scripted power-up and hardware SPI probe

**Historical probe (superseded for power/reset timing diagnostics):** This 54-byte
script omitted the factory's initial and final 20 ms RESET-HIGH intervals.
Its old firmware also used an incorrect 24,000 ticks/ms assumption for the
fixed 16 MHz TLSR8258 system timer. See
[`420Q_IO_TRACE_AND_TIMING.md`](420Q_IO_TRACE_AND_TIMING.md) and use the
new script-controlled GPIO trace before interpreting BUSY behavior.

This is **a ready-to-upload, 54-byte EPD diagnostic script**, not a full
waveform-backed refresh. It reproduces the *known* factory power/reset/READY
portion on-device, then performs the temperature-register SPI exchange.
Full factory **profile 11 initialization command bytes are not included**
because they have not been independently verified here; do not confuse this
probe with complete panel initialization.

**Safety**: PB5 is always LOW or floating, never driven HIGH; BUSY remains input;
all normal completion, abort and BUSY timeout paths return GPIO ownership and
float PB5. The script stops before SPI if BUSY does not become HIGH.

## Bytecode changes (compatible with existing scripts)

`0A 01 00` selects the original software SPI (default for *every* new run).
`0A 01 01` selects hardware SPI using the existing one-shot frame backend.

Hardware SPI owns CS for each individual SPI_CMD/SPI_DATA instruction.
Explicit `CS_BEGIN/CS_END` is supported **only in software SPI mode** and is
rejected by validation in hardware mode. Hardware SPI reads must include a
command and request D/C=data. In hardware mode, byte reads use the existing
TC32 shared-PB6 peripheral backend and do not provide software-GPIO read
observation metrics; `C9` reports observation unavailable.

Script capability `C0` byte 11 includes `0x40` when backend selection exists.
`C5` status flags byte 10 includes `0x10` when HW SPI is selected.
Older scripts continue using software SPI by default.

The maximum WAIT_BUSY is now 25,000ms; the script global timeout is 45,000ms.
All waits yield to the normal firmware loop: BLE remains serviced, but their
scheduler resolution is not an oscilloscope-accurate reset pulse generator.
No power-up, reset pulse or hardware SPI initialization happens during boot.

## Script steps

1. PB5 LOW; wait 10ms.
2. RESET LOW 200ms, HIGH 20ms, LOW 200ms, HIGH.
3. WAIT_BUSY HIGH, timeout 20,000ms. Failure aborts and releases pins.
4. Select hardware SPI.
5. Send CMD `41`, DATA `00`, then CMD `40` and read 2 bytes with split CS.
6. END; GPIO release and PB5 float.

## Encoded script (54 bytes)

```text
08 01 01 03 02 0A 00 04 01 00 03 02 C8 00 04
01 01 03 02 14 00 04 01 00 03 02 C8 00 04 01
01 05 03 01 20 4E 0A 01 01 01 01 41 02 01 00
09 05 02 01 01 40 01 FF 00
```

CRC16-CCITT (poly 1021, init FFFF) = `6E34`, transmitted little-endian.

## nRF Connect writes to diagnostic characteristic 0x1F1F

Enable notifications. Send `40` to check `C0` capability flag `0x40`.
No need to send `21` manually: the physical script run acquires pins itself.

```text
41 36 00 34 6E
```

The response `C1 SID ...` returns the assigned **SID**. The following
examples assume SID=01. Replace the second byte with the actual SID from
your response. Do not rely on SID=01 unless it really is.

```text
42 01 00 00 0F 08 01 01 03 02 0A 00 04 01 00 03 02 C8 00 04
42 01 0F 00 0F 01 01 03 02 14 00 04 01 00 03 02 C8 00 04 01
42 01 1E 00 0F 01 05 03 01 20 4E 0A 01 01 01 01 41 02 01 00
42 01 2D 00 09 09 05 02 01 01 40 01 FF 00
43 01
44 01 00
```

The `44 01 00` command dry-runs; because BUSY HIGH is not simulated,
it may report a BUSY timeout in dry-run. Revalidate afterward with `43 01`.

Physical execution requires explicit, short-lived arming:

```text
44 01 02     # arm physical
44 01 01     # execute physical (within 10 seconds of arm)
45           # status; poll until completed or error
48 01        # read result mailbox (only available if SPI stage was reached)
49 01        # read software-GPIO observations (not available for HW SPI)
```

A failing BUSY wait reports `C5` state ERROR (07), `last_err=1C`,
and NO SPI traffic is attempted. For emergency stop use `46` during execution.

If BUSY reaches HIGH, this probe sends the temperature exchange. A returned
SPI success status alone does **not** prove the panel produced meaningful data.

## Next steps

To run full profile-11 initialization, insert *verified* 420Q command/data
instructions between the WAIT_BUSY and temperature-read steps. Preserve the
512-byte/64-instruction bounds, re-encode total length and CRC16, and test
validation/dry-run first. Do not transplant 437Q waveforms or command bytes.

This firmware's binary and host tests cover scripted access. Physical
hardware behavior is not yet validated.

## Factory Mode-1 pre-RESET peripheral setup test (26 December 2026)

New script opcode `0C 01 01` performs the **factory slot 02**
bus initialization *before RESET*, leaving the peripheral enabled:
SPI mode 0, divider 2, pin group B6B7D2D7, shared PB6 input/output,
PB7 reclaimed as D/C GPIO, CS=HIGH, PD4=HIGH with 10 kΩ internal
pull-up, PA1 configured as floating input. `0C 01 00` explicitly
releases the persistent SPI peripheral; end, abort, disconnect and
BUSY timeout also release it automatically **before** floating pins.

`4C` is a read-only extended-capabilities query: expect
`CC 01 01`, where the final bit 0 indicates script opcode 0x0C.
The original `40` capability byte is fully occupied; it is not
overloaded or changed. Existing scripts remain backward compatible.

The additional opcode is optional in scripts: no panel startup, SPI
initialization, PB5 change or reset occurs at boot. Only an armed
physical script may execute it. A dry-run never calls the hardware.

The next test script runs stock steps `00 → 01 → 02 → 03 → 05`:
power PB5 LOW; delay 10 ms; factory SPI init/pull-up; reset HIGH
20 ms, LOW 200 ms, HIGH 20 ms, LOW 200 ms, HIGH 20 ms; then wait
for PA1 HIGH up to 20 seconds, collecting script GPIO samples.
It intentionally **does not run the profile-11 register initialization**
because we are isolating the first READY gate. The factory itself
uses a *soft* BUSY timeout and proceeds; the diagnostic script safely
aborts if BUSY is still LOW. This is not a literal replay of factory
boot's general GPIO setup, because the diagnostic engine first acquires
and preloads its GPIO pins.

Use `Hanshow420Q_Factory_Mode1_PowerOn.xml` with a freshly flashed
firmware containing `0x0C`. Do not run that macro on the previous
firmware: `C3` validation will reject unknown opcode 0x0C.

