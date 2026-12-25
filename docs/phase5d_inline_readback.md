# Phase 5D — unified EPD initialization + inline 3-wire readback

## Status

**Source and host-test assertions committed.** Target TC32 build, host-test execution and physical validation remain **unverified**. Do not treat this change as already flashed. The existing firmware image predates these source edits.

The Phase 5C script released GPIO ownership and floated PB5 before the separately issued `27` readback. The first combined 5C test returned `A7 00 00 02 00 00` after reacquiring pins and re-enabling PB5; that result cannot establish an actual panel response. Phase 5D moves the read inside the same physical script, before cleanup.

## Script bytecode

New instruction `09 05 RX_LEN DC HAS_CMD CMD FRAMING`:

| Byte | Meaning |
|---|---|
| `09` | `EPD_SCR_OP_SPI_READ` |
| `05` | Exactly five operands |
| `RX_LEN` | 1 through 8 receive bytes |
| `DC` | 0 = command, 1 = data during the read phase |
| `HAS_CMD` | 0 = bare receive; 1 = send CMD first |
| `CMD` | Command byte, ignored when `HAS_CMD=0` |
| `FRAMING` | 0 = continuous CS; 1 = split command/read CS; split requires `HAS_CMD=1` |

This opcode is forbidden inside an explicit `CS_BEGIN` / `CS_END`. The existing Phase 5A read helper releases PB6/SDA to input before clocking response bits, restores it to output afterward, and deasserts CS. Physical execution requires explicit arm as before; the script continues to own GPIO and PB5 throughout. The synchronous, bounded read is performed from the script processing loop, not the BLE ATT callback.

Two useful variants:

```text
01 01 41               CMD 41
02 01 00               DATA 00
09 05 02 01 01 40 01   CMD 40, split-CS read 2 bytes
```

or, to wait between command and read (if BUSY becomes reliable):

```text
01 01 40               CMD 40
05 03 01 FA 00         WAIT_BUSY HIGH, timeout 250 ms
09 05 02 01 00 00 00   bare read 2 bytes
```

**Only the first is currently included in the Phase 5D macro** because PA1 has remained LOW during hardware tests. It is not a byte-for-byte factory timing reproduction: the factory waits for BUSY after CMD 40.

## BLE result retrieval

A new BLE command `48 SCRIPT_ID` retrieves the most recent script read result without touching hardware. It returns:

```text
C8 SCRIPT_ID STATE MODE RX_LEN FLAGS [RX_BYTES]
```

FLAGS: bit0 = valid result; bit1 = simulated (dry run). Each begin/run clears previous read results. Aborts/timeouts/errors invalidate the mailbox. The mailbox is retained after successful END cleanup, until next begin/run/clear.

Examples for script ID 01:

- Dry run: `C8 01 05 00 02 03 00 00`. **Simulated zeros are not a temperature measurement.**
- Physical success: `C8 01 05 01 02 01 XX YY`, where `XX YY` are raw controller bits. **No conversion to Celsius is claimed.**
- No valid result: `C8 01 STATE MODE 00 00`.

Existing commands `40..47` and Phase 5A `27` are unchanged. `40` still reports 12 bytes, but capability flags at byte 11 increase from `0F` to **`1F`** when rebuilt. Rejection of unknown opcode `48` means older firmware is running.

## Full 420Q-M example (not an exact factory command timing trace)

The companion macro, generated with `make_phase5d.py`, uses the recovered 156-byte factory profile-11 init-only payload plus the three bytecode operations `CMD41`, `DATA00`, `SPI_READ CMD40`. It performs 48 instructions with a total of 169 script bytes and CRC16-CCITT `0x7099`. SPI accounting includes 53 transferred bytes (50 written plus CMD40 + 2 read bytes).

The resulting physical final status is expected to be:

```text
C5 01 05 01 A9 00 30 35 00 00 00
```

The result packet is then fetched with `48 01`.

The macro does not issue `CMD04` (power on), `CMD12` (display refresh), or send a framebuffer. Physical code still automatically floats PB5 and releases GPIO after END or on error/disconnect.

**Power state caution:** a valid script execution report confirms MCU operations only. If the panel remains electrically unresponsive, all-zero read values are still inconclusive.

## Safety and verification

- Preflight rejects physical read scripts if the HAL lacks input/output turnaround and SDA sample callbacks.
- Only a fully validated script may be armed and run physically.
- Dry-run performs no GPIO operations and marks simulated data explicitly.
- Read length is limited to 8 bytes; response at most 14 bytes.
- The existing 10 s global script timeout, abort and disconnect handlers remain active.
- Host-test assertions were added for validation, dry-run, physical read with PB5 LOW, and cleanup. **They need to be executed on a local compiler**.
- The generated XML macro cannot branch on error responses. Manually stop if `C0`, `C3`, `C4`, `C5`, or `C8` differs materially from expectations.

Build target from `Firmware/` with `.\\makeit.exe`; verify the resulting binary and flash using the established SWire recovery procedure.
