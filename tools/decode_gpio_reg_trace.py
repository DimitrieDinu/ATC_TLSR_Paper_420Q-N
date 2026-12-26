#!/usr/bin/env python3
"""Decoder for Hanshow 420Q-N extended GPIO register telemetry (0x4D / 0xCD)
and factory Mode-1 diagnostic script generator.

All decoded values are MCU register observations, NOT physical PCB voltage
measurements. Do not conflate digital input sampling (IN) with actual pad
voltage, especially when IE=0 (such as PD2/CS under Telink SDK
spi_masterCSpin_select()).
"""

import argparse
import re
import struct
import sys
from typing import Dict, List, Optional, Tuple

PINS = [
    (0, "PA1", "BUSY"),
    (1, "PD4", "RESET"),
    (2, "PB5", "POWER"),
    (3, "PD2", "CS"),
    (4, "PB7", "D/C"),
    (5, "PB6", "SDA"),
    (6, "PD7", "SCK"),
]

# TLSR8258 2-bit alternate-function mux meanings from gpio_8258.c (when FUNC=0)
ALT_MUX_NAMES = {
    0: {0: "DMIC_CLK", 1: "UART_7816", 2: "I2S_CLK", 3: "RSVD3"},
    1: {0: "SWM",      1: "I2S_SDO",   2: "PWM2_N",  3: "RSVD3"},
    2: {0: "SDM_N0",   1: "PWM5",      2: "CMP_DF",  3: "RSVD3"},
    3: {0: "SPI_CN",   1: "I2S_LR",    2: "PWM3",    3: "RSVD3"},
    4: {0: "SDM_N1",   1: "SPI_DO",    2: "UART_RX", 3: "RSVD3"},
    5: {0: "SDM_P1",   1: "SPI_DI/I2C", 2: "UART_RTS", 3: "RSVD3"},
    6: {0: "SPI_CK/I2C", 1: "I2S_BCK", 2: "7816_TRX", 3: "RSVD3"},
}

PULL_NAMES = {
    0: "FLOAT",
    1: "PU_1M",
    2: "PD_100K",
    3: "PU_10K",
}

STAGE_TAGS = {
    0x00: "Before PB5 assertion",
    0x01: "After PB5 LOW",
    0x02: "After factory HW-SPI init",
    0x03: "First RESET LOW",
    0x04: "First RESET HIGH",
    0x05: "Second RESET LOW",
    0x06: "Final RESET HIGH",
    0x07: "Before BUSY wait",
    0xFC: "Auto: BUSY READY satisfied",
    0xFD: "Auto: Global timeout",
    0xFE: "Auto: BUSY wait entered",
    0xFF: "Auto: BUSY wait timeout",
}


