# Hanshow 420Q-N BLE GPIO Diagnostic Protocol (Phase 1)

BLE transport:
- **Device name:** `420Q_XXXXXX`
- **Service UUID:** `0x1F10`
- **Characteristic UUID:** `0x1F1F` (`WRITE` + `NOTIFY`)
- Enable notifications (CCCD bit 0) before sending commands.
- One pending response at a time (20-byte buffer, matching the default ATT MTU).

## Exposed Pins

| ID | Name  | GPIO | Access       |
|---:|-------|------|--------------|
| 0  | CLK   | PD7  | Input/Output |
| 1  | MOSI  | PB6  | Input/Output |
| 2  | DC    | PB7  | Input/Output |
| 3  | RESET | PD4  | Input/Output |
| 4  | BUSY  | PA1  | Input only   |
| 5  | CS    | PD2  | Input/Output |

Excluded pins (never exposed or driven by this interface):
- `PA7` (shared with SWire / blue LED)
- `PB4`, `PD3` (red and green status LEDs)
- NFC pins (`PC0`, `PC1`, `PC4`, `PC6`)
- `PC5` (unverified `EPD_ENABLE`)

## Startup Safety

On boot, `gpio_diag_init()` configures all six exposed pins conservatively as floating inputs with output disabled (`output_en = 0`, latch preloaded to `0`, `AS_GPIO`, `PM_PIN_UP_DOWN_FLOAT`, `input_en = 1`). No EPD initialization sequence or pulses are emitted.

When switching a pin to output mode (`10 PIN 01`), the output latch is preloaded to `0` (low) before enabling the output driver to minimize glitches. Input remains enabled so `12 PIN` can read back the actual pad level.

> **Electrical safety note:** Whether driving a line low or high is safe depends on the EPD panel power state (which is not controlled by Phase 1 because `PC5` is unverified and excluded). Avoid leaving active-low or power-sensitive lines driven against an unknown external state.

## Commands & Responses

All multi-byte values are little-endian. All commands and responses are raw binary hex.

### Existing Commands (Preserved)

| Command | Request (hex) | Response (hex) | Description |
|---------|---------------|----------------|-------------|
| PING    | `01`          | `81 50 4F 4E 47` | Returns `PONG` |
| ECHO    | `02 <data...>` (up to 18 bytes) | `82 <data...>` | Echoes payload |

### GPIO Diagnostic Commands

| Command      | Request format       | Response format           | Description |
|--------------|----------------------|---------------------------|-------------|
| Set Mode     | `10 PIN MODE`        | `90 PIN MODE STATUS`      | `MODE`: `00` = input, `01` = output |
| Write Level  | `11 PIN LEVEL`       | `91 PIN LEVEL STATUS`     | `LEVEL`: `00` = low, `01` = high (requires output mode) |
| Read Level   | `12 PIN`             | `92 PIN LEVEL`            | Returns normalized `00` or `01` |
| Capabilities | `13`                 | `93 VERSION MASK_LO MASK_HI` | Returns `01` and pin mask `0x003F` |
| Error        | —                    | `FF ERROR_CODE`           | Returned when a command is rejected |

### Status & Error Codes

| Code | Name | Meaning |
|------|------|---------|
| `0x00` | `OK` | Success |
| `0x01` | `INVALID_LEN` | Unexpected request length |
| `0x02` | `INVALID_PIN` | Pin ID not in `0x00..0x05` |
| `0x03` | `FORBIDDEN` | Output mode/write on `PA1` (BUSY), or write to a pin currently configured as input |
| `0x04` | `INVALID_PARAM` | `MODE` or `LEVEL` not `0x00`/`0x01` |
| `0x05` | `UNKNOWN_CMD` | Unrecognized opcode |

## Hex Examples

| Action | Write (hex) | Expected Notify (hex) |
|--------|-------------|-----------------------|
| PING | `01` | `81 50 4F 4E 47` |
| ECHO `DE AD` | `02 DE AD` | `82 DE AD` |
| Capabilities | `13` | `93 01 3F 00` |
| Read BUSY (PA1) | `12 04` | `92 04 00` (or `01`) |
| Set CLK (PD7) as output (preloads low) | `10 00 01` | `90 00 01 00` |
| Drive CLK (PD7) high | `11 00 01` | `91 00 01 00` |
| Read CLK (PD7) back | `12 00` | `92 00 01` |
| Drive CLK (PD7) low | `11 00 00` | `91 00 00 00` |
| Return CLK (PD7) to input | `10 00 00` | `90 00 00 00` |
| Write CLK while input (rejected) | `11 00 01` | `FF 03` |
| Set BUSY (PA1) as output (rejected) | `10 04 01` | `FF 03` |
| Invalid pin ID `06` | `12 06` | `FF 02` |
| Invalid mode `02` | `10 00 02` | `FF 04` |
| Invalid length for `12` | `12` | `FF 01` |
| Unknown command | `14` | `FF 05` |

## Running Host Unit Tests

```sh
gcc -std=c99 -Wall -Wextra -Werror -o test_gpio_diag Firmware/src/gpio_diag.c tests/test_gpio_diag.c -DGPIO_DIAG_HOST_TEST && ./test_gpio_diag
```
