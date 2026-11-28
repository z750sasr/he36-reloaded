# Dependencies and toolchain

Pinned values live in [`deps.lock`](../deps.lock). This document explains why
each one is there and how to reproduce the build on a fresh machine.

## 1. Cross toolchain

| Item | Value |
| --- | --- |
| Package | xPack GNU RISC-V Embedded GCC |
| Version | 15.2.0-1 |
| Target | `riscv-none-elf` |
| Path | `C:\tools\riscv\xpack-riscv-none-elf-gcc-15.2.0-1\bin` |
| Override | `-DRISCV_TOOLCHAIN_BIN=...` or the `RISCV_TOOLCHAIN_BIN` environment variable |

Why this one: it is a current GCC with `rv32imafc`/FPU support, ships newlib and
binutils, needs no admin install, and is the same family WCH's own examples use.
It is *not* the MounRiver toolchain — we do not need an IDE, and using a
standalone compiler keeps the build reproducible outside a vendor's installer.

The toolchain is located by `cmake/riscv-none-elf.cmake` using one
`find_program` per tool (`gcc`, `ar`, `ranlib`, `objcopy`, `objdump`,
`size`, `nm`, `readelf`), so a partial or relocated install fails with the
name of the missing tool instead of a cryptic compiler test error.

Known trap, already handled: CMake rejects a compiler path without the `.exe`
suffix on Windows, so the toolchain file resolves full paths including the
suffix rather than constructing `${dir}/riscv-none-elf-gcc`.

## 2. Host tools (all Python wheels — no admin rights needed)

| Tool | Version used | Invocation | Role |
| --- | --- | --- | --- |
| Python | 3.14.7 | `python` | everything below |
| CMake | 4.4.5 | `python -m cmake` | configure/generate |
| Ninja | 1.13.2 | `ninja.exe` next to Python | build driver |
| Zig | 0.17.1 | `python -m ziglang cc` | host C compiler for the unit tests |

The scripts discover Ninja themselves (PATH first, then the pip install
location) and pass it as `CMAKE_MAKE_PROGRAM`, so a machine where `ninja` is not
on `PATH` still works. `tools/build.ps1` does the same for the configure step it
launches.

Why Zig for the host tests: the machine has no MSVC or MinGW C compiler, and
`ziglang` ships a complete clang + libc in a wheel. It is only used for the
unit-test binary; it never touches the firmware.

## 3. Build inputs that are not code

| Input | Source | Notes |
| --- | --- | --- |
| `build/generated/he36_build.h` | `include/he36_build.h.in` + CMake | version, git SHA, UTC build time |
| `platform/ch32v305/vector_table.inc` | generated once from the CH32V305 `IRQn` enum, then committed | 104 slots, positional |
| linker script | `linker/ch32v305rb.ld` | memory map is the contract |

The vector table is *generated but committed*: a generator that runs at build
time would make the image depend on an external script, and the table changes
only when the silicon does.

## 4. Reproduce from scratch

```powershell
python -m pip install --user cmake ninja ziglang
# extract the xPack archive to C:\tools\riscv\
./tools/build.ps1 -Clean
./tools/build.ps1 -DiagUart -BuildDir build-uart
```

Expected output: 33 validator checks PASS, "86 checks, 0 failure(s)", and five
artefacts.

## 5. Troubleshooting the build

| Symptom | Cause | Fix |
| --- | --- | --- |
| `CMake was unable to find a build program corresponding to "Ninja"` | Ninja not on PATH | scripts pass `CMAKE_MAKE_PROGRAM`; if calling cmake by hand, pass it too |
| `is not a full path to an existing compiler tool` | toolchain path lacks `.exe` | use `cmake/riscv-none-elf.cmake`, not a hand-written toolchain file |
| CMake sees `-DCMAKE_TOOLCHAIN_FILE=cmake/riscv-none-elf.cmake` split into two args | PowerShell mangling of `=` | quote it, or use `--toolchain=` as the scripts do |
| `ld: vector table must hold 104 entries` | an assembler `.align` at the start of `.init`/`.vector` emitted filler bytes | do not put alignment directives before the first label; the linker script owns placement |
| `ld: .init must be exactly one 4-byte jump` | the reset `j` was relaxed to a 2-byte `c.j` | keep the `.option norvc` pair around it |
| validator: `reset.opcode` fails | something other than a jump ended up first | check `.init` ordering and `ENTRY(_start)` |

## 6. Deliberately absent

- **No WCH EVT/SDK sources.** They carry per-file notices and no repository
  licence; we only used them to cross-check register facts. Nothing was copied.
- **No PlatformIO.** The library's `scripts/make.py` model is reproduced by our
  own generator when libhmk is integrated (Phase 5).
- **No RTOS, no vendor HAL, no framework.** The register header is hand-written
  from the datasheet, so every bit we touch is traceable to a document.
