# Hanshow 420Q-N BLE Diagnostic Protocol (Phase 1 GPIO + Phase 2 Software SPI)

BLE transport:
- **Device name:** `420Q_XXXXXX`
- **Service UUID:** `0x1F10`
- **Characteristic UUID:** `0x1F1F` (`WRITE` + `NOTIFY`)
- Enable notifications (CCCD bit 0) before sending commands.
- Single pending 20-byte response buffer (`diag_response[20]`). Writes received while a response is still waiting to be notified are ignored (backpressure). Asynchronous SPI completion **never** overwrites `diag_response`.

## Verified Hardware Pinout (420Q-N)

| ID | Name  | GPIO | Access       |
|---:|-------|------|--------------|
| 0  | CLK   | PD7  | Input/Output |
| 1  | MOSI  | PB6  | Input/Output |
| 2  | DC    | PB7  | Input/Output |
| 3  | RESET | PD4  | Input/Output |
| 4  | BUSY  | PA1  | Input only   |
| 5  | CS    | PD2  | Input/Output |

> **Hardware SPI warning:** Telink SDK hardware SPI group `B6B7D2D7` routes an output onto `PB7`, which conflicts with `D/C` on this board. Phase 2 uses **software SPI Mode 0, MSB-first** with a conservative half-bit delay (`5 µs`).

Excluded pins (never exposed or driven): `PA7` (SWire / blue LED), `PB4`/`PD3` (status LEDs), `PC5` (unverified `EPD_ENABLE`), and NFC pins (`PC0`, `PC1`, `PC4`, `PC6`).

## Startup & Ownership Safety

- On boot, `gpio_diag_init()` configures all 6 pins as floating inputs (`output_en = 0`, latch preloaded to `0`, `AS_GPIO`, `PM_PIN_UP_DOWN_FLOAT`, `input_en = 1`).
- `epd_diag_init()` sets state to `IDLE` without touching or clocking the EPD.
- While SPI control is acquired (`21`), Phase 1 `10`/`11` commands on any of the 6 pins are rejected with `FF 03` (`FORBIDDEN`). `12` (read) remains allowed.
- `21` preloads `CS=HIGH`, `RESET=HIGH`, `CLK=LOW`, `MOSI=LOW`, `DC=LOW` **before** enabling output drivers (no reset pulse on acquire). `BUSY` (`PA1`) stays strictly input-only.
- On `25` (release) or BLE disconnect, any queued/active job is abandoned, `CS` is raised HIGH and `CLK` LOW, all 5 output-capable pins return to floating inputs, and `gpio_diag` direction tracking is reset.

## Error Codes (`FF ERROR_CODE`)

| Code | Name | Meaning |
|------|------|---------|
| `0x00` | `OK` | Success |
| `0x01` | `INVALID_LEN` | Unexpected request length or `LENGTH` mismatch / `> 17` |
| `0x02` | `INVALID_PIN` | Pin ID not in `0x00..0x05` |
| `0x03` | `FORBIDDEN` | Output/write on `PA1`, write while input, or conflicting GPIO op while SPI owns the bus |
| `0x04` | `INVALID_PARAM` | Invalid `MODE`, `LEVEL`, or SPI `TYPE` |
| `0x05` | `UNKNOWN_CMD` | Unrecognized opcode |
| `0x06` | `ALREADY_ACQUIRED` | `21` received while SPI bus is already acquired |
| `0x07` | `NOT_ACQUIRED` | `22`, `24`, or `25` received while SPI bus is `IDLE` |
| `0x08` | `QUEUE_FULL` | Bounded SPI queue (`4` jobs) is full |

## Existing & Phase 1 Commands

