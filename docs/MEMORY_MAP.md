# Memory map

> **Historical hardware evidence, not a procedure.** The measurements and
> debugger-reader references below do not authorize device access. Any read,
> reset, flash, erase, or physical power-cycle test requires exact current-session
> authorization and a separately reviewed, image-specific plan. Settings remain
> RAM-backed; Phase 7 is blocked.

The map is enforced four ways: the linker script asserts boundaries at link
time, `tools/validate_elf.py` re-checks the finished ELF, `tools/memory_report.py`
writes a utilisation report on every build, and the firmware self-test verifies
its own headroom at run time.

The chip has two flash arrays behind one linear address space, and one of them is
much slower than the other. The layout below is therefore not only about
capacity: it decides which bytes the CPU fetches and reads on every keystroke.

## 1. Flash

| Range | Size | Use | Grade |
| --- | --- | --- | --- |
| `0x08000000` .. `0x0800000B` | 12 B | `.init`: absolute LUI/ADDI/JALR to `handle_reset` | verified by build; cold hardware test pending |
| `0x08000040` .. `0x080001AF` | 416 B | `.vector`: 104 slots, 64-byte aligned | verified by build |
| `0x080001B0` .. | grows | `.fast_text`, `.text`, `.rodata`, `.data` load image | verified by build |
| ... .. `0x0801DFFF` | 120 KiB total | **fast flash**: the whole latency-critical path | measured |
| `0x0801E000` .. `0x0801FFFF` | 8 KiB | **reserved** for the optional adaptive calibration journal | our decision |
| `0x08020000` .. `0x08077FFF` | 352 KiB | **slow flash**: settings, assets, cold code only | measured |
| `0x08078000` .. `0x0807FFFF` | 32 KiB | unverified tail; nothing is placed there | unknown |

The 52-byte gap between `.init` and `.vector` exists because `.vector` is
64-byte aligned; the bin fills it with zeros. Reset fetches through the low
flash alias (`0x00000000`, RM V2.4 section 1.3); the absolute trampoline enters
the canonical mapping before PC-relative gp/sp/data setup (D-042).

### How much of it is really there

The ESIG register at `0x1FFFF7E0` reads `0xFFFF0080`: 128 KiB, the vendor-guaranteed
fast array. That says nothing about the 352 KiB above it, so it was measured
instead of assumed (probe image `he36_flashprobe`, results in
[docs/PROGRESS.md](PROGRESS.md)):

| Region | Reads | Program (zero-word write) | Grade |
| --- | --- | --- | --- |
| `0x08000000`..`0x0801DFFF` | real code and data | yes | verified |
| `0x0801E000`..`0x0801FFFF` | uniform `0xE339E339` pattern | yes, `rc 0` | verified |
| `0x08020000`..`0x08077FFF` | uniform `0xE339E339` pattern | yes, `rc 0` | verified |
| above `0x08078000` | uniform `0xE339E339` pattern | yes, `rc 0` | verified, not used |

Two facts that matter more than the capacity:

1. **Unprogrammed flash on this part reads `0xE339E339`, not `0xFFFFFFFF`.** A
   zero-word program over it succeeds and reads back as zeros, so the words are
   writable, but "erased" cannot be detected by looking for `0xFF`.
2. **That pattern *is* the erased state.** WCH states it for the erased array in
   its own flash example - word `0xE339E339`, half-word `0xE339`, even byte
   `0x39`, odd byte `0xE3` (`EVT/EXAM/FLASH/FLASH_Program/User/main.c`, and
   `ch32v30x_flash.c` blanks a word by comparing against `0xE339E339`). Reading
   it after a sector erase therefore means the erase worked, not that the erase
   did nothing; an earlier revision of this document read it the other way round.
   See "Persistence" below for what is still open, and D-047 for the two driver
   defects that this misreading hid.

### Measured performance of the two arrays

Timed on the board with the 64-bit tick counter at 18 MHz (probe
`he36_flashprobe`):

| Workload | Fast flash | Slow flash | Ratio |
| --- | ---: | ---: | ---: |
| 25,600 half-word data reads | 16,204 ticks | 145,453 ticks | **8.97x** |
| 200 calls of a 65-instruction loop | 1,828 ticks | 15,027 ticks | **8.20x** |

That is roughly 35 ns versus 316 ns per 16-bit data read, and about 1.1 versus
9.2 cycles per instruction. It sets the rule for this project:

* **Fast flash** holds every instruction and constant on the path between a key
  moving and a USB report leaving the chip: scan ISR, ADC pass, filtering,
  Rapid Trigger, HID report assembly, USB polling, and their tables.
* **Slow flash** holds settings records, user profiles, bulk assets (RGB
  animation frames, lookup tables used during configuration rather than typing)
  and cold code such as the self-test and diagnostics.
