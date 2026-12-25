# Hanshow 420Q-N BLE Diagnostic Protocol (Phases 1–3.1)

BLE transport:
- **Device name:** `420Q_XXXXXX`
- **Service UUID:** `0x1F10`
- **Characteristic UUID:** `0x1F1F` (`WRITE` + `NOTIFY`)
- Enable notifications (CCCD bit 0) before sending commands.
- Single pending 20-byte response buffer (`diag_response[20]`). Writes arriving while a notification is still queued are dropped (backpressure). Async SPI execution **never** overwrites `diag_response`.

## Verified Hardware Pinout (420Q-N)

| ID | Name  | GPIO | Access       |
|---:|-------|------|--------------|
| 0  | CLK   | PD7  | Input/Output |
| 1  | MOSI  | PB6  | Input/Output |
| 2  | DC    | PB7  | Input/Output |
| 3  | RESET | PD4  | Input/Output |
| 4  | BUSY  | PA1  | Input only   |
| 5  | CS    | PD2  | Input/Output |

> **Hardware SPI warning:** Telink SDK hardware SPI group `B6B7D2D7` conflicts with `PB7` (`D/C`). All physical transfers use **software SPI Mode 0 (CPOL=0, CPHA=0), MSB-first**.

Excluded pins (never exposed or driven): `PA7` (SWire / blue LED), `PB4`/`PD3` (LEDs), `PC5` (unverified `EPD_ENABLE`), and NFC pins (`PC0`, `PC1`, `PC4`, `PC6`).

## Error Codes (`FF ERROR_CODE`)

| Code | Name | Meaning |
|------|------|---------|
| `0x00` | `OK` | Success |
| `0x01` | `INVALID_LEN` | Unexpected packet length, length mismatch, or empty COMMIT |
| `0x02` | `INVALID_PIN` | Pin ID not in `0x00..0x05` |
| `0x03` | `FORBIDDEN` | Output/write on `PA1`, write while input, or conflicting GPIO op while SPI/dry-run active |
| `0x04` | `INVALID_PARAM` | Invalid mode, level, SPI type, or timing value |
| `0x05` | `UNKNOWN_CMD` | Unrecognized opcode |
| `0x06` | `ALREADY_ACQUIRED` | `21` while SPI bus already acquired |
| `0x07` | `NOT_ACQUIRED` | `22`, `24`, or `25` while bus is `IDLE` |
| `0x08` | `QUEUE_FULL` | Phase 2 queue (`4` jobs) is full |
| `0x09` | `TX_ACTIVE` | `31` (BEGIN) while a transaction is already active |
| `0x0A` | `TX_BUSY` | Conflicting Phase 2 op or timing change during active/executing transaction |
| `0x0B` | `TX_BAD_ID` | Stale or mismatched `TX_ID` |
| `0x0C` | `TX_OVERFLOW` | Staged segment count (`16`) or buffer (`256 B`) exceeded |
| `0x0D` | `TX_BAD_STATE` | Invalid state transition (e.g., duplicate COMMIT, APPEND outside STAGING) |
| `0x0E` | `TX_ABORTED` | Aborted by `35` or BLE disconnect |
| `0x0F` | `TX_TIMEOUT` | Incomplete staged transaction exceeded `60 s` inactivity timeout |

## Phase 1 (GPIO) & Phase 2 (Single-Frame SPI)

- `01` → `81 50 4F 4E 47` (PING)
- `02 <data...>` → `82 <data...>` (ECHO, up to 18 bytes)
- `10 PIN MODE` → `90 PIN MODE 00`
- `11 PIN LEVEL` → `91 PIN LEVEL 00`
- `12 PIN` → `92 PIN LEVEL`
- `13` → `93 01 3F 00`
- `20` → `A0 01 11 04 04 01`
- `21` → `A1 01 00` (acquire; preloads `CS=HIGH`, `RESET=HIGH`, `CLK=LOW`)
- `22 TYPE LEN DATA...` → `A2 JOB_ID STATE 00` (1..17 bytes, distinct CS frame)
- `23` → `A3 LEVEL` (`BUSY`)
- `24 LEVEL` → `A4 LEVEL 00` (`RESET`, acquired only)
- `25` → `A5 00 00` (release to floating inputs)
- `26` → `A6 STATE ACTIVE_ID QUEUED PENDING_BYTES COMPLETED LAST_STATUS`

## Phase 3.1: Extended SPI Transaction Engine (`0x30`–`0x36`)

