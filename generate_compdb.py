
import json
from pathlib import Path

root = Path(__file__).resolve().parent
firmware = root / "Firmware"

includes = [
    str(firmware / "components"),
    str(firmware / "src"),
]

flags = [
    "-x", "c",
    "-std=gnu99",
    "-DCHIP_TYPE=CHIP_TYPE_8258",
    "-funsigned-char",
    "-fshort-enums",
    "-fshort-wchar",
    "-fms-extensions",
    "-include", "stdint.h",
]

database = []

for folder in (firmware / "src", firmware / "components"):
    for path in folder.rglob("*"):
        if path.suffix not in (".c", ".h"):
            continue

        arguments = (
            ["clang"]
            + flags
            + [f"-I{directory}" for directory in includes]
            + ["-fsyntax-only", str(path)]
        )

        database.append({
            "directory": str(firmware),
            "file": str(path),
            "arguments": arguments,
        })

output = root / "compile_commands.json"
output.write_text(json.dumps(database, indent=2))

print(f"Generated {len(database)} entries")