def crc16_ccitt(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


def parse_hex_packet(line: str) -> Optional[bytes]:
    cleaned = line.strip()
    if not cleaned:
        return None
    # Support nRF Connect log lines like "... Notification received ... value: (0x) CD-41-01-..."
    m = re.search(r"\(0x\)\s*([0-9A-Fa-f][0-9A-Fa-f\-\s:]+)", cleaned)
    if m:
        cleaned = m.group(1)
    tokens = re.findall(r"[0-9A-Fa-f]{2}", cleaned)
    if not tokens:
        return None
    return bytes(int(t, 16) for t in tokens)


def decode_spi_mux(spi_mux: int) -> str:
    bits = []
    if spi_mux & 0x01:
        bits.append("SPI_EN(0A[7])")
    if spi_mux & 0x02:
        bits.append("SHARE_MODE(09[5])")
    if spi_mux & 0x04:
        bits.append("PB_SPI_OUT(5B6[6])")
    if spi_mux & 0x08:
        bits.append("PD_SPI_OUT(5B6[7])")
    if spi_mux & 0x10:
        bits.append("PB6_SPI_IN(5B7[2])")
    if spi_mux & 0x20:
        bits.append("PD7_SPI_IN(5B7[3])")
    if spi_mux & 0x40:
        bits.append("PB6_I2C_IN(5B7[6])")
    if spi_mux & 0x80:
        bits.append("PD7_I2C_IN(5B7[7])")
    return ", ".join(bits) if bits else "NONE"


def decode_validity(flags: int) -> str:
    names = []
    if flags & 0x80:
        names.append("SIMULATED(DRY-RUN)")
    else:
        names.append("MCU-REG-OBSERVATION")
    for bit, lbl in [
        (0x01, "IN"),
        (0x02, "OUT"),
        (0x04, "OEN"),
        (0x08, "IE"),
        (0x10, "FUNC/MUX"),
        (0x20, "PULL"),
        (0x40, "SPI_MUX"),
    ]:
        if flags & bit:
            names.append(lbl)
    return " | ".join(names)


def decode_cd_packet(pkt: bytes) -> str:
    if len(pkt) < 5 or pkt[0] != 0xCD:
        raise ValueError(f"Not a 0xCD extended GPIO register trace packet: {pkt.hex(' ').upper()}")
    ver_flags = pkt[1]
    version = ver_flags & 0x0F
    has_entry = bool(ver_flags & 0x40)
    overflow = bool(ver_flags & 0x80)
    sid = pkt[2]
    total = pkt[3]
    index = pkt[4]

    header = (
        f"[0xCD v{version}] SID=0x{sid:02X} entry {index}/{total} "
        f"has_entry={int(has_entry)} overflow={int(overflow)}"
    )
    if not has_entry:
        return header + " (end of trace)"
    if len(pkt) != 20:
        raise ValueError(f"Expected 20-byte 0xCD entry, got {len(pkt)} bytes")

    tag = pkt[5]
    elapsed_ms = struct.unpack_from("<H", pkt, 6)[0]
    pin_mask = pkt[8]
    in_mask = pkt[9]
    out_mask = pkt[10]
    oen_mask = pkt[11]
    ie_mask = pkt[12]
    func_mask = pkt[13]
    mux_packed = struct.unpack_from("<H", pkt, 14)[0]
    pull_packed = struct.unpack_from("<H", pkt, 16)[0]
    spi_mux = pkt[18]
    vflags = pkt[19]

    tag_desc = STAGE_TAGS.get(tag, "User tag")
    lines = [
        header,
        f"  Tag: 0x{tag:02X} ({tag_desc}) | Elapsed: {elapsed_ms} ms | PinMask: 0x{pin_mask:02X}",
        f"  Validity: {decode_validity(vflags)} (0x{vflags:02X})",
        f"  SPI_MUX:  0x{spi_mux:02X} -> {decode_spi_mux(spi_mux)}",
        "  Pin   Role   IN  OUT  OEN(raw)     IE(raw)   FUNC/MUX          PULL     Notes",
    ]
    for idx, pin_name, role in PINS:
        if not (pin_mask & (1 << idx)):
            continue
        in_v = (in_mask >> idx) & 1
        out_v = (out_mask >> idx) & 1
        oen_v = (oen_mask >> idx) & 1
        ie_v = (ie_mask >> idx) & 1
        func_v = (func_mask >> idx) & 1
        mux_v = (mux_packed >> (2 * idx)) & 3
        pull_v = (pull_packed >> (2 * idx)) & 3

        oen_str = "0(OUT_EN)" if oen_v == 0 else "1(OUT_DIS)"
        ie_str = "1(IE_EN)" if ie_v == 1 else "0(IE_DIS)"
        if func_v == 1:
            func_str = f"AS_GPIO(mux={mux_v})"
        else:
            alt = ALT_MUX_NAMES[idx].get(mux_v, f"ALT{mux_v}")
            func_str = f"ALT:{alt}({mux_v})"
        pull_str = PULL_NAMES.get(pull_v, f"?{pull_v}")

        notes = []
        if ie_v == 0:
            notes.append("IN unreliable (IE=0)")
        if oen_v == 0 and ie_v == 0 and out_v == 1 and in_v == 0:
            notes.append("OUT=1 despite IN=0!")
        lines.append(
            f"  {pin_name:<4}  {role:<5}  {in_v}   {out_v}    {oen_str:<11}  {ie_str:<8}  "
            f"{func_str:<16}  {pull_str:<7}  {'; '.join(notes)}"
        )
    lines.append("  NOTE: MCU register observations only; NOT physical PCB voltage measurements.")
    return "\n".join(lines)


def build_factory_mode1_reg_script() -> bytes:
    """Build the factory Mode-1 power-on + RESET + BUSY-wait script with
    register-level snapshots at stages 00..07 (plus automatic FE/FC/FF)."""
    b = bytearray()
    # 00: Before PB5 assertion
    b += bytes([0x0D, 0x02, 0x00, 0x7F])
    # PB5 LOW
    b += bytes([0x08, 0x01, 0x01])
    # 01: After PB5 LOW
    b += bytes([0x0D, 0x02, 0x01, 0x7F])
    # Delay 10 ms
    b += bytes([0x03, 0x02, 0x0A, 0x00])
    # Factory HW-SPI init (mode 0, div 2, B6B7D2D7, share mode, PB7 D/C, PD4 10k PU, PA1 input)
    b += bytes([0x0C, 0x01, 0x01])
    # 02: After factory HW-SPI init
    b += bytes([0x0D, 0x02, 0x02, 0x7F])
    # RESET HIGH 20 ms
    b += bytes([0x04, 0x01, 0x01, 0x03, 0x02, 0x14, 0x00])
    # First RESET LOW + tag 03 + 200 ms
    b += bytes([0x04, 0x01, 0x00, 0x0D, 0x02, 0x03, 0x7F, 0x03, 0x02, 0xC8, 0x00])
    # First RESET HIGH + tag 04 + 20 ms
    b += bytes([0x04, 0x01, 0x01, 0x0D, 0x02, 0x04, 0x7F, 0x03, 0x02, 0x14, 0x00])
    # Second RESET LOW + tag 05 + 200 ms
    b += bytes([0x04, 0x01, 0x00, 0x0D, 0x02, 0x05, 0x7F, 0x03, 0x02, 0xC8, 0x00])
    # Final RESET HIGH + tag 06 + 20 ms
    b += bytes([0x04, 0x01, 0x01, 0x0D, 0x02, 0x06, 0x7F, 0x03, 0x02, 0x14, 0x00])
    # 07: Before BUSY wait
    b += bytes([0x0D, 0x02, 0x07, 0x7F])
    # WAIT_BUSY HIGH, 20000 ms (0x4E20) -> auto tags FE (entry) and FC/FF (ready/timeout)
    b += bytes([0x05, 0x03, 0x01, 0x20, 0x4E])
    # END
    b += bytes([0xFF, 0x00])
    return bytes(b)


def self_test() -> None:
    # Synthesize a realistic stage-02 (after factory HW-SPI) 0xCD packet:
    # PD2 CS: IN=0, OUT=1, OEN=0, IE=0, FUNC=1 (AS_GPIO)
    # PB6 SDA: FUNC=0 (AS_SPI), mux=1 (SPI_DI)
    # PD7 SCK: FUNC=0 (AS_SPI), mux=0 (SPI_CK)
    # PD4 RESET: OUT=1, OEN=0, IE=1, FUNC=1, pull=3 (10k PU)
    pkt = struct.pack(
        "<BBBBBBHBBBBBBHHBB",
        0xCD,       # rsp
        0x41,       # ver=1, has_entry=1, overflow=0
        0x01,       # sid
        10,         # total
        2,          # index
        0x02,       # tag 02 (after factory HW-SPI)
        10,         # elapsed_ms = 10
        0x7F,       # pin_mask
        0x02,       # in_mask: PD4=1, PD2=0 (IE=0!)
        0x0A,       # out_mask: PD4=1, PD2=1 (CS HIGH!)
        0x01,       # oen_mask: PA1=1 (disabled), all others 0 (enabled)
        0x77,       # ie_mask: PD2=0 (disabled!), all others 1
        0x1F,       # func_mask: PB6=0, PD7=0 (AS_SPI), others 1 (AS_GPIO)
        1 << 10,    # mux_packed: PB6=01 (SPI_DI)
        3 << 2,     # pull_packed: PD4=11 (PU_10K)
        0x3F,       # spi_mux
        0x7F,       # validity flags (all valid, real MCU reg observation)
    )
    assert len(pkt) == 20
    out = decode_cd_packet(pkt)
    assert "OUT=1 despite IN=0!" in out
    assert "ALT:SPI_DI/I2C(1)" in out
    assert "PU_10K" in out
    assert "MCU register observations only" in out

    script = build_factory_mode1_reg_script()
    crc = crc16_ccitt(script)
    print(f"Self-test PASSED. Factory Mode-1 reg-telemetry script: {len(script)} bytes, CRC16=0x{crc:04X}")
    print(out)


def main() -> int:
    ap = argparse.ArgumentParser(description="Decode 0xCD extended GPIO register telemetry packets.")
    ap.add_argument("files", nargs="*", help="Optional text/log files containing hex packets (default: stdin)")
    ap.add_argument("--self-test", action="store_true", help="Run built-in decoder self-test")
    ap.add_argument("--print-script", action="store_true", help="Print factory Mode-1 reg-telemetry bytecode & BLE chunks")
    args = ap.parse_args()

    if args.self_test:
        self_test()
        return 0

    if args.print_script:
        script = build_factory_mode1_reg_script()
        crc = crc16_ccitt(script)
        print(f"Length: {len(script)} bytes (0x{len(script):04X}), CRC16-CCITT: 0x{crc:04X}")
        print("Raw hex:", script.hex(" ").upper())
        begin = bytes([0x41, len(script) & 0xFF, (len(script) >> 8) & 0xFF, crc & 0xFF, (crc >> 8) & 0xFF])
        print("BEGIN:  ", begin.hex().upper())
        off = 0
        while off < len(script):
            chunk = script[off:off + 15]
            pkt = bytes([0x42, 0x01, off & 0xFF, (off >> 8) & 0xFF, len(chunk)]) + chunk
            print(f"APPEND @{off:02d}: {pkt.hex().upper()}")
            off += len(chunk)
        return 0

    lines: List[str] = []
    if args.files:
        for path in args.files:
            with open(path, "r", encoding="utf-8", errors="replace") as f:
                lines.extend(f.readlines())
    else:
        lines = sys.stdin.readlines()

    decoded = 0
    for line in lines:
        pkt = parse_hex_packet(line)
        if pkt and pkt[0] == 0xCD:
            print(decode_cd_packet(pkt))
            print()
            decoded += 1
    if decoded == 0:
        print("No 0xCD packets found in input.", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