| Command | Request (hex) | Response (hex) |
|---------|---------------|----------------|
| PING | `01` | `81 50 4F 4E 47` |
| ECHO | `02 <data...>` (up to 18 bytes) | `82 <data...>` |
| GPIO Set Mode | `10 PIN MODE` | `90 PIN MODE 00` |
| GPIO Write Level | `11 PIN LEVEL` | `91 PIN LEVEL 00` |
| GPIO Read Level | `12 PIN` | `92 PIN LEVEL` |
| GPIO Capabilities | `13` | `93 01 3F 00` |

## Phase 2 EPD/SPI Diagnostic Commands (`0x20`–`0x26`)

Each `22` request is one distinct **CS-framed transaction**:
- `CS` goes LOW at the start of the job, `D/C` is set (`0` = command, `1` = data), all `LENGTH` bytes are clocked out MSB-first in SPI Mode 0 across bounded `main_loop()` batches (max `4` bytes per tick), and `CS` returns HIGH on completion.
- Commands and data are separate transactions (each with its own `CS` frame).

| Opcode | Request format | Response format | Notes |
|--------|----------------|-----------------|-------|
| `0x20` | `20` | `A0 VER MAX_DATA MAX_PER_TICK QUEUE_CAP FLAGS` | `A0 01 11 04 04 01` (`FLAGS` bit 0 = SW SPI Mode 0 MSB-first) |
| `0x21` | `21` | `A1 STATE STATUS` | Acquires bus, returns `A1 01 00` |
| `0x22` | `22 TYPE LEN DATA...` | `A2 JOB_ID STATE STATUS` | `TYPE`: `00`=cmd, `01`=data; `1 <= LEN <= 17`; `STATE=02` (BUSY) |
| `0x23` | `23` | `A3 LEVEL` | Reads `BUSY` (`PA1`), normalized `00`/`01` |
| `0x24` | `24 LEVEL` | `A4 LEVEL STATUS` | Drives `RESET` (`PD4`), requires acquired state |
| `0x25` | `25` | `A5 STATE STATUS` | Aborts queue, floats pins, returns `A5 00 00` |
| `0x26` | `26` | `A6 STATE ACTIVE_ID QUEUED PENDING_BYTES COMPLETED LAST_STATUS` | Poll completion/status deterministically |

States: `00` = `IDLE`, `01` = `ACQUIRED`, `02` = `BUSY`, `03` = `ERROR`.

## Safe Manual Test Sequence (No Unverified Display Commands)

1. `01` -> `81 50 4F 4E 47` (PING regression)
2. `13` -> `93 01 3F 00` (GPIO caps regression)
3. `20` -> `A0 01 11 04 04 01` (EPD/SPI caps)
4. `23` -> `A3 00` (or `A3 01`) (Read BUSY before acquire)
5. `25` -> `FF 07` (Release while IDLE rejected)
6. `22 00 01 00` -> `FF 07` (SPI write while IDLE rejected)
7. `21` -> `A1 01 00` (Acquire bus; `CS=HIGH`, `RESET=HIGH`, `CLK=LOW`, no pulse)
8. `21` -> `FF 06` (Double acquire rejected)
9. `10 00 01` -> `FF 03` (Conflicting Phase 1 GPIO mode rejected while SPI owns bus)
10. `11 00 01` -> `FF 03` (Conflicting Phase 1 GPIO write rejected while SPI owns bus)
11. `26` -> `A6 01 00 00 00 00 00` (Status: acquired, empty queue)
12. `25` -> `A5 00 00` (Release bus; pins returned to floating inputs)
13. `26` -> `A6 00 00 00 00 00 00` (Status: idle)

## Host Unit Tests

```sh
gcc -std=c99 -Wall -Wextra -Werror -o test_gpio_diag Firmware/src/gpio_diag.c tests/test_gpio_diag.c -DGPIO_DIAG_HOST_TEST && ./test_gpio_diag
gcc -std=c99 -Wall -Wextra -Werror -o test_epd_diag Firmware/src/epd_diag.c tests/test_epd_diag.c -DEPD_DIAG_HOST_TEST && ./test_epd_diag
```
