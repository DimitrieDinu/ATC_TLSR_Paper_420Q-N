# Hanshow 420Q-N BLE Diagnostic Protocol (Phases 1–4)

BLE transport:
- **Device name:** `420Q_XXXXXX`
- **Service UUID:** `0x1F10`
- **Characteristic UUID:** `0x1F1F` (`WRITE` + `NOTIFY`)
- Enable notifications (CCCD bit 0) before sending commands.
- Single pending 20-byte response buffer (`diag_response[20]`). Async execution **never** overwrites `diag_response`.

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

Excluded pins: `PA7` (SWire / blue LED), `PB4`/`PD3` (LEDs), `PC5` (unverified `EPD_ENABLE`), NFC pins (`PC0`, `PC1`, `PC4`, `PC6`).

## Error Codes (`FF ERROR_CODE`)

- `0x00`–`0x0F`: Phase 1–3.1 (`OK`, `INVALID_LEN`, `INVALID_PIN`, `FORBIDDEN`, `INVALID_PARAM`, `UNKNOWN_CMD`, `ALREADY_ACQ`, `NOT_ACQ`, `QUEUE_FULL`, `TX_ACTIVE`, `TX_BUSY`, `TX_BAD_ID`, `TX_OVERFLOW`, `TX_BAD_STATE`, `TX_ABORTED`, `TX_TIMEOUT`).
- `0x10` `SCR_ERR_BUSY` · `0x11` `SCR_ERR_BAD_ID` · `0x12` `SCR_ERR_BAD_OFFSET` · `0x13` `SCR_ERR_NOT_VALIDATED` · `0x14` `SCR_ERR_NOT_ARMED` · `0x15` `SCR_ERR_CRC_MISMATCH` · `0x16` `SCR_ERR_UNKNOWN_OP` · `0x17` `SCR_ERR_TRUNCATED` · `0x18` `SCR_ERR_BAD_LENGTH` · `0x19` `SCR_ERR_CS_BALANCE` · `0x1A` `SCR_ERR_CS_FORBIDDEN` · `0x1B` `SCR_ERR_MISSING_END` · `0x1C` `SCR_ERR_BUSY_TIMEOUT` · `0x1D` `SCR_ERR_GLOBAL_TIMEOUT` · `0x1E` `SCR_ERR_ABORTED` · `0x1F` `SCR_ERR_MAX_INST`.

## Phases 1–3.1 Summary

- `01` → `81 50 4F 4E 47` · `02 <data...>` → `82 <data...>`
- `10`–`13` / `90`–`93`: GPIO diagnostics
- `20`–`26` / `A0`–`A6`: Single-frame software SPI
- `30`–`36` / `B0`–`B6`: Staged continuous-`CS` transactions (`60 s` inactivity timeout, `31 01` dry-run)

## Phase 4: EPD Bytecode Script Interpreter (`0x40`–`0x47`)

Limits (RAM-only, **no flash writes**):
- Buffer: `512 B` (`~560 B` total retained SRAM for `epd_script_ctx_t`)
- Max instructions: `64` · Max append payload: `15 B` · Max SPI bytes/tick: `4`
- Max `DELAY_MS`: `2000 ms` · Max `WAIT_BUSY` timeout: `2000 ms` (nonzero)
- Global execution timeout: `10000 ms` · Physical arm expiry: `10000 ms`

### Bytecode Encoding (`OPCODE LENGTH PAYLOAD...`)

| Opcode | Instruction | Payload | Rules |
|--------|-------------|---------|-------|
| `0x01` | `SPI_COMMAND` | 1–16 bytes | `D/C=0`; auto CS-framed if outside `CS_BEGIN`..`CS_END` |
| `0x02` | `SPI_DATA` | 1–16 bytes | `D/C=1`; auto CS-framed if outside `CS_BEGIN`..`CS_END` |
| `0x03` | `DELAY_MS` | `uint16` LE (`0..2000`) | Only while `CS=HIGH` |
| `0x04` | `SET_RESET` | `00` or `01` | Only while `CS=HIGH` |
| `0x05` | `WAIT_BUSY` | `level` (`00`/`01`), `timeout_ms` `uint16` LE (`1..2000`) | Simulated in dry-run (flagged in `C5`) |
| `0x06` | `CS_BEGIN` | empty (`00`) | No nesting |
| `0x07` | `CS_END` | empty (`00`) | Must match `CS_BEGIN` |
| `0xFF` | `END` | empty (`00`) | Required, final, `CS=HIGH` |

### BLE Opcodes (`0x40`–`0x47` / `0xC0`–`0xC7`)

States: `00` `EMPTY` · `01` `UPLOADING` · `02` `VALIDATED` · `03` `RUNNING` · `04` `WAITING` · `05` `COMPLETED` · `06` `ABORTED` · `07` `ERROR`

