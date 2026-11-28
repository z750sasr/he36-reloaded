#!/usr/bin/env python3
"""Write a memory-utilisation report for one built HE36 image.

The report is generated on every build, next to the image it describes, so the
shape of the firmware in flash and RAM is never an afterthought:

  * how much of the 120 KiB fast-flash region the image uses,
  * that the 8 KiB configuration window below 0x08020000 is untouched,
  * how much of the 352 KiB slow-flash region is used, and what is in it,
  * RAM use and the stack headroom down to the stack floor, and
  * the biggest functions in each flash region, because the measured penalty
    for running from slow flash is about 8x, so *what* moved matters.

It parses the ELF itself, like tools/validate_elf.py, and writes Markdown so the
report reads well in a review as well as in a terminal. Exit status is 0 unless
the ELF cannot be read; layout violations are the validator's job, not this
script's.
"""
from __future__ import annotations

import argparse
import struct
import sys
from typing import Dict, List, Optional, Tuple

FAST_START = 0x0800_0000
CONFIG_START = 0x0801_E000
CONFIG_END = 0x0802_0000
SLOW_START = 0x0802_0000
SLOW_END = 0x0807_8000
RAM_START = 0x2000_0000
RAM_END = 0x2000_8000
STACK_FLOOR = 0x2000_6000
STACK_TOP = 0x2000_7E00
SCAN_WINDOW = (0x2000_7E00, 0x2000_8000)

SHT_SYMTAB = 2
SHT_NOBITS = 8
SHF_ALLOC = 0x2
SHF_EXECINSTR = 0x4
SHF_WRITE = 0x1
STT_FUNC = 2
STT_OBJECT = 1


class Elf:
    """Just enough ELF32 to answer where the bytes ended up."""

    def __init__(self, data: bytes) -> None:
        if data[:4] != b"\x7fELF":
            raise SystemExit("memory_report: not an ELF file")
        if data[4] != 1 or data[5] != 1:
            raise SystemExit("memory_report: expected a 32-bit little-endian ELF")
        self.data = data
        (self.e_shoff,) = struct.unpack_from("<I", data, 0x20)
        (self.e_shentsize,) = struct.unpack_from("<H", data, 0x2E)
        (self.e_shnum,) = struct.unpack_from("<H", data, 0x30)
        (self.e_shstrndx,) = struct.unpack_from("<H", data, 0x32)
        (self.e_phoff,) = struct.unpack_from("<I", data, 0x1C)
        (self.e_phentsize,) = struct.unpack_from("<H", data, 0x2A)
        (self.e_phnum,) = struct.unpack_from("<H", data, 0x2C)
        self.sections = [self._section(i) for i in range(self.e_shnum)]
        self.shstrtab = self.sections[self.e_shstrndx]
        for section in self.sections:
            section["name"] = self._string(self.shstrtab, section["name_off"])

    def load_extent(self) -> int:
        """Span of initialized flash bytes, accounting for relocated entry points."""
        start, end = SLOW_END, FAST_START
        for i in range(self.e_phnum):
            base = self.e_phoff + i * self.e_phentsize
            (p_type, p_offset, _vaddr, p_paddr, p_filesz, _memsz, _flags, _align) = (
                struct.unpack_from("<8I", self.data, base))
            if p_type != 1 or p_filesz == 0:
                continue
            if p_paddr >= FAST_START:
                start = min(start, p_paddr)
                end = max(end, p_paddr + p_filesz)
        return max(0, end - start)

    def _section(self, index: int) -> Dict[str, object]:
        base = self.e_shoff + index * self.e_shentsize
        (name_off, stype, flags, addr, offset, size, link, _info, align, entsize) = (
            struct.unpack_from("<10I", self.data, base))
        return {
            "name_off": name_off,
            "type": stype,
            "flags": flags,
            "addr": addr,
            "offset": offset,
            "size": size,
            "link": link,
            "align": align,
            "entsize": entsize,
            "name": "",
        }

    def _string(self, section: Dict[str, object], offset: int) -> str:
        start = int(section["offset"]) + offset
        end = self.data.index(b"\x00", start)
        return self.data[start:end].decode("ascii", "replace")

    def symbols(self) -> List[Dict[str, object]]:
        out: List[Dict[str, object]] = []
        for section in self.sections:
            if int(section["type"]) != SHT_SYMTAB:
                continue
            strtab = self.sections[int(section["link"])]
            count = int(section["size"]) // 16
            for i in range(count):
                base = int(section["offset"]) + i * 16
                (name_off, value, size, info, _other, shndx) = struct.unpack_from(
                    "<IIIBBH", self.data, base)
                name = self._string(strtab, name_off)
                if not name:
                    continue
                out.append({
                    "name": name,
                    "value": value,
                    "size": size,
                    "type": info & 0xF,
                    "section": shndx,
                })
        return out


