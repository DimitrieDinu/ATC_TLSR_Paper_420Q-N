#!/usr/bin/env python3
"""Assembler, validator, BLE packet generator, and optional uploader for
Hanshow 420Q-N Phase 4 EPD bytecode scripts.

Defaults to dry-run. Never sends physical mode unless explicitly requested
with --physical (and still performs explicit ARM before RUN).
"""

import argparse
import asyncio
import struct
import sys

BUF_CAP = 512
MAX_INST = 64
MAX_APPEND = 15
MAX_SPI_PER_INST = 16
MAX_DELAY_MS = 2000
MAX_BUSY_TIMEOUT_MS = 2000

OP_CMD = 0x01
OP_DATA = 0x02
OP_DELAY = 0x03
OP_RESET = 0x04
OP_WAIT_BUSY = 0x05
OP_CS_BEGIN = 0x06
OP_CS_END = 0x07
OP_END = 0xFF

CHAR_UUID = "00001f1f-0000-1000-8000-00805f9b34fb"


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


def parse_hex_bytes(tokens):
    out = bytearray()
    for tok in tokens:
        val = int(tok, 16)
        if not (0 <= val <= 0xFF):
            raise ValueError(f"Byte out of range: {tok}")
        out.append(val)
    return bytes(out)


def assemble(text: str) -> bytes:
    buf = bytearray()
    cs_low = False
    inst_count = 0
    saw_end = False

    for lineno, raw in enumerate(text.splitlines(), 1):
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        if saw_end:
            raise ValueError(f"Line {lineno}: instruction after END")
        parts = line.split()
        kw = parts[0].upper()
        args = parts[1:]

        if kw == "CMD":
            data = parse_hex_bytes(args)
            if not (1 <= len(data) <= MAX_SPI_PER_INST):
                raise ValueError(f"Line {lineno}: CMD needs 1..{MAX_SPI_PER_INST} bytes")
            buf.extend([OP_CMD, len(data)])
            buf.extend(data)
        elif kw == "DATA":
            data = parse_hex_bytes(args)
            if not (1 <= len(data) <= MAX_SPI_PER_INST):
                raise ValueError(f"Line {lineno}: DATA needs 1..{MAX_SPI_PER_INST} bytes")
            buf.extend([OP_DATA, len(data)])
            buf.extend(data)
        elif kw == "DELAY":
            if len(args) != 1:
                raise ValueError(f"Line {lineno}: DELAY takes 1 integer (ms)")
            if cs_low:
                raise ValueError(f"Line {lineno}: DELAY forbidden while CS is LOW")
            ms = int(args[0], 0)
            if not (0 <= ms <= MAX_DELAY_MS):
                raise ValueError(f"Line {lineno}: DELAY out of range 0..{MAX_DELAY_MS}")
            buf.extend([OP_DELAY, 2])
            buf.extend(struct.pack("<H", ms))
        elif kw == "RESET":
            if len(args) != 1:
                raise ValueError(f"Line {lineno}: RESET takes 0 or 1")
            if cs_low:
                raise ValueError(f"Line {lineno}: RESET forbidden while CS is LOW")
            lvl = int(args[0], 0)
            if lvl not in (0, 1):
                raise ValueError(f"Line {lineno}: RESET level must be 0 or 1")
            buf.extend([OP_RESET, 1, lvl])
        elif kw == "WAIT_BUSY":
            if len(args) != 2:
                raise ValueError(f"Line {lineno}: WAIT_BUSY takes <level> <timeout_ms>")
            lvl = int(args[0], 0)
            tmo = int(args[1], 0)
            if lvl not in (0, 1):
                raise ValueError(f"Line {lineno}: WAIT_BUSY level must be 0 or 1")
            if not (1 <= tmo <= MAX_BUSY_TIMEOUT_MS):
                raise ValueError(f"Line {lineno}: WAIT_BUSY timeout must be 1..{MAX_BUSY_TIMEOUT_MS}")
            buf.extend([OP_WAIT_BUSY, 3, lvl])
            buf.extend(struct.pack("<H", tmo))
        elif kw == "CS_BEGIN":
            if args or cs_low:
                raise ValueError(f"Line {lineno}: invalid/nested CS_BEGIN")
            buf.extend([OP_CS_BEGIN, 0])
            cs_low = True
        elif kw == "CS_END":
            if args or not cs_low:
                raise ValueError(f"Line {lineno}: invalid/unmatched CS_END")
            buf.extend([OP_CS_END, 0])
            cs_low = False
        elif kw == "END":
            if args or cs_low:
                raise ValueError(f"Line {lineno}: END invalid or CS still LOW")
            buf.extend([OP_END, 0])
            saw_end = True
        else:
            raise ValueError(f"Line {lineno}: unknown instruction '{kw}'")

        inst_count += 1
        if inst_count > MAX_INST:
            raise ValueError(f"Exceeded max instructions ({MAX_INST})")
        if len(buf) > BUF_CAP:
            raise ValueError(f"Exceeded max script size ({BUF_CAP} bytes)")

    if not saw_end:
        raise ValueError("Missing END instruction")
    return bytes(buf)