| Opcode | Request format | Response format |
|--------|----------------|-----------------|
| `0x40` | `40` | `C0 VER BUF_LO BUF_HI MAX_APPEND MAX_INST MAX_PER_TICK MAX_DELAY_LO MAX_DELAY_HI MAX_BUSY_LO MAX_BUSY_HI FLAGS` (`FLAGS=07`) |
| `0x41` | `41 TOTAL_LO TOTAL_HI [CRC_LO CRC_HI]` | `C1 SCRIPT_ID STATE STATUS` |
| `0x42` | `42 SCRIPT_ID OFF_LO OFF_HI LEN DATA...` | `C2 SCRIPT_ID RX_LO RX_HI STATE STATUS` (`1 <= LEN <= 15`) |
| `0x43` | `43 SCRIPT_ID` | OK: `C3 SCRIPT_ID 02 INST_COUNT TOTAL_LO TOTAL_HI 00` / Err: `C3 SCRIPT_ID 07 ERR_OFF_LO ERR_OFF_HI ERR_CODE` |
| `0x44` | `44 SCRIPT_ID MODE` | `C4 SCRIPT_ID STATE MODE 00` (`MODE`: `00`=dry-run, `01`=physical [requires arm], `02`=arm physical for `10 s`) |
| `0x45` | `45` | `C5 SCRIPT_ID STATE MODE PC_LO PC_HI INST_DONE SPI_LO SPI_HI ERR_CODE FLAGS` (`FLAGS` bit 0=BUSY simulated, bit 1=armed, bit 2=CS low, bit 3=last BUSY high) |
| `0x46` | `46 [SCRIPT_ID]` | `C6 SCRIPT_ID STATE STATUS` |
| `0x47` | `47` | `C7 00 00` |

## LED Indications (`PB4` Red, `PD3` Green; `PA7` Never Touched)

| State | Behavior |
|---|---|
| Advertising | Short red pulse (`80 ms / 2000 ms`) |
| Connected idle / upload / validate | Solid green |
| Dry-run (TX or script) | Alternating red/green (`100 ms`) |
| Physical script `RUNNING` / `WAITING` / `DELAY` | Solid green + red flashing (`100 ms` ON / `100 ms` OFF) |
| Script completed | Both LEDs ON (`500 ms`), then solid green |
| Script error / timeout | Three red flashes (`150 ms` ON/OFF × 3), then solid green |

## Exact HEX-Only Dry-Run Test Sequence (Dummy Script, 17 Bytes)

Script (`tests/fixtures/example_dummy.epd`):
`06 00 01 01 00 02 02 AA 55 07 00 03 02 0A 00 FF 00` (17 bytes, CRC16-CCITT via `tools/epd_script_tool.py`)

1. `40` → `C0 01 00 02 0F 40 04 D0 07 D0 07 07`
2. `41 11 00` → `C1 01 01 00` (`BEGIN`, no CRC for quick manual test, `SCRIPT_ID=01`)
3. `42 01 00 00 0F 06 00 01 01 00 02 02 AA 55 07 00 03 02 0A 00` → `C2 01 0F 00 01 00`
4. `42 01 0F 00 02 FF 00` → `C2 01 11 00 01 00`
5. `43 01` → `C3 01 02 06 11 00 00` (`VALIDATED`, `6` instructions)
6. `44 01 00` → `C4 01 03 00 00` (`RUNNING` dry-run; zero physical GPIO calls)
7. `45` → `C5 01 05 00 11 00 06 03 00 00 00` (`COMPLETED`, `6` inst, `3` SPI bytes)
8. `47` → `C7 00 00` (`CLEAR`)

## Host Unit Tests & Python CLI

```sh
gcc -std=c99 -Wall -Wextra -Werror -o test_gpio_diag Firmware/src/gpio_diag.c tests/test_gpio_diag.c -DGPIO_DIAG_HOST_TEST && ./test_gpio_diag
gcc -std=c99 -Wall -Wextra -Werror -o test_epd_diag Firmware/src/epd_diag.c tests/test_epd_diag.c -DEPD_DIAG_HOST_TEST && ./test_epd_diag
gcc -std=c99 -Wall -Wextra -Werror -o test_epd_script Firmware/src/epd_script.c Firmware/src/epd_diag.c tests/test_epd_script.c -DEPD_SCRIPT_HOST_TEST -DEPD_DIAG_HOST_TEST && ./test_epd_script
gcc -std=c99 -Wall -Wextra -Werror -o test_led Firmware/src/led.c tests/test_led.c -DLED_HOST_TEST && ./test_led
python3 tools/epd_script_tool.py tests/fixtures/example_dummy.epd
```
