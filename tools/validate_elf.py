#!/usr/bin/env python3
"""Static validation of a built HE36 firmware image.

This script is the last line of defence between a build and a debug probe. It
parses the ELF itself (no external Python packages), cross-checks the linker
layout against the memory map documented in docs/MEMORY_MAP.md, verifies that
the reset entry and the 104-slot vector table really contain what the boot ROM
and the CPU expect, and refuses to bless an image that violates any invariant.

Exit status 0 means every check passed; 1 means at least one check failed.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import struct
import sys
import zlib
from typing import Any, Dict, List, Optional

FLASH_START = 0x0800_0000
FLASH_END = 0x0802_0000
CONFIG_START = 0x0801_E000          # reserved for configuration records
SLOW_FLASH_START = 0x0802_0000
SLOW_FLASH_END = 0x0807_8000
SETTINGS_FLASH_START = 0x0807_4000
RAM_START = 0x2000_0000
RAM_END = 0x2000_8000
STACK_FLOOR = 0x2000_6000
SCAN_ADDR = 0x2000_7E00             # fixed key-scan window, above the stack
SCAN_SIZE = 256
MAILBOX_ADDR = 0x2000_7F00
MAILBOX_SIZE = 256
VECTOR_SLOTS = 104
VECTOR_BYTES = VECTOR_SLOTS * 4
FLASHPROBE_WRITER_SYMBOLS = (
    "he36_flash_erase_sector", "he36_flash_erase_page",
    "he36_flash_program", "he36_store_save",
)
# The stack must stop below the fixed SCAN window, not below the mailbox: a
# stack that started at MAILBOX_ADDR would write into 0x20007E00.. on its very
# first frame and silently corrupt the live scan block.
STACK_TOP = SCAN_ADDR

SHT_SYMTAB = 2
SHF_ALLOC = 0x2
SHF_EXECINSTR = 0x4
PT_LOAD = 1

REQUIRED_SYMBOLS = [
    "_start", "_estack", "_vector_base", "_data_lma", "_data_vma", "_edata",
    "_sbss", "_ebss", "__global_pointer$", "SystemInit", "main",
    "Default_Handler", "he36_fault_record", "handle_reset",
]


class Checker:
    def __init__(self) -> None:
        self.results: List[Dict[str, Any]] = []

    def check(self, name: str, ok: bool, detail: str = "") -> None:
        self.results.append({"check": name, "ok": bool(ok), "detail": detail})

    @property
    def failures(self) -> List[Dict[str, Any]]:
        return [r for r in self.results if not r["ok"]]


class Elf32:
    def __init__(self, path: str) -> None:
        with open(path, "rb") as fh:
            self.data = fh.read()
        if self.data[:4] != b"\x7fELF":
            raise ValueError("not an ELF file")
        if self.data[4] != 1 or self.data[5] != 1:
            raise ValueError("expected a 32-bit little-endian ELF")
        hdr = struct.unpack_from("<HHIIIIIHHHHHH", self.data, 16)
        (self.e_type, self.e_machine, self.e_version, self.e_entry, self.e_phoff,
         self.e_shoff, self.e_flags, self.e_ehsize, self.e_phentsize,
         self.e_phnum, self.e_shentsize, self.e_shnum, self.e_shstrndx) = hdr
        self.phdrs = []
        for i in range(self.e_phnum):
            off = self.e_phoff + i * self.e_phentsize
            vals = struct.unpack_from("<IIIIIIII", self.data, off)
            self.phdrs.append(dict(zip(
                ("type", "offset", "vaddr", "paddr", "filesz", "memsz",
                 "flags", "align"), vals)))
        self.shdrs = []
        for i in range(self.e_shnum):
            off = self.e_shoff + i * self.e_shentsize
            vals = struct.unpack_from("<IIIIIIIIII", self.data, off)
            sh = dict(zip(("name", "type", "flags", "addr", "offset", "size",
                           "link", "info", "addralign", "entsize"), vals))
            sh["name_str"] = ""
            self.shdrs.append(sh)
        if self.e_shnum and self.e_shstrndx < self.e_shnum:
            strtab = self.shdrs[self.e_shstrndx]
            base = strtab["offset"]
            for sh in self.shdrs:
                end = self.data.index(b"\0", base + sh["name"])
                sh["name_str"] = self.data[base + sh["name"]:end].decode(errors="replace")
        self.symbols: Dict[str, int] = {}
        # Symbol sizes are needed for data objects whose extent is not a section
        # (the HID report descriptor is one), so keep st_size alongside st_value.
        self.symbol_sizes: Dict[str, int] = {}
        for sh in self.shdrs:
            if sh["type"] != SHT_SYMTAB or sh["entsize"] != 16:
                continue
            count = sh["size"] // 16
            strtab = self.shdrs[sh["link"]]
            sbase = strtab["offset"]
            for i in range(count):
                off = sh["offset"] + i * 16
                st_name, st_value, _size, st_info, _other, _shndx = \
                    struct.unpack_from("<IIIBBH", self.data, off)
                end = self.data.index(b"\0", sbase + st_name)
                name = self.data[sbase + st_name:end].decode(errors="replace")
                if name and st_value and name not in self.symbols:
                    self.symbols[name] = st_value
                    self.symbol_sizes[name] = _size

    def section(self, name: str) -> Optional[Dict[str, Any]]:
        for sh in self.shdrs:
            if sh["name_str"] == name:
                return sh
        return None

    def section_bytes(self, name: str) -> bytes:
        sh = self.section(name)
        if sh is None:
            return b""
        return self.data[sh["offset"]:sh["offset"] + sh["size"]]


def reset_target(code: bytes, pc: int) -> Optional[int]:
    """Decode the required LUI t0 / ADDI t0,t0 / JALR zero,t0 trampoline.

    Checking the exact instructions rejects PC-relative jumps and linker
    relaxation, which can work at 0x08000000 but break through the reset alias.
    """
    if len(code) < 12:
        return None
    lui, addi, jalr = struct.unpack_from("<III", code)
    if (lui & 0xFFF) != 0x2B7 or (addi & 0xFFFFF) != 0x28293 or jalr != 0x28067:
        return None
    low = addi >> 20
    if low & 0x800:
        low -= 0x1000
    return (((lui & 0xFFFFF000) + low) & 0xFFFFFFFF) & ~1


HID_INPUT_REPORT_LEN = 8       # boot keyboard report: modifiers, 0, 6 codes
HID_FEATURE_REPORT_LEN = 63   # HE36_VDIAG_REPORT_LEN, the diagnostic report
HID_VENDOR_USAGE_PAGE = 0xFF00
LIBHMK_KEYBOARD_INPUT_BITS = 28 * 8  # modifiers + padding + 20-byte NKRO bitmap
LIBHMK_GENERIC_INPUT_BITS = 64       # system, consumer and mouse reports
LIBHMK_RAW_REPORT_BITS = 64 * 8      # 64-byte raw HID input/output
LIBHMK_RAW_USAGE_PAGE = 0xFFAB


def hid_items(code: bytes) -> List[Any]:
    """Split a HID report descriptor into (prefix byte, payload) items."""
    items: List[Any] = []
    i = 0
    while i < len(code):
        prefix = code[i]
        if prefix == 0xFE:
            raise ValueError("long item in the report descriptor")
        n = (0, 1, 2, 4)[prefix & 0x03]
        if i + 1 + n > len(code):
            raise ValueError(f"item at {i} claims {n} payload bytes past the end")
        items.append((prefix, code[i + 1:i + 1 + n]))
        i += 1 + n
    return items


def hid_report_layout(code: bytes) -> Dict[str, Any]:
    """Summarise the reports a HID report descriptor declares."""
    report_size = 0
    report_count = 0
    depth = 0
    min_depth = 0
    current_report_id = 0
    reports: List[Dict[str, Any]] = []
    report_ids: List[int] = []
    usage_pages: List[int] = []
    main_types = {0x80: "input", 0x90: "output", 0xB0: "feature"}
    for prefix, data in hid_items(code):
        tag = prefix & 0xFC
        value = int.from_bytes(data, "little")
        if tag == 0x74:
            report_size = value
        elif tag == 0x94:
            report_count = value
        elif tag == 0x84:
            current_report_id = value
            report_ids.append(value)
        elif tag == 0x04:
            usage_pages.append(value)
        elif tag == 0xA0:
            depth += 1
        elif tag == 0xC0:
            depth -= 1
            min_depth = min(min_depth, depth)
        elif tag in main_types:
            # HID report size is in bits; the field grouping inside one report
            # is free, so only the per-type total is an invariant.
            reports.append({"type": main_types[tag],
                            "report_id": current_report_id,
                            "bits": report_size * report_count})
    return {
        "reports": reports,
        "report_ids": report_ids,
        "usage_pages": usage_pages,
        "depth_ok": depth == 0 and min_depth >= 0,
        "min_depth": min_depth,
    }


def read_report_descriptor(c: Checker, elf: Elf32, image: bytes,
                           name: str) -> Optional[bytes]:
    """Read one report descriptor out of the built image, by symbol name."""
    if name not in elf.symbols:
        c.check(f"usb.{name}", False, "image links no such descriptor")
        return None
    addr = elf.symbols[name]
    size = elf.symbol_sizes.get(name, 0)
    c.check(f"usb.{name}.address", FLASH_START <= addr < FLASH_END,
            f"{name} at 0x{addr:08x}")
    if not (FLASH_START <= addr < FLASH_END) or size == 0:
        c.check(f"usb.{name}.readable", False, f"cannot read it (size={size})")
        return None
    off = addr - FLASH_START
    code = image[off:off + size]
    c.check(f"usb.{name}.readable", len(code) == size,
            f"read {len(code)} of {size} bytes from the binary")
    return code


def check_flashprobe_inert(c: Checker, elf: Elf32) -> None:
    """Reject diagnostic probe ELFs that link known production write entry points."""
    linked = [name for name in FLASHPROBE_WRITER_SYMBOLS if name in elf.symbols]
    c.check("flashprobe.no_writer_symbols", not linked,
            f"linked writer symbols: {linked}" if linked else "no known flash/store writers linked")


def check_rgb_layout(c: Checker, elf: Elf32, brightness_experiment: bool = False) -> None:
    """A linked RGB transport must keep DMA data in SRAM and hot code fast."""
    if "he36_led_poll" not in elf.symbols:
        return
    for name, expected in (("s_key_dma", 40 * 12), ("s_bar_dma", 5 * 24 + 2)):
        addr = elf.symbols.get(name, 0)
        size = elf.symbol_sizes.get(name, 0)
        c.check(f"rgb.{name}.sram", 0x20000000 <= addr and addr + size <= STACK_FLOOR,
                f"{name} at 0x{addr:08x}, size {size}")
        c.check(f"rgb.{name}.size", size == expected, f"{size} bytes (expect {expected})")
        c.check(f"rgb.{name}.alignment", addr % 4 == 0, f"0x{addr:08x}")
    encoders = (("he36_led_finalize", "he36_led_encode_final_pwm", "he36_led_encode_final_spi")
                if brightness_experiment else ("he36_led_encode_pixel",))
    for name in ("he36_led_poll", *encoders):
        addr = elf.symbols.get(name, 0)
        size = elf.symbol_sizes.get(name, 0)
        c.check(f"rgb.{name}.fast", FLASH_START <= addr and addr + size <= CONFIG_START,
                f"{name} at 0x{addr:08x}, size {size}")


def check_libhmk_report_descriptors(c: Checker, elf: Elf32, image: bytes) -> None:
    """Check the three linked libhmk HID reports from the final firmware image."""
    names = {
        "keyboard": "desc_keyboard_report",
        "generic": "desc_hid_report",
        "raw": "desc_raw_hid_report",
    }
    layouts: Dict[str, Any] = {}

    for label, name in names.items():
        code = read_report_descriptor(c, elf, image, name)
        if code is None:
            continue
        try:
            layout = hid_report_layout(code)
        except ValueError as exc:
            c.check(f"usb.libhmk.{label}.parse", False, str(exc))
            continue
        layouts[label] = layout
        c.check(f"usb.libhmk.{label}.parse", True, f"{len(code)} bytes of items")
        c.check(f"usb.libhmk.{label}.collections", layout["depth_ok"],
                f"min collection depth {layout['min_depth']}")

    def bits_of(label: str, kind: str) -> int:
        layout = layouts.get(label)
        if layout is None:
            return -1
        return sum(r["bits"] for r in layout["reports"] if r["type"] == kind)

    keyboard = layouts.get("keyboard", {})
    c.check("usb.libhmk.keyboard_input",
            bits_of("keyboard", "input") == LIBHMK_KEYBOARD_INPUT_BITS,
            f"keyboard input {bits_of('keyboard', 'input')} bits "
            f"(expect {LIBHMK_KEYBOARD_INPUT_BITS}; 28-byte NKRO report)")
    c.check("usb.libhmk.keyboard_output",
            bits_of("keyboard", "output") == 8,
            f"keyboard LED output {bits_of('keyboard', 'output')} bits (expect 8)")
    c.check("usb.libhmk.keyboard_no_feature",
            bits_of("keyboard", "feature") == 0,
            f"keyboard feature {bits_of('keyboard', 'feature')} bits (expect 0)")
    c.check("usb.libhmk.keyboard_usage_page",
            0x07 in keyboard.get("usage_pages", []),
            f"keyboard usage pages: {keyboard.get('usage_pages', [])}")
    c.check("usb.libhmk.keyboard_no_report_ids",
            not keyboard.get("report_ids", []),
            f"keyboard report ids: {keyboard.get('report_ids', [])}")

    generic = layouts.get("generic", {})
    c.check("usb.libhmk.generic_input",
            bits_of("generic", "input") == LIBHMK_GENERIC_INPUT_BITS,
            f"generic HID input {bits_of('generic', 'input')} bits "
            f"(expect {LIBHMK_GENERIC_INPUT_BITS})")
    generic_input_by_id: Dict[int, int] = {}
    for report in generic.get("reports", []):
        if report["type"] == "input":
            report_id = int(report["report_id"])
            generic_input_by_id[report_id] = (
                generic_input_by_id.get(report_id, 0) + int(report["bits"]))
    expected_generic_reports = {1: 8, 2: 16, 3: 40}
    c.check("usb.libhmk.generic_report_ids",
            generic.get("report_ids", []) == [1, 2, 3],
            f"generic HID report ids: {generic.get('report_ids', [])}")
    c.check("usb.libhmk.generic_report_layout",
            generic_input_by_id == expected_generic_reports,
            f"generic HID input bits by report id: {generic_input_by_id} "
            f"(expect {expected_generic_reports})")
    c.check("usb.libhmk.generic_no_output_or_feature",
            bits_of("generic", "output") == 0
            and bits_of("generic", "feature") == 0,
            "generic HID output/feature bits: "
            f"{bits_of('generic', 'output')}/{bits_of('generic', 'feature')} (expect 0/0)")

    raw = layouts.get("raw", {})
    c.check("usb.libhmk.raw_input",
            bits_of("raw", "input") == LIBHMK_RAW_REPORT_BITS,
            f"raw HID input {bits_of('raw', 'input')} bits "
            f"(expect {LIBHMK_RAW_REPORT_BITS})")
    c.check("usb.libhmk.raw_output",
            bits_of("raw", "output") == LIBHMK_RAW_REPORT_BITS,
            f"raw HID output {bits_of('raw', 'output')} bits "
            f"(expect {LIBHMK_RAW_REPORT_BITS})")
    c.check("usb.libhmk.raw_no_feature",
            bits_of("raw", "feature") == 0,
            f"raw HID feature {bits_of('raw', 'feature')} bits (expect 0)")
    c.check("usb.libhmk.raw_usage_page",
            LIBHMK_RAW_USAGE_PAGE in raw.get("usage_pages", []),
            "raw HID usage pages: "
            + str([hex(p) for p in raw.get("usage_pages", [])]))
    c.check("usb.libhmk.raw_no_report_ids",
            not raw.get("report_ids", []),
            f"raw HID report ids: {raw.get('report_ids', [])}")


def check_report_descriptor(c: Checker, elf: Elf32, image: bytes) -> None:
    """Verify the HID descriptors in the built image, not merely the source.

    A malformed descriptor can still leave a device visible but unusable. Parse
    the linked bytes so descriptor regressions fail the same build that creates
    the image.
    """
    libhmk_names = ("desc_keyboard_report", "desc_hid_report",
                    "desc_raw_hid_report")
    if any(name in elf.symbols for name in libhmk_names):
        check_libhmk_report_descriptors(c, elf, image)
        return

    if ("he36_hid_report_desc" not in elf.symbols
            and "he36_hid_vendor_desc" not in elf.symbols):
        # Images without USB (the probe images) have no descriptors to check;
        # that is not a pass, it is simply not this check's subject.
        c.check("usb.report_descriptor", True, "image carries no USB descriptors")
        return

    keyboard = read_report_descriptor(c, elf, image, "he36_hid_report_desc")
    vendor = read_report_descriptor(c, elf, image, "he36_hid_vendor_desc")

    layouts: Dict[str, Any] = {}
    for label, code in (("keyboard", keyboard), ("vendor", vendor)):
        if code is None:
            continue
        try:
            layout = hid_report_layout(code)
        except ValueError as exc:
            c.check(f"usb.{label}.parse", False, str(exc))
            continue
        layouts[label] = layout
        c.check(f"usb.{label}.parse", True, f"{len(code)} bytes of items")
        c.check(f"usb.{label}.collections", layout["depth_ok"],
                f"min collection depth {layout['min_depth']}")
        c.check(f"usb.{label}.no_report_ids", not layout["report_ids"],
                f"report ids: {layout['report_ids']}")

    def bits_of(label: str, kind: str) -> int:
        layout = layouts.get(label)
        if layout is None:
            return -1
        return sum(r["bits"] for r in layout["reports"] if r["type"] == kind)

    c.check("usb.keyboard_report",
            bits_of("keyboard", "input") == HID_INPUT_REPORT_LEN * 8,
            f"keyboard input {bits_of('keyboard', 'input')} bits"
            f" (expect {HID_INPUT_REPORT_LEN * 8})")
    c.check("usb.keyboard_no_extra_reports",
            bits_of("keyboard", "feature") == 0,
            f"keyboard feature {bits_of('keyboard', 'feature')} bits"
            " (the diagnostic report must not ride on the keyboard interface)")
    c.check("usb.vendor_input_report",
            bits_of("vendor", "input") == 8,
            f"vendor input {bits_of('vendor', 'input')} bits"
            " (one inert byte: a collection with no input or output report at"
            " all is refused by the Windows HID parser)")
    c.check("usb.vendor_feature_report",
            bits_of("vendor", "feature") == HID_FEATURE_REPORT_LEN * 8,
            f"vendor feature {bits_of('vendor', 'feature')} bits"
            f" (expect {HID_FEATURE_REPORT_LEN * 8})")
    c.check("usb.vendor_usage_page",
            HID_VENDOR_USAGE_PAGE in layouts.get("vendor", {}).get("usage_pages", []),
            "usage pages: " + str([hex(p) for p in
                                   layouts.get("vendor", {}).get("usage_pages", [])]))


def human(n: int) -> str:
    return f"{n} bytes ({n / 1024:.1f} KiB)"


def main() -> int:
    global FLASH_START, CONFIG_START, SETTINGS_FLASH_START
    ap = argparse.ArgumentParser()
    ap.add_argument("--elf", required=True)
    ap.add_argument("--bin", required=True)
    ap.add_argument("--manifest", default=None)
    ap.add_argument("--no-scan", action="store_true",
                    help="image does not link the Hall scan block (USB test image)")
    ap.add_argument("--flashprobe-inert", action="store_true",
                    help="require known flash/store write entry points to be absent")
    ap.add_argument("--settings-journal", action="store_true",
                    help="require the bounded, SRAM-resident settings writer")
    ap.add_argument("--foundation-app", action="store_true")
    ap.add_argument("--rgb-effects", action="store_true")
    ap.add_argument("--rgb-brightness-experiment", action="store_true")
    ap.add_argument("--per-key-calibration", action="store_true")
    ap.add_argument("--calibration-writes", action="store_true")
    args = ap.parse_args()
    if args.foundation_app:
        FLASH_START = 0x08000100
        CONFIG_START = 0x0801DF00
    if args.rgb_effects:
        SETTINGS_FLASH_START = 0x08064000

    c = Checker()
    try:
        elf = Elf32(args.elf)
    except Exception as exc:  # noqa: BLE001 - report any parse failure
        print(f"FAIL: cannot parse ELF: {exc}")
        return 1

    with open(args.bin, "rb") as fh:
        image = fh.read()

    c.check("elf.type", elf.e_type == 2, f"e_type={elf.e_type} (expect ET_EXEC=2)")
    c.check("elf.machine", elf.e_machine == 243, f"e_machine={elf.e_machine} (expect RISC-V=243)")

    # ---- reset path ----------------------------------------------------
    entry = elf.e_entry
    c.check("entry.address", entry == FLASH_START, f"entry=0x{entry:08x}")
    c.check("entry.symbol", elf.symbols.get("_start") == FLASH_START,
            f"_start=0x{elf.symbols.get('_start', 0):08x}")

    init = elf.section(".init")
    c.check("reset.section", init is not None and init["addr"] == FLASH_START,
            "no .init section" if init is None else f".init at 0x{init['addr']:08x}")
    for reset_pc in (0, FLASH_START):
        target = reset_target(image, reset_pc)
        c.check(f"reset.absolute_from_{reset_pc:08x}",
                target is not None and target == elf.symbols.get("handle_reset"),
                f"target={target!r}, handle_reset={elf.symbols.get('handle_reset')!r}")
    if init is not None:
        c.check("reset.bin_matches_elf",
                image[:init["size"]] == elf.section_bytes(".init"),
                "binary begins with the complete .init trampoline")

    # ---- vector table --------------------------------------------------
    vec = elf.section(".vector")
    vec_bytes = elf.section_bytes(".vector")
    c.check("vector.present", vec is not None and len(vec_bytes) == VECTOR_BYTES,
            f"size={len(vec_bytes)} (expect {VECTOR_BYTES})")
    if vec is not None and len(vec_bytes) == VECTOR_BYTES:
        c.check("vector.alignment", vec["addr"] % 64 == 0, f"addr=0x{vec['addr']:08x}")
        words = list(struct.unpack("<" + "I" * VECTOR_SLOTS, vec_bytes))
        if init is not None:
            expected = (init["addr"] + init["size"] + 63) // 64 * 64
            c.check("vector.image_offset", vec["addr"] == expected,
                    f"vector at 0x{vec['addr']:08x} (expect 0x{expected:08x})")
        c.check("vector.slot0_stack", words[0] == STACK_TOP,
                f"slot0=0x{words[0]:08x} (expect 0x{STACK_TOP:08x})")
        bad = [i for i in range(2, VECTOR_SLOTS)
               if not (FLASH_START <= words[i] < CONFIG_START)]
        c.check("vector.handlers_in_flash", not bad,
                f"slots out of flash: {bad[:8]}" if bad else "all 102 slots point into fast flash")
        c.check("vector.core_slots", words[3] != 0 and words[12] != 0,
                f"HardFault=0x{words[3]:08x} SysTick=0x{words[12]:08x}")
        if vec["addr"] >= FLASH_START:
            off = vec["addr"] - FLASH_START
            c.check("vector.bin_matches_elf", image[off:off + VECTOR_BYTES] == vec_bytes,
                    "binary copy matches the .vector section")

    # ---- USB report descriptor -----------------------------------------
    check_report_descriptor(c, elf, image)
    check_rgb_layout(c, elf, args.rgb_brightness_experiment)
    if args.flashprobe_inert:
        check_flashprobe_inert(c, elf)

    # ---- sections and regions -----------------------------------------
    alloc = [sh for sh in elf.shdrs if (sh["flags"] & SHF_ALLOC) and sh["size"] > 0]
    flash_sections = [sh for sh in alloc if FLASH_START <= sh["addr"] < FLASH_END]
    ram_sections = [sh for sh in alloc if RAM_START <= sh["addr"] < RAM_END]
    outside = [sh for sh in alloc
               if not (FLASH_START <= sh["addr"] < FLASH_END)
               and not (RAM_START <= sh["addr"] < RAM_END)
               and not (args.rgb_effects and sh["name_str"] == ".rgb_effects")]
    c.check("sections.mapped", not outside,
            f"outside regions: {[s['name_str'] for s in outside]}")

    over_config = [sh for sh in flash_sections if sh["addr"] + sh["size"] > CONFIG_START]
    c.check("sections.flash_region", not over_config,
            f"overruns config window: {[(s['name_str'], hex(s['addr'])) for s in over_config]}")

    # The configuration window is reserved for settings records. Nothing may be
    # *placed* there, and no loadable segment may cover it either, or a future
    # flash of the firmware would silently overwrite the user's settings.
    in_config = [sh for sh in alloc
                 if CONFIG_START <= sh["addr"] < SLOW_FLASH_END
                 and sh["addr"] + sh["size"] > CONFIG_START
                 and sh["addr"] < CONFIG_START + 0x2000]
    c.check("sections.config_window_free", not in_config,
            f"sections inside the settings window: {[(s['name_str'], hex(s['addr'])) for s in in_config]}")

    # Slow-flash sections are optional, but if present they must be wholly inside
    # the slow array: a section that starts there and runs past the end would be
    # written to addresses that may not exist.
    slow_sections = [sh for sh in alloc if sh["name_str"].startswith(".slow_")]
    slow_ok = [sh for sh in slow_sections
               if SLOW_FLASH_START <= sh["addr"] and sh["addr"] + sh["size"] <= SETTINGS_FLASH_START]
    c.check("sections.slow_flash_region", len(slow_ok) == len(slow_sections),
            f"{len(slow_sections)} slow-flash section(s), "
            f"outside the array: {[(s['name_str'], hex(s['addr'])) for s in slow_sections if s not in slow_ok]}")

    def above_stack_ok(name: str, addr: int, size: int) -> bool:
        """The scan block and the mailbox live above the stack on purpose."""
        if name.startswith(".noinit") or name == ".scan":
            return SCAN_ADDR <= addr and addr + size <= MAILBOX_ADDR + MAILBOX_SIZE
        return addr + size <= STACK_FLOOR

    over_stack = [sh for sh in ram_sections
                  if not above_stack_ok(sh["name_str"], sh["addr"], sh["size"])]
    c.check("sections.ram_below_stack", not over_stack,
            f"overruns stack floor: {[(s['name_str'], hex(s['addr'])) for s in over_stack]}")

    scan = [sh for sh in ram_sections if sh["name_str"] == ".scan"]
    if args.no_scan:
        # An image built without the sensor module legitimately has no .scan
        # block; the window is then required to stay unused.
        c.check("scan.absent", not scan, "unexpected .scan block")
    else:
        c.check("scan.placement", len(scan) == 1 and scan[0]["addr"] == SCAN_ADDR,
                "missing .scan block" if not scan else f"at 0x{scan[0]['addr']:08x}")
        if scan:
            c.check("scan.size", scan[0]["size"] <= SCAN_SIZE,
                    f"size={scan[0]['size']} (window is {SCAN_SIZE})")

    noinit = [sh for sh in ram_sections if s_name_is_noinit(sh)]
    c.check("mailbox.placement", len(noinit) == 1 and noinit[0]["addr"] == MAILBOX_ADDR,
            "missing .noinit mailbox" if not noinit else f"at 0x{noinit[0]['addr']:08x}")
    if noinit:
        c.check("mailbox.size", noinit[0]["size"] <= MAILBOX_SIZE,
                f"size={noinit[0]['size']} (window is {MAILBOX_SIZE})")

    exec_ram = [sh for sh in ram_sections if sh["flags"] & SHF_EXECINSTR]
    if args.settings_journal:
        writer = elf.section(".ram_text")
        writer_lma = elf.symbols.get("_ram_text_lma", 0)
        writer_entry = elf.symbols.get("settings_page_operation", 0)
        c.check("sections.settings_writer",
                writer is not None and exec_ram == [writer]
                and writer["addr"] == RAM_START and 0 < writer["size"] <= 1024
                and RAM_START <= writer_entry < RAM_START + writer["size"]
                and FLASH_START < writer_lma < CONFIG_START
                and writer_lma + writer["size"] <= CONFIG_START
                and writer_lma - FLASH_START + writer["size"] <= len(image)
                and image[writer_lma - FLASH_START :
                          writer_lma - FLASH_START + writer["size"]]
                == elf.section_bytes(".ram_text"),
                "only the copied settings writer may occupy the first 1 KiB of SRAM")
        c.check("symbols.settings_command",
                "he36_settings_command" in elf.symbols,
                "raw HID save command is linked into the candidate")
        c.check("symbols.settings_partition",
                elf.symbols.get("__settings_start") == SETTINGS_FLASH_START
                and elf.symbols.get("__settings_end") == SLOW_FLASH_END,
                "journal uses the reserved settings partition in slow flash")
    else:
        c.check("sections.wxor", not exec_ram,
                f"executable RAM sections: {[sh['name_str'] for sh in exec_ram]}")

    if args.per_key_calibration:
        c.check("symbols.calibration_partition",
                elf.symbols.get("__calibration_start") == 0x0801E000 and
                elf.symbols.get("__calibration_end") == 0x08020000 and
                CONFIG_START == 0x0801DF00,
                "8 KiB calibration window follows the dedicated app commit page")
        c.check("symbols.calibration_writer",
                ("he36_flash_calibration_page" in elf.symbols) == args.calibration_writes and
                not any(name in elf.symbols for name in ("he36_store_save", "he36_store_erase")),
                "calibration writer matches the opt-in and excludes the legacy store")

    ordered = sorted(alloc, key=lambda s: s["addr"])
    overlaps = []
    for a, b in zip(ordered, ordered[1:]):
        if a["addr"] + a["size"] > b["addr"]:
            overlaps.append((a["name_str"], b["name_str"]))
    c.check("sections.no_overlap", not overlaps, f"overlapping: {overlaps}")

    in_settings = [sh for sh in alloc
                   if SLOW_FLASH_START <= sh["addr"] < SLOW_FLASH_END
                   and sh["addr"] + sh["size"] > SETTINGS_FLASH_START]
    c.check("sections.settings_partition_free", not in_settings,
            f"sections overlap the settings slots: {[sh['name_str'] for sh in in_settings]}")

    # ---- segments ------------------------------------------------------
    loads = [ph for ph in elf.phdrs if ph["type"] == PT_LOAD]
    if args.rgb_effects:
        rgb = elf.section(".rgb_effects")
        slow = 0x08030000
        seed = elf.symbols.get("__rgb_lma", 0)
        install = elf.symbols.get("he36_rgb_install", 0)
        writer = elf.symbols.get("he36_flash_rgb_page", 0)
        render = elf.symbols.get("he36_rgb_effect", 0)
        size = rgb["size"] if rgb else 0
        c.check("rgb.install_layout",
                args.foundation_app and args.settings_journal
                and rgb is not None and rgb["addr"] == slow
                and rgb["flags"] & SHF_EXECINSTR
                and 0 < size <= 4096 and size % 256 == 0
                and slow <= render < slow + size
                and FLASH_START <= install < CONFIG_START
                and FLASH_START <= writer < CONFIG_START,
                f"{size} bytes of executable effects at 0x{slow:08x}")
        c.check("rgb.browser_seed",
                FLASH_START <= seed and seed + size <= FLASH_START + len(image)
                and image[seed - FLASH_START:seed - FLASH_START + size]
                == elf.section_bytes(".rgb_effects")
                and any(ph["vaddr"] == slow and ph["paddr"] == seed and ph["filesz"] == size
                        for ph in loads)
                and not any(ph["filesz"] and ph["paddr"] >= SLOW_FLASH_START for ph in loads),
                f"application BIN carries slow code at 0x{seed:08x}")
    c.check("segments.load_present", len(loads) >= 2, f"{len(loads)} PT_LOAD segments")
    flash_loads = [ph for ph in loads if FLASH_START <= ph["paddr"] < FLASH_END]
    c.check("segments.flash_load", bool(flash_loads), f"{len(flash_loads)} segment(s) load to flash")
    for ph in flash_loads:
        c.check("segments.flash_bounds",
                ph["paddr"] + ph["filesz"] <= CONFIG_START,
                f"0x{ph['paddr']:08x}+0x{ph['filesz']:x} (config window at 0x{CONFIG_START:08x})")
    settings_loads = [ph for ph in loads if ph["filesz"] > 0
                      and SLOW_FLASH_START <= ph["paddr"] < SLOW_FLASH_END
                      and ph["paddr"] + ph["filesz"] > SETTINGS_FLASH_START]
    c.check("segments.settings_partition_free", not settings_loads,
            "no loadable bytes in the settings slots")
    ram_loads = [ph for ph in loads if RAM_START <= ph["vaddr"] < RAM_END]
    for ph in ram_loads:
        # .scan and .noinit live above the stack on purpose; nothing else may.
        if ph["vaddr"] == MAILBOX_ADDR:
            continue
        if SCAN_ADDR <= ph["vaddr"] and ph["vaddr"] + ph["memsz"] <= SCAN_ADDR + SCAN_SIZE:
            continue
        c.check("segments.ram_bounds",
                ph["vaddr"] + ph["memsz"] <= STACK_FLOOR,
                f"0x{ph['vaddr']:08x}+0x{ph['memsz']:x} (floor 0x{STACK_FLOOR:08x})")

    # ---- symbols -------------------------------------------------------
    missing = [s for s in REQUIRED_SYMBOLS if s not in elf.symbols]
    c.check("symbols.required", not missing, f"missing: {missing}")
    c.check("symbols.estack", elf.symbols.get("_estack") == STACK_TOP,
            f"_estack=0x{elf.symbols.get('_estack', 0):08x}")
    c.check("symbols.bss", elf.symbols.get("_ebss", 1 << 32) <= STACK_FLOOR,
            f"_ebss=0x{elf.symbols.get('_ebss', 0):08x} (stack floor 0x{STACK_FLOOR:08x})")
    lma = elf.symbols.get("_data_lma", 0)
    c.check("symbols.data_lma", FLASH_START < lma < CONFIG_START, f"_data_lma=0x{lma:08x}")

    # ---- image ---------------------------------------------------------
    c.check("image.nonempty", len(image) > 0, human(len(image)))
    c.check("image.aligned4", len(image) % 4 == 0, f"size={len(image)}")
    c.check("image.within_config", FLASH_START + len(image) <= CONFIG_START,
            f"image ends at 0x{FLASH_START + len(image):08x}")

    crc = zlib.crc32(image) & 0xFFFFFFFF
    sha = hashlib.sha256(image).hexdigest()

    bss_size = elf.symbols.get("_ebss", 0) - elf.symbols.get("_sbss", 0)
    data_size = elf.symbols.get("_edata", 0) - elf.symbols.get("_data_vma", 0)
    stack_headroom = STACK_FLOOR - elf.symbols.get("_ebss", STACK_FLOOR)

    # ---- report --------------------------------------------------------
    ok = not c.failures
    print(f"image      : {args.elf}")
    print(f"entry      : 0x{entry:08x}  reset handler -> 0x{elf.symbols.get('handle_reset', 0):08x}")
    print(f"flash used : {human(len(image))}  (limit {human(CONFIG_START - FLASH_START)})")
    print(f"data       : {human(data_size)}   bss: {human(bss_size)}")
    print(f"stack free : {human(max(0, stack_headroom))} below 0x{STACK_FLOOR:08x}")
    print(f"crc32      : 0x{crc:08x}")
    print(f"sha256     : {sha}")
    print("checks     :")
    for r in c.results:
        mark = "PASS" if r["ok"] else "FAIL"
        print(f"  [{mark}] {r['check']:<32} {r['detail']}")
    print("result     :", "OK - image is structurally valid" if ok else
          f"INVALID - {len(c.failures)} check(s) failed")

    if args.manifest:
        manifest = {
            "schema": 1,
            "elf": args.elf,
            "bin": args.bin,
            "entry": entry,
            "flash_start": FLASH_START,
            "image_size": len(image),
            "image_end": FLASH_START + len(image),
            "config_window": [CONFIG_START, FLASH_END],
            "settings_journal": ([SETTINGS_FLASH_START, SLOW_FLASH_END]
                                 if args.settings_journal else None),
            "data_size": data_size,
            "bss_size": bss_size,
            "stack_floor": STACK_FLOOR,
            "mailbox": MAILBOX_ADDR,
            "scan_block": None if args.no_scan else SCAN_ADDR,
            "crc32": f"0x{crc:08x}",
            "sha256": sha,
            "vector_slots": VECTOR_SLOTS,
            "checks": c.results,
            "ok": ok,
        }
        with open(args.manifest, "w", encoding="utf-8") as fh:
            json.dump(manifest, fh, indent=2, sort_keys=True)
            fh.write("\n")

    return 0 if ok else 1


def s_name_is_noinit(sh: Dict[str, Any]) -> bool:
    return sh["name_str"].startswith(".noinit")


if __name__ == "__main__":
    sys.exit(main())