def build_packets(bytecode: bytes, script_id: int = 1, use_crc: bool = True, physical: bool = False):
    pkts = []
    if use_crc:
        crc = crc16_ccitt(bytecode)
        pkts.append(("BEGIN (with CRC16)", bytes([0x41]) + struct.pack("<HH", len(bytecode), crc)))
    else:
        pkts.append(("BEGIN", bytes([0x41]) + struct.pack("<H", len(bytecode))))

    for off in range(0, len(bytecode), MAX_APPEND):
        chunk = bytecode[off : off + MAX_APPEND]
        pkts.append(
            (f"APPEND @{off}", bytes([0x42, script_id]) + struct.pack("<HB", off, len(chunk)) + chunk)
        )

    pkts.append(("VALIDATE", bytes([0x43, script_id])))
    if physical:
        pkts.append(("ARM_PHYSICAL", bytes([0x44, script_id, 0x02])))
        pkts.append(("RUN_PHYSICAL", bytes([0x44, script_id, 0x01])))
    else:
        pkts.append(("RUN_DRY_RUN", bytes([0x44, script_id, 0x00])))
    pkts.append(("STATUS", bytes([0x45])))
    return pkts


def fmt_hex(b: bytes) -> str:
    return " ".join(f"{x:02X}" for x in b)


async def ble_upload(address: str, pkts):
    from bleak import BleakClient  # optional dependency

    last_rsp = bytearray()
    done_ev = asyncio.Event()

    def on_notify(_sender, data: bytearray):
        last_rsp[:] = data
        print(f"  <- {fmt_hex(bytes(data))}")
        done_ev.set()

    async with BleakClient(address) as client:
        await client.start_notify(CHAR_UUID, on_notify)
        for label, pkt in pkts:
            done_ev.clear()
            print(f"{label}: -> {fmt_hex(pkt)}")
            await client.write_gatt_char(CHAR_UUID, pkt, response=True)
            await asyncio.wait_for(done_ev.wait(), timeout=5.0)
        await client.stop_notify(CHAR_UUID)


def main():
    parser = argparse.ArgumentParser(description="Assemble/upload 420Q-N EPD bytecode scripts.")
    parser.add_argument("script", help="Path to human-readable .epd script file")
    parser.add_argument("--script-id", type=int, default=1, help="Expected script ID for printed packets")
    parser.add_argument("--no-crc", action="store_true", help="Omit CRC16 in BEGIN packet")
    parser.add_argument("--physical", action="store_true", help="Include ARM + physical RUN (default: dry-run)")
    parser.add_argument("--upload", metavar="BLE_ADDR", help="Optional BLE address to upload via bleak")
    parser.add_argument("--run", action="store_true", help="When uploading, also execute (never automatic)")
    args = parser.parse_args()

    with open(args.script, "r", encoding="utf-8") as f:
        bytecode = assemble(f.read())

    crc = crc16_ccitt(bytecode)
    print(f"Assembled {len(bytecode)} bytes, CRC16-CCITT = 0x{crc:04X}")
    print(f"HEX: {fmt_hex(bytecode)}")
    print()

    pkts = build_packets(bytecode, script_id=args.script_id, use_crc=not args.no_crc, physical=args.physical)
    print("BLE packets for nRF Connect (service 0x1F10, char 0x1F1F):")
    for label, pkt in pkts:
        print(f"  {label:20s} : {fmt_hex(pkt)}")

    if args.upload:
        if not args.run:
            pkts = [(lbl, p) for (lbl, p) in pkts if not lbl.startswith(("ARM_", "RUN_"))]
        if args.physical and not args.run:
            print("Note: --physical ignored without --run.", file=sys.stderr)
        asyncio.run(ble_upload(args.upload, pkts))


if __name__ == "__main__":
    main()