* Nothing is moved to slow flash to "save space" while fast flash has room.
  `tools/memory_report.py` prints how much room is left on every build.

`mcycle` (CSR `0xB00`) reads zero on this core, so all timing uses the machine
timer through `he36_ticks()`.

### Adaptive calibration

The experimental per-key calibration journal occupies the reserved fast-flash
window at `0x0801E000`0x0801FFFF`. It contains sixteen pairs of 256-byte
pages. Foundation application data and its commit page end before it. The
recovery writer, sparse package, and existing slow-flash settings journal
have disjoint write spans. See [Adaptive Per-Key Calibration](CALIBRATION.md)
for serialization, build options and preservation during development
programming. Existing legacy-store data in the same window protects it from
calibration writes.

### Foundation RGB effect partition

In the opt-in Foundation RGB build, `0x08030000..0x08030FFF` is reserved
for the renderer and its read-only tables, after the 64 KiB USB recovery
partition. The ELF links `.rgb_effects` at that address with a load image
in the fast application. The browser uploads the load image as part of the
BIN. Only the application boot installer writes the RGB partition. The ELF
validator checks that the runnable section is page-aligned and wholly inside
the RGB region, that its load bytes are inside the fast application, and that
there are no direct slow-flash load segments in the browser image. The memory
report counts the load copy in fast flash and the runtime copy in slow flash.

### Persistence candidate and historical store

The seven-profile Foundation RGB candidate (HMK 0x0109) reserves two 16 KiB
slots at `0x08064000..0x0806BFFF`. A 256-byte commit page precedes 8,700 bytes
of global and profile data and 3,132 bytes of lighting and tuning data in the
stage 5 build. The flash writer rejects settings pages outside these two slots.
The four- and five-profile slots below are read-only migration sources. The
8 KiB fast-flash calibration journal retains its original address and size.

The active 1,230-byte input profile, 86-byte global prefix, seven lighting
records, and a pool of 128 draft blocks of 32 bytes live in SRAM. The input
profiles in the last committed record and the factory template are immutable.
Profile switches replace the active copy without programming flash.

The five-profile RGB build uses two 16 KiB settings slots at
`0x0806C000..0x08073FFF`. They hold the five libhmk profiles, lighting data
and UTF-8 names in one committed record. It can migrate from the earlier
slots at `0x08074000..0x08077FFF`. The renderer partition and USB recovery
live below both journals.

The opt-in libhmk candidate reserves the final 16 KiB of the documented slow
array, at `0x08074000` through `0x08077FFF`. Two 8 KiB slots each hold a 256-byte commit
page and up to 7,936 bytes of payload. The linker and validator enforce the
reservation. The candidate keeps the page writer at the start of SRAM and
reuses the live libhmk and palette buffers. See [FLASHING.md](FLASHING.md) for
candidate usage and qualification status. The following describes the older
8 KiB fast-flash store, which is separate from the candidate.

**Do not enable persistence.** The store/flash driver has not passed a production
host backend or exhaustive fault-injection review, the partition/service design
is unresolved, and Phase 7 requires a reviewed recovery path plus 1,000 true
power-off cycles with configuration intact. No hardware work was performed in
the latest audit.

Earlier debugger observations are not being treated as reliable device
measurements. Flash clock/access mode, erase/program execution context, and
controller status handling remain unqualified. Source-level fixes to blank
checks or programming logic do not demonstrate persistence.

No shipping image enables persistence; settings remain RAM-backed. Any future
write path needs host execution through a fake NOR/register backend and fault
injection before a separately authorized hardware gate.

The legacy persistence probe is quarantined: `src/app/main_flashprobe.c` is an
inert stub, its historical binaries must not be loaded, and `tools/peek.py`
performs no device reads. New target builds reject known flash/store writer
symbols in the probe ELF. This is only a named-symbol source/build guardrail, not
a security boundary against direct loaders or other writer implementations.
Keep keyboard settings in SRAM and persistence disabled. The config window
remains reserved, and the current `he36_flash_*` range check refuses addresses
below `0x0801E000`; this is not evidence that the persistence driver is safe.
See the host-first gates in [`ROADMAP.md`](ROADMAP.md) and the current status in
[`VALIDATION_REPORT.md`](VALIDATION_REPORT.md).

### Why the config window is reserved now

The 8 KiB region remains reserved in the linker map, but the existing two-slot
store is experimental and unqualified. Its source intends to alternate records;
that is not yet a validated transactional design. The validator keeps code out
of the region, and the current driver rejects writes below `0x0801E000`; these
are layout and range guardrails, not persistence safety or authorization.

## 2. SRAM

| Range | Size | Use |
| --- | --- | --- |
| `0x20000000` .. | grows | `.data` (initialised globals) then `.bss` (zeroed) |
| ... | ... | free for heap-free static allocation |
| `0x20006000` | — | **stack floor**: `.data`/`.bss` may not cross it |
| `0x20006000` .. `0x20007DFF` | 7.5 KiB | main/interrupt stack (grows down from `0x20007E00`) |
| `0x20007E00` .. `0x20007EFF` | 256 B | sensor scan block (`.scan`, `.noinit`) |
| `0x20007F00` .. `0x20007FFF` | 256 B | debug mailbox (`.noinit`) |
| `0x20008000` | — | end of SRAM |

Chosen for this project: fast flash, slow flash, the config window, the 24 KiB
static RAM budget, the stack floor, and the two debug windows. The stack
`_estack` is `0x20007E00`, the bottom of the scan window, so a runaway stack hits
the floor assert and the self-test's headroom check instead of overwriting live
debug data.

The stack has 7.5 KiB, which is a Phase-0 budget decision: interrupts nest on
the QingKe hardware stack, but the C stack is still used by every ISR, and USB
+ sensor scanning will be the heaviest users. [docs/PERFORMANCE.md](PERFORMANCE.md)
records the high-water measurement plan.

## 3. Linker contract

These symbols are produced by `linker/ch32v305rb.ld` and consumed by the
startup code, the self-test, the validator and the memory report. Renaming one
breaks a build, by design.

| Symbol | Meaning |
| --- | --- |
| `_start` | reset entry, must equal `0x08000000` |
| `handle_reset` | C-runtime setup, then `SystemInit` and `main` |
| `_vector_base` | vector table base; `mtvec = _vector_base | 3` |
| `_estack` | initial SP = `0x20007E00` |
| `__flash_origin` | `0x08000000`, asserted against `.init` |
| `__fast_text_start`, `__fast_text_end` | the `.fast_text` section |
| `__text_end` | end of `.text`/`.rodata` in fast flash |
| `__fast_end`, `__config_start`, `__config_end` | fast flash limit and the reserved window |
| `__slow_flash_start`, `__slow_flash_end` | the slow array |
| `__slow_text_start/end`, `__slow_rodata_start/end` | the slow-flash sections |
| `__fast_used`, `__slow_used` | byte counts for the report and self-test |
| `_data_lma`, `_data_vma`, `_edata` | copy source/destination/end |
| `_sbss`, `_ebss` | zeroed range |
| `__bss_end`, `__stack_start` | RAM high-water and stack floor |
| `__global_pointer$` | gp (small-data optimisation disabled) |
| `__flash_used` | end of the load image |

Placement macros live in `platform/ch32v305/include/he36_memory.h`:
`HE36_FAST_TEXT`, `HE36_SLOW_TEXT`, `HE36_SLOW_RODATA`, plus the region constants
and the `_Static_assert`s that tie the config window to the slow-flash start.

## 4. Sensor scan block (`0x20007E00`)

The scan block is historical sensor-path instrumentation: fixed address, fixed
layout, `.noinit`, and a magic word intended to distinguish no run from retained
data. The former `tools/read_state.py` decoder is a disabled stub; no generic
live reader is approved.

| Offset | Field | Notes |
| --- | --- | --- |
| `+0x00` | magic `0x48333653` (H36S) | presence check |
| `+0x04` | seq | completed 36-key scans since boot |
| `+0x08` | banks | bank switches since boot (3 per scan) |
| `+0x0C` | errors | ADC/DMA timeouts, cumulative |
| `+0x10` | stage | 0 idle, 1 init, 2 banks, 3 ADC configured, 4 converting, 5 scanning, `0xEE` rejected |
| `+0x14` | raw[36] | half-words, raw counts, key = bank*12 + slot |
| `+0x5C` | filtered[36] | half-words, the 1/8 accumulator |
| `+0xA4` | baseline[36] | half-words, captured on the first full scan |

Total 236 bytes. The `stage` field is what makes a hang localisable without a
UART: it is written *before* each step that could hang, so the last value names
the step that did not return.

## 5. Debug mailbox (`0x20007F00`)

Fixed address, fixed layout, 32-bit aligned words. It is `.noinit`, so a soft
reset preserves it: `boot_count` and the fault record survive a crash, which is
how a crash loop is diagnosed without a serial port.

| Offset | Field | Notes |
| --- | --- | --- |
| `+0x00` | magic `0x484D4231` ("HMB1") | presence check |
| `+0x04` | abi | currently 1 |
| `+0x08` | seq | incremented on every update |
| `+0x0C` | fw_version | `major<<16 | minor<<8 | patch` |
| `+0x10` | build_id | first 4 bytes of the git SHA |
| `+0x14` | clock_hz | measured/planned SYSCLK |
| `+0x18` | clock_src | 0 = HSI, 1 = HSE |
| `+0x1C` | clock_flags | bit 0 = degraded, bit 1 = crystal present, bit 2 = running from HSE, bit 3 = USB reference fell back to HSI (D-041) |
| `+0x20` | uptime_ms | monotonic |
| `+0x24` | heartbeat | increments every 100 ms |
| `+0x28` | boot_count | survives reset |
| `+0x2C` | selftest_status | bitmask, see below |
| `+0x30` | selftest_detail[4] | ram_ok/ram_err/tick_delta/headroom |
| `+0x40` | fault_count | |
| `+0x44` | fault_cause | `mcause` |
| `+0x48` | fault_epc | `mepc` |
| `+0x4C` | fault_tval | `mtval` |
| `+0x50` | command | written by the debugger |
| `+0x54` | command_result | written by the firmware |
| `+0x58` | reserved[2] | |
| `+0x60` | log[64] | NUL-terminated ASCII fault record; never overwritten by counters |
| `+0xA0` | diag[8] | keyboard image counters, see below |
| `+0xC0` | usb[4] | USB session recovery counters, see below |

`diag[8]` (`+0xA0`), written every 250 ms by the keyboard image:

| Word | Field | Meaning |
| --- | --- | --- |
| `diag[0]` | HID offered | reports handed to the HID layer |
| `diag[1]` | HID sent | reports accepted by the endpoint |
| `diag[2]` | HID completed | reports acknowledged by the host |
| `diag[3]` | press events | key-down transitions since boot |
| `diag[4]` | pressed mask low | keys 0..31 |
| `diag[5]` | pressed mask high | keys 32..35 |
| `diag[6]` | last key | key `\|` sign<<8 `\|` abs(delta)<<16 |
| `diag[7]` | max abs(delta) | largest deviation from rest seen so far |

`usb[4]` (`+0xC0`), the hot-replug counters described in `docs/USB.md`:

| Word | Field | Meaning |
| --- | --- | --- |
| `usb[0]` | re-attaches | D+ pull-up cycles performed |
| `usb[1]` | rebuilds | device stack torn down and re-initialised |
| `usb[2]` | chip resets | system resets requested by the watcher (should stay 0) |
| `usb[3]` | longest gap | longest host silence that the device survived, ms |

Words 61..63 (`+0xF4`..`+0xFC`) belong to the cold-start ladder (D-041). They
were appended after the first layout was frozen, so a reader of the first 60
words is unaffected, and the `sizeof` assert in the linker script keeps the
whole record inside its 256-byte window:

| Word | Field | Meaning |
| --- | --- | --- |
| 61 | `boot_reboots` | chip resets the ladder has spent. Survives a reset on purpose: it is the only thing that stops "no host yet, reset and try again" from becoming a reset loop |
| 62 | `boot_stage` | the last bring-up stage the keyboard image reached, so a cold boot that never got as far as USB is visible without a debugger |
| 63 | `boot_actions` | bits 0..7 re-attaches before a host spoke, 8..15 rebuilds, 16..23 chip resets, bit 24 watchdog armed, bits 26..27 D+/D- line state with the pull-up down, 28..29 after its return (0 SE0, 1 J, 2 K, 3 SE1) |

The line-state samples are the only scope-free proof that a pull-up detach
reached the wire: if `bits 26..27` read `1` (J) while the pull-up was down, the
host never saw a disconnect.

Before this split the keyboard image memcpy'd eight counters over the second
half of `log`, which truncated every fault record to 32 characters - long
enough to hide the return address. The two arrays are now separate words and
`log` is written once, by the fault handler.

Self-test bits: `1 RAM`, `2 CRC`, `4 FPU`, `8 TICK`, `16 CLOCK`,
`32 LAYOUT`, `64 VECTOR`.

Commands: `0x53454C46` ("SELF") re-runs the self-test;
`0x434C4F47` ("CLOG") clears the log. The firmware clears the command word
when it consumes it.

## 6. Checks that run automatically

Link time (in `ch32v305rb.ld`):

```
.init at 0x08000000, size exactly 12
.vector size exactly 416
__flash_used <= __config_start
__slow_used <= (__slow_flash_end - __slow_flash_start)
_ebss <= __stack_floor
.scan at 0x20007E00, .noinit at 0x20007F00, both inside their windows
```

Build time (`tools/validate_elf.py`): ELF identity, entry point and first
absolute reset trampoline from both flash mappings, vector-table contents and alignment, section/segment bounds, W^X,
overlaps, required symbols, image size, CRC-32 and SHA-256.

Build time (`tools/memory_report.py`, `build/artifacts/<image>-memory.md`):
per-region utilisation, per-section placement, the largest symbols in fast
flash, slow flash and RAM, and the stack headroom down to the floor.

Run time (`he36_selftest_run`): RAM march over the unused region, CRC-32 known
answer, FPU arithmetic, tick monotonicity, clock plan match, headroom >= 1 KiB,
vector slots 2..103 all inside fast flash.