def region_of(addr: int) -> str:
    if FAST_START <= addr < CONFIG_START:
        return "fast flash"
    if CONFIG_START <= addr < CONFIG_END:
        return "config window"
    if SLOW_START <= addr < SLOW_END:
        return "slow flash"
    if RAM_START <= addr < RAM_END:
        return "ram"
    return "outside"


def kib(value: int) -> str:
    return f"{value:,} B ({value / 1024.0:.2f} KiB)"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--elf", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--bin-size", type=int, default=0,
                        help="size of the raw image (default: derived from the program headers)")
    parser.add_argument("--image", default="", help="image name, for the title")
    args = parser.parse_args()

    with open(args.elf, "rb") as handle:
        elf = Elf(handle.read())

    allocated = [s for s in elf.sections
                 if int(s["flags"]) & SHF_ALLOC and int(s["size"]) > 0]

    used: Dict[str, int] = {"fast flash": 0, "slow flash": 0, "config window": 0, "ram": 0}
    rows: List[Tuple[str, int, int, int, str, str]] = []
    for section in allocated:
        addr = int(section["addr"])
        size = int(section["size"])
        where = region_of(addr)
        # .data is linked to run from RAM but is *stored* in flash, and the flash
        # footprint is what a programming budget cares about, so count the bytes
        # against the region they are loaded from.
        load_where = where
        if where == "ram" and int(section["type"]) != SHT_NOBITS:
            load_where = "fast flash"
        if section["name"] == ".rgb_effects":
            # The browser BIN includes a staging copy at its load address and
            # the application runs it from slow flash after boot provisioning.
            load_where = "fast flash"
            used["slow flash"] += size
        rows.append((str(section["name"]), addr, size, int(section["flags"]), where, load_where))
        used[load_where] = used.get(load_where, 0) + size

    # Symbols, grouped by the region their section lives in.
    per_region: Dict[str, List[Tuple[int, str]]] = {"fast flash": [], "slow flash": [], "ram": []}
    for symbol in elf.symbols():
        kind = int(symbol["type"])
        if kind not in (STT_FUNC, STT_OBJECT) or int(symbol["size"]) == 0:
            continue
        where = region_of(int(symbol["value"]))
        if where in per_region:
            per_region[where].append((int(symbol["size"]), str(symbol["name"])))

    static_ram = sum(size for _, addr, size, _, where, _ in rows
                     if where == "ram" and addr < STACK_FLOOR)
    stack_headroom = STACK_FLOOR - RAM_START - static_ram

    fast_used = used["fast flash"]
    fast_capacity = CONFIG_START - FAST_START
    slow_used = used["slow flash"]
    settings_start = next((int(s["value"]) for s in elf.symbols()
                           if s["name"] == "__settings_start"), SLOW_END - 16 * 1024)
    slow_capacity = settings_start - SLOW_START

    lines: List[str] = []
    title = args.image or args.elf.rsplit("/", 1)[-1]
    lines.append(f"# Memory utilisation - {title}")
    lines.append("")
    lines.append(f"Generated by `tools/memory_report.py` from `{args.elf.rsplit(chr(47), 1)[-1]}`.")
    bin_size = args.bin_size or elf.load_extent()
    if bin_size:
        lines.append(f"Raw image: **{kib(bin_size)}**.")
    lines.append("")
    lines.append("## Regions")
    lines.append("")
    lines.append("| Region | Range | Used | Capacity | Free |")
    lines.append("| --- | --- | ---: | ---: | ---: |")
    lines.append("| Fast flash (code + constants) | `0x08000000`-`0x0801DFFF` | "
                 f"{kib(fast_used)} | {kib(fast_capacity)} | "
                 f"{kib(fast_capacity - fast_used)} |")
    lines.append("| Configuration window (reserved) | `0x0801E000`-`0x0801FFFF` | "
                 f"{kib(used['config window'])} | {kib(CONFIG_END - CONFIG_START)} | "
                 f"{kib(CONFIG_END - CONFIG_START - used['config window'])} |")
    lines.append(f"| Slow flash (assets, cold code) | `0x08020000`-`0x{settings_start - 1:08X}` | "
                 f"{kib(slow_used)} | {kib(slow_capacity)} | "
                 f"{kib(slow_capacity - slow_used)} |")
    lines.append(f"| Slow flash (settings slots) | `0x{settings_start:08X}`-`0x08077FFF` | "
                 f"{kib(0)} in image | {kib(SLOW_END - settings_start)} | reserved |")
    lines.append("| SRAM (static) | `0x20000000`-`0x20005FFF` | "
                 f"{kib(static_ram)} | {kib(STACK_FLOOR - RAM_START)} | "
                 f"{kib(stack_headroom)} |")
    lines.append("")
    lines.append(f"Stack grows down from `0x{STACK_TOP:08X}` and must stop above "
                 f"`0x{STACK_FLOOR:08X}`. The {kib(SCAN_WINDOW[1] - SCAN_WINDOW[0])} "
                 f"above the stack top is fixed debug memory: the key-scan window at "
                 f"`0x{SCAN_WINDOW[0]:08X}` and the mailbox at "
                 f"`0x{SCAN_WINDOW[0] + 0x100:08X}`, out of reach of any stack frame.")
    lines.append("")
    lines.append("## Sections")
    lines.append("")
    lines.append("| Section | Address | Size | Region | Kind |")
    lines.append("| --- | --- | ---: | --- | --- |")
    for name, addr, size, flags, where, load_where in sorted(rows, key=lambda r: r[1]):
        kind = "code" if flags & SHF_EXECINSTR else ("data" if flags & SHF_WRITE else "rodata")
        if name == ".rgb_effects":
            kind += ", provisioned at boot from fast flash"
        elif load_where != where:
            kind += f", loaded from {load_where}"
        lines.append(f"| `{name}` | `0x{addr:08X}` | {kib(size)} | {where} | {kind} |")
    lines.append("")

    for where, limit in (("fast flash", 10), ("slow flash", 6), ("ram", 6)):
        entries = sorted(per_region[where], reverse=True)[:limit]
        if not entries:
            if where == "slow flash":
                lines.append("## Slow flash contents")
                lines.append("")
                lines.append("Nothing is linked into slow flash yet. That is the intended state: "
                             "the latency-critical path must live in fast flash, and the "
                             "measured penalty for running from the slow array is roughly "
                             "8x (see `docs/MEMORY_MAP.md`).")
                lines.append("")
            continue
        lines.append(f"## Largest symbols in {where}")
        lines.append("")
        lines.append("| Symbol | Size |")
        lines.append("| --- | ---: |")
        for size, name in entries:
            lines.append(f"| `{name}` | {kib(size)} |")
        lines.append("")

    lines.append("## Reading this report")
    lines.append("")
    lines.append("- Everything the keyboard does per keystroke (scan ISR, ADC pass, "
                 "filtering, Rapid Trigger, USB polling) must stay in **fast flash** and "
                 "in SRAM.")
    lines.append("- `.slow_text` / `.slow_rodata` are for cold code and bulk assets only. "
                 "Move something there when fast flash fills up, never before.")
    lines.append("- The configuration window is reserved for settings records; no "
                 "section may be placed there.")
    lines.append("")

    with open(args.out, "w", encoding="utf-8", newline="\n") as handle:
        handle.write("\n".join(lines))

    print(f"memory: {title}: fast {fast_used}/{fast_capacity} B, "
          f"slow {slow_used}/{slow_capacity} B, sram {static_ram} B, "
          f"stack headroom {stack_headroom} B")
    return 0


if __name__ == "__main__":
    sys.exit(main())
