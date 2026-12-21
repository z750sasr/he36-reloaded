"""Count RV32 instructions in a warmed layout_task + xinput_task pass.

Requires Unicorn 2 and a RISC-V bare-metal GCC toolchain. Supply two patched
libhmk trees (before/after input gating) and a TinyUSB checkout. Both sides use
the five-profile ABI and the same simulated timers and USB. Includes test
dispatch, excludes ADC/matrix updates, and measures neither cycles nor scan Hz.
"""
import argparse
from pathlib import Path
import subprocess
import tempfile

from unicorn import Uc, UC_ARCH_RISCV, UC_MODE_RISCV32, UC_HOOK_CODE
from unicorn.riscv_const import UC_RISCV_REG_A0, UC_RISCV_REG_PC, UC_RISCV_REG_RA, UC_RISCV_REG_SP

ROOT = Path(__file__).resolve().parents[1]


def build(args, directory, lib, baseline):
    linker = directory / "bench.ld"
    linker.write_text("""ENTRY(exercise)
SECTIONS { . = 0x10000; .text : { *(.text*) } .rodata : { *(.rodata*) }
           .data : { *(.data*) *(.sdata*) } .bss : { *(.bss*) *(.sbss*) } }
""")
    elf = directory / "bench.elf"
    image = directory / "bench.bin"
    sources = ("layout", "hid", "keycodes", "advanced_keys", "deferred_actions", "matrix", "xinput")
    flags = [
        "-std=gnu11", "-O2", "-ffreestanding", "-fno-builtin", "-msmall-data-limit=0",
        "-mabi=ilp32f", "-march=rv32imafc", "-mno-save-restore", "-ffunction-sections",
        "-fdata-sections", "-Wl,--gc-sections", "-nostdlib", "-DHE36_INPUT_BENCH",
        "-DHE36_LIBHMK", "-DHE36_RGB_EFFECTS", "-DHE36_FOUNDATION_APP",
        "-DBOARD_USB_FS", "-DBOARD_USB_HS", "-DCFG_TUSB_MCU=OPT_MCU_CH32V307",
        "-Iport/libhmk/include", "-Isrc/usb", "-Iplatform/ch32v305/include",
        "-Ibsp/he36/include", f"-I{args.tinyusb.resolve() / 'src'}", f"-I{lib / 'include'}",
    ]
    if baseline:
        flags.append("-DHE36_INPUT_BASELINE")
    subprocess.run([args.prefix + "-gcc", *flags, "tests/test_input_ownership.c",
                    *(lib / "src" / (name + ".c") for name in sources),
                    "platform/ch32v305/libc_min.c", "-T", linker, "-lgcc", "-o", elf],
                   cwd=ROOT, check=True)
    subprocess.run([args.prefix + "-objcopy", "-O", "binary", elf, image], check=True)
    symbols = subprocess.check_output([args.prefix + "-nm", elf], text=True)
    entry = next(line.split()[0] for line in symbols.splitlines() if line.endswith(" exercise"))
    return image.read_bytes(), int(entry, 16)


def measure(image, entry, mode):
    cpu = Uc(UC_ARCH_RISCV, UC_MODE_RISCV32)
    cpu.mem_map(0x10000, 0x100000)
    cpu.mem_write(0x10000, image)
    cpu.reg_write(UC_RISCV_REG_SP, 0x100000)
    count = 0

    def instruction(*_):
        nonlocal count
        count += 1

    def run(step):
        nonlocal count
        count = 0
        cpu.reg_write(UC_RISCV_REG_A0, step)
        cpu.reg_write(UC_RISCV_REG_RA, 0xF0000)
        cpu.emu_start(entry, 0xF0000, count=500000)
        if cpu.reg_read(UC_RISCV_REG_PC) != 0xF0000:
            raise RuntimeError("benchmark did not return")
        return count

    # Install before warm-up so cached translation blocks also count.
    cpu.hook_add(UC_HOOK_CODE, instruction)
    run(mode)
    return [run(step) for step in (3, 4, 5, 3)]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("baseline", "candidate", "tinyusb"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--prefix", default="riscv-none-elf")
    args = parser.parse_args()
    print("build mode idle tick press held")
    with tempfile.TemporaryDirectory() as tmp:
        for label in ("baseline", "candidate"):
            binary = build(args, Path(tmp), getattr(args, label).resolve(), label == "baseline")
            for index, mode in enumerate(("keyboard", "gamepad", "four-axes")):
                print(label, mode, *measure(*binary, index))
