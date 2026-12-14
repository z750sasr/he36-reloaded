"""Check the partition boundaries and generate the sparse LinkE install image."""

import hashlib
import json
from pathlib import Path
import struct
import sys
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from validate_elf import Elf32, reset_target

FLASH = 0x08000000
APP = 0x08000100
COMMIT = 0x0801DF00
CALIBRATION = 0x0801E000
RECOVERY = 0x08020000
RECOVERY_END = 0x08030000
PAGE = 256
MAGIC = 0x48333641


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def ihex(kind, offset, data):
    record = bytes((len(data), offset >> 8, offset & 255, kind)) + data
    return ":" + (record + bytes((-sum(record) & 255,))).hex().upper()


def package(directory, recovery_elf):
    stub = (directory / "he36_reset_stub.bin").read_bytes()
    app = (directory / "he36_hmk.bin").read_bytes()
    recovery = (directory / "he36_recovery.bin").read_bytes()
    app_meta = json.loads((directory / "he36_hmk.json").read_text())
    require(app_meta["sha256"] == hashlib.sha256(app).hexdigest() and
            app_meta["flash_start"] == APP and all(c["ok"] for c in app_meta["checks"]),
            "Application binary did not pass relocation checks")
    require(stub == struct.pack("<II", 0x080202B7, 0x00028067),
            "Reset stub must jump directly to slow recovery")
    entry = reset_target(app, APP)
    require(0x200 <= len(app) <= COMMIT - APP and len(app) % 4 == 0 and
            entry is not None and APP + 0x1E0 <= entry < APP + len(app) and
            struct.unpack_from("<II", app, 12) == (0x46363348, APP),
            "Application exceeds its partition or has an invalid entry")

    elf = Elf32(str(recovery_elf))
    require(elf.e_entry == RECOVERY and reset_target(recovery, RECOVERY) ==
            elf.symbols.get("handle_reset"), "Invalid recovery reset entry")
    require(0 < len(recovery) <= RECOVERY_END - RECOVERY, "Recovery exceeds its partition")
    require(elf.symbols["_ebss"] <= 0x20005FF8, "Recovery overlaps boot cookie")
    require(elf.symbols["_ram_text_start"] <= elf.symbols["settings_page_operation"] <
            elf.symbols["_ram_text_end"], "Flash operation must execute from SRAM")
    for segment in elf.phdrs:
        if segment["type"] == 1 and segment["filesz"]:
            addr = segment["paddr"]
            size = segment["filesz"]
            require(RECOVERY <= addr < addr + size <= RECOVERY + len(recovery),
                    "Recovery loadable segment outside dedicated slow flash")
            offset = addr - RECOVERY
            file_offset = segment["offset"]
            require(recovery[offset:offset + size] ==
                    elf.data[file_offset:file_offset + size], "Recovery ELF/BIN mismatch")

    commit = struct.pack("<IIII", MAGIC, len(app), zlib.crc32(app),
                         len(app) ^ 0xFFFFFFFF).ljust(PAGE, b"\x00")
    (directory / "he36_app_commit.bin").write_bytes(commit)
    regions = ((FLASH, "he36_reset_stub.bin", stub), (APP, "he36_hmk.bin", app),
               (COMMIT, "he36_app_commit.bin", commit), (RECOVERY, "he36_recovery.bin", recovery))
    require(all(address + len(data) <= CALIBRATION or address >= RECOVERY
                for address, _, data in regions), "Package overlaps the calibration journal")
    lines = []
    upper = None
    for start, name, data in regions:
        for offset in range(0, len(data), 16):
            address = start + offset
            if address >> 16 != upper:
                upper = address >> 16
                lines.append(ihex(4, 0, upper.to_bytes(2, "big")))
            lines.append(ihex(0, address & 65535, data[offset:offset + 16]))
    lines.append(ihex(1, 0, b""))
    (directory / "he36_foundation.hex").write_text("\n".join(lines) + "\n", encoding="ascii")
    manifest = [{"file": name, "start": hex(address), "size": len(data),
                 "sha256": hashlib.sha256(data).hexdigest()} for address, name, data in regions]
    (directory / "he36_foundation.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print("Validated sparse HE36 foundation package")


if __name__ == "__main__":
    package(Path(sys.argv[1]), Path(sys.argv[2]))