- **RAM budget:** `256 B` payload + `16 × 4 B` segment table + small simulation/LED metadata (~`350 B` total in retained SRAM). No flash writes.
- **Staging timeout:** `60,000 ms` inactivity timeout (refreshed on each successful `APPEND`, **not** on `STATUS`), 32-bit `clock_time()` wraparound safe.
- **Dry-run execution (`31 01`):** Hardware-isolated simulation path that invokes **zero** physical GPIO callbacks across `BEGIN`, `APPEND`, `COMMIT`, `EXECUTING`, `COMPLETED`, `ABORT`, timeout, and disconnect. Mode is immutable until completion, abort, or timeout.
- **Bounded execution:** max `4` bytes per `main_loop()` iteration.
- **Timing:** default `5 µs` half-bit delay; configurable `2..50 µs` via `36` while idle. Mode 0 MSB-first is fixed.

Transaction states (`TX_STATE`):
`00` `IDLE` · `01` `STAGING` · `02` `ACCEPTED` · `03` `EXECUTING` · `04` `COMPLETED` · `05` `ABORTED` · `06` `ERROR`

| Opcode | Request format | Response format | Notes |
|--------|----------------|-----------------|-------|
| `0x30` | `30` | `B0 VER BUF_LO BUF_HI MAX_SEG MAX_APPEND MAX_PER_TICK HALF_US MIN_US MAX_US FLAGS` | `B0 01 00 01 10 10 04 05 02 32 01` (`FLAGS` bit 0 = dry-run supported) |
| `0x31` | `31` or `31 MODE` | `B1 TX_ID TX_STATE 00` | `MODE`: omitted/`00`=physical, `01`=dry-run |
| `0x32` | `32 TX_ID TYPE LEN DATA...` | `B2 TX_ID SEG_COUNT TOTAL_LO TOTAL_HI 00` | `TYPE`: `00`=cmd, `01`=data; `1 <= LEN <= 16` |
| `0x33` | `33 TX_ID` | `B3 TX_ID 02 TOTAL_LO TOTAL_HI 00` | Marks `ACCEPTED` (not `COMPLETED`!) |
| `0x34` | `34` | `B4 TX_ID TX_STATE SEG_COUNT TOTAL_LO TOTAL_HI DONE_LO DONE_HI LAST_STATUS HALF_US TX_MODE` | Appends `TX_MODE` (`00`=physical, `01`=dry-run) |
| `0x35` | `35 [TX_ID]` | `B5 TX_ID 05 00` | Abort, clean up state (no GPIO calls in dry-run) |
| `0x36` | `36 HALF_US` | `B6 HALF_US 00` | `2 <= HALF_US <= 50` (while not executing) |

## LED Activity Indicators (`PB4` Red, `PD3` Green; `PA7` Never Touched)

| State | LED Behavior |
|---|---|
| Advertising (disconnected) | Short red pulse (`80 ms` every `2000 ms`) |
| Connected / idle / `STAGING` | Solid green |
| Physical SPI `EXECUTING` + `500 ms` latch | Red + green simultaneously |
| Dry-run `EXECUTING` + `500 ms` latch | Alternating red / green (`100 ms`) |
| Error / timeout (`1000 ms` latch) | Solid red, then baseline |

Precedence: Disconnected → Error → Executing/Completion → Connected idle.

## Exact Dry-Run Manual BLE Test Sequence

1. `30` → `B0 01 00 01 10 10 04 05 02 32 01` (verify dry-run flag `01`)
2. `31 01` → `B1 01 01 00` (`BEGIN` dry-run, `TX_ID=01`, `STAGING`)
3. `31 00` → `FF 09` (duplicate BEGIN cannot switch mode)
4. `21` → `FF 0A` (Phase 2 physical acquire blocked during dry-run)
5. `10 00 01` → `FF 03` (Phase 1 GPIO mode change blocked during dry-run)
6. `32 01 00 01 00` → `B2 01 01 01 00 00` (append 1-byte dummy cmd)
7. `32 01 01 03 AA 55 F0` → `B2 01 02 04 00 00` (append 3-byte dummy data)
8. `33 01` → `B3 01 02 04 00 00` (`COMMIT` → `ACCEPTED`; LED alternates red/green ~500 ms on execution)
9. `34` → `B4 01 04 02 04 00 04 00 00 05 01` (`COMPLETED`, `DONE=4`, `TX_MODE=01`)
10. `31 01` → `B1 02 01 00` then `35 02` → `B5 02 05 00` (dry-run abort, zero GPIO access)

## Host Unit Tests

```sh
gcc -std=c99 -Wall -Wextra -Werror -o test_gpio_diag Firmware/src/gpio_diag.c tests/test_gpio_diag.c -DGPIO_DIAG_HOST_TEST && ./test_gpio_diag
gcc -std=c99 -Wall -Wextra -Werror -o test_epd_diag Firmware/src/epd_diag.c tests/test_epd_diag.c -DEPD_DIAG_HOST_TEST && ./test_epd_diag
gcc -std=c99 -Wall -Wextra -Werror -o test_led Firmware/src/led.c tests/test_led.c -DLED_HOST_TEST && ./test_led
```
