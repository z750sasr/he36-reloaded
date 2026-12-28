# Decision records

> **Historical record:** commands and experiments below document past engineering
> work; they are not current authorization or an approved device procedure.
> Current-session exact-action authorization and an image-specific reviewed plan
> are required for any hardware access. See [`FLASHING.md`](FLASHING.md) and
> [`RECOVERY.md`](RECOVERY.md).

## D-048 — Independent timer-PWM/DMA RGB zones; retire software edges

**Status: superseded for the key zone by D-049 below.** The diagnostic evidence
and rejected alternatives remain part of the history.

**Context.** Constant-red PB5 software frames were operator-observed changing
colors at the 2 s refresh. The old 2.25 MHz four-symbol encoding calculates
444 ns T0H /1333 ns T1H and violates sampled miniature SK6805 timing. Header
review also found AFIO PCFR1 at the wrong offset (0x00/ECR, not 0x04), invalidating
the earlier inference that remapped SPI1 itself could not drive PB5. Neither
finding alone proves the physical cause without a waveform.

**Decision.** [Superseded for the key zone by D-049.] Correct AFIO layout with offset assertions. Use documented timer
AFs on the existing pins only: TIM3_CH2/PB5 partial remap, TIM1_CH3N/PB15 default.
Only those pins are timer AF outputs. CH3/CH3N are enabled internally as a
complementary pair with NP=1 and zero deadtime, avoiding N-only redirect
ambiguity; PA10 remains ordinary GPIO, so CH3 main never reaches its pad. Keep HSI system/bus configuration unchanged;
read/check RCC and fail low if timer clocks are not nominal 144 MHz. PSC0/ARR179
provides 800 kbit/s; 45-tick zero, 115-tick bar one. Keys default to 96-tick one
because legacy WS2812B and V5 ranges overlap there, whereas V5 and newer SK6805
A/1 cannot share a 1250 ns bit cell with both T1H/T1L inside their published ranges.
Sources and timing tables are in TESTING's RGB section.

DMA1 ch3/ch5 update requests run LOW priority, preserving ADC1 ch1 HIGH.
Byte-to-halfword zero-extension reduces waveform SRAM to 1084 B; colors add
123 B. Two zero terminal compares flush the preload pipeline, and a nonblocking
320 us low-state timer replaces reset-padding RAM. One pixel encoded per poll;
active buffers immutable, pending latest shadow state coalesced. Per-zone RGB/GRB,
brightness percent, conservative hard duty caps, configuration/suspend blanking,
and an opt-in 83-step libhmk diagnostic are provided. No flash persistence.

**Alternatives.** 144/72 MHz SPI power-of-two dividers cannot produce 3.2 MHz
for four-symbol 800 kbit/s. An alternative 4.5 MHz /six-symbol code would be
750 kbit/s and still leave routing/refill risks to validate. Changing APB/system
clocks affects ADC and USB. Software GPIO blocks high-speed USB service and
cannot guarantee edge timing. Timer DMA meets the requested nominal timing
without CPU-driven edges or whole-frame interrupt masking.

**Consequences.** Host state-machine/encoding/layout tests and cross-builds are
offline evidence only. Exact LED models, signal voltage, current, timer polarity,
waveform and concurrent 8 kHz USB/scan behavior need hardware acceptance. No
scope was available, no new image was flashed, and the recovery backup remains
unchanged. Existing PA9/PA10 enable policy is retained, not newly probed. Optional
UART build is a compile gate only because it shares PA9; never deploy it as an
RGB test. Deployable candidates must keep UART OFF.

---

## D-049 — Keep key SPI route; limit timer-DMA change to the bar

**Context.** The D-048 candidate moved both strips to timer outputs and relied on
the advanced TIM1 complementary CH3N path for the key strip. That path had not
been tested on the keyboard; the previous key route was SPI2 MOSI/PB15. The
operator reported the keyboard stopped working after the prior image was
flashed, but no evidence isolates the timer output as the cause.

**Decision.** Retain SPI2/PB15 for keys using DMA1 ch5. Use TIM3_CH2/PB5 and
DMA1 ch3 PWM/DMA only for the five-pixel bar. Preserve ADC1 DMA1 ch1 at HIGH
priority; both LED DMA channels are LOW. Treat the change as a conservative
transport correction, not a proven root cause. The hybrid image must pass all
host/build validators before flashing, and hardware acceptance remains required.

**Implementation/validation.** The UART-OFF `he36_hmk` candidate was clean-built,
ELF-validated and host-tested (30 Python tests, 196,398 C checks), then flashed
as authorized. `tools/flash.ps1` reported `write ok` and accepted start.

**Consequences.** The key wire format and SPI timing are unchanged; potential
SPI DMA gaps under ADC contention still need measurement. Bar PWM remains
scope-unverified. Flash/start output is not boot evidence; cold-boot, USB, key
input, stable bar color, rail/current and concurrent timing checks remain open.

---

One entry per decision that would be expensive to reverse. Format: context,
decision, alternatives considered, consequences. New decisions get the next
number; superseded ones are marked, not deleted.

---

## D-001 — Hand-written startup and register header instead of the WCH EVT

**Context.** The WCH EVT SDK is the usual starting point, but it has per-file
notices and no repository licence file, and it carries a startup path written for
the vendor's own examples.

**Decision.** Write `startup_ch32v305.S` and `he36_regs.h` from the datasheet
and the QingKe V4F manual. Use the SDK only to cross-check facts.

**Alternatives.** Vendor the EVT (fast, but drags licensing into a tree whose
licence is still undecided); use MounRiver's generated project (IDE lock-in,
opaque startup).

**Consequences.** ~400 lines to maintain and a real risk of a wrong bit. Mitigated
by the register cross-check, the vector table generated from the `IRQn`
enumeration, and the ELF validator. No third-party code in Phase 0, so the
licence decision stays open (D-013).

---

## D-002 — HSI-first clock with an HSE probe and a degraded fallback

**Context.** The crystal is unverified. A firmware that hangs waiting for HSE
would look like a brick on first boot, which is unacceptable on a board that is
already in trouble.

**Decision.** Always start from HSI, set `EXTEN_CTR.PLL_HSI_PRE` so the HSI path
can reach 144 MHz, probe HSE with a bounded spin, and fall back to 8 MHz HSI if
anything fails, recording the fact in the mailbox.

**Alternatives.** HSE-only (fails on a board without a crystal); fixed 8 MHz HSI
(no CPU headroom for HS USB and 36-channel scanning).

**Consequences.** The image always reaches `main`, and `clock_flags` tells us
which path is live. HSI accuracy (percent-level) is good enough to boot, not
good enough for USB, so a crystal is a Phase 4 requirement if it exists.

---

## D-003 — No RTOS, static allocation, direct main loop

**Context.** The workload is a periodic scan plus USB plus lighting, all short and
deterministic. SRAM is 32 KiB and the stack is 7.75 KiB.

**Decision.** One `main` loop, short ISRs, no heap, no RTOS.

**Alternatives.** FreeRTOS (adds a scheduler, per-task stacks, and a licence
surface); cooperative task queue (extra machinery for no measured benefit).

**Consequences.** Every buffer has a compile-time size and the memory map is
statically checkable. Timing work must be explicit: if a phase needs
concurrency, it gets an interrupt with a bounded handler, not a thread.

---

## D-004 — A fixed-address debug mailbox in `.noinit`

**Context.** The board has no known console. Without USB, the only observation
channel is a debugger memory read. A crash loop also destroys normal
diagnostics.

**Decision.** Reserve `0x20007F00..0x20007FFF` (256 bytes) as 32-bit words with a
documented layout, in `.noinit` so `boot_count` and the fault record survive a
soft reset. Linker and validator both pin the address.

**Alternatives.** A serial console (needs unverified pins); a RAM log without a
fixed address (moves whenever the linker changes).

**Consequences.** Debugging Phase 1+ is a memory read, and post-crash state is
readable. Costs 256 bytes of SRAM and one documented struct ABI.

---

## D-005 — Reserve 8 KiB of fast flash for configuration

**Context.** Config records, calibration and presets must not move as code grows,
and the flash controller's page/erase granularity is not yet measured.

**Decision.** `0x0801E000..0x0801FFFF` is reserved from day one, enforced by a
linker assert and the validator.

**Alternatives.** Append config after the code (moves with every build, and a
growing image would eventually overwrite it); put everything in slow flash (whose
access timing and wear characteristics are less understood).

**Consequences.** The code image has a hard 120 KiB ceiling with a clear failure
mode. Slow flash remains available if wear levelling needs more room (D-011).

---

## D-006 — The ELF validator is part of the build

**Context.** A wrong vector-table address or a section outside its region links
happily and bricks silently. Review does not catch that reliably.

**Decision.** `tools/validate_elf.py` runs as a POST_BUILD step, needs only the
standard library, and fails the build. Thirty-three checks cover identity,
reset entry, vector table, placement, W^X, overlaps, symbols and image bounds.

**Alternatives.** Trust the linker script; use a vendor flasher's warnings
(they validate nothing).

**Consequences.** A layout mistake is a build error. The checks encode the
contract, so they must be updated deliberately when the contract changes — never
weakened to make a build pass.

---

## D-007 — Vector table generated once from the IRQn enumeration, then committed

**Context.** Hand-numbering 104 entries invites an off-by-one that only shows up
as a wrong handler at runtime.

**Decision.** Generate the table positionally from the CH32V305 `IRQn` list,
commit the result, and keep the generator out of the build.

**Alternatives.** Generate at build time (adds an external script dependency and
a Python requirement to the firmware build); hand-maintain (error-prone).

**Consequences.** The table is reviewable in the repository and the build has no
code-generation step. Regeneration is a deliberate act, recorded in D-008 when
the numbering is disputed.

---

## D-008 — Follow the SDK for `USBHS_IRQn` (slot 85), keep the disagreement visible

**Context.** An earlier analysis of the stock HE30 image placed its USB handler
at slot 99 (`0x18C`). The SDK `IRQn` enumeration puts `USBHS_IRQn` at 85. Both
cannot be right.

**Decision.** Use the SDK numbering for the committed table, and record the
discrepancy as Q5 in [PROGRESS.md](PROGRESS.md) with a plan to settle it by
reading the OEM vector table from flash.

**Alternatives.** Trust the stock image (it is evidence from the actual board,
but the analysis could have mis-mapped a table that is not at `0x08000000`);
pick one silently (unacceptable).

**Consequences.** Phase 0 does not care (no interrupts enabled). Phase 4 must not
start until Q5 is answered, because a wrong USB vector means a keyboard that
enumerates and then dies.

---

## D-009 — No vendored third-party code in Phase 0

**Context.** libhmk (GPL-3.0) and TinyUSB (MIT) will both be needed, but the
top-level licence is undecided and Phase 0 does not use either.

**Decision.** Keep Phase 0 free of third-party source; pin the commits in
`deps.lock` and document the integration plan.

**Alternatives.** Vendor now (makes the licence decision de facto GPL and adds
~130 KiB of unused code to review).

**Consequences.** The bring-up image stays auditable line by line. Vendoring is a
Phase 5 action with its own commit and licence files.

---

## D-010 — Integrate libhmk through its four hardware headers, never by forking

**Context.** libhmk supports AT32F405 and STM32F446 through a small interface.
Forking would create a permanent merge burden.

**Decision.** Compile `libhmk/src/*.c` unmodified (excluding `src/hardware/**`)
and provide `analog_api`, `board_api`, `timer_api`, `flash_api` for CH32V305 in
our own tree. Reproduce `keyboard.json` macros with `tools/gen_config.py`
instead of adopting PlatformIO.

**Alternatives.** Fork and patch (cheap now, expensive forever); adopt PlatformIO
(second build system, its own toolchain downloads).

**Consequences.** The porting surface is 16 functions and a dozen macros. It also
means our build system must emit exactly the macro set `scripts/make.py` emits,
which is testable.

---

## D-011 — Plan wear levelling for slow flash, keep the 8 KiB window for small records

**Context.** libhmk's wear-levelling defaults want 72 KiB (8 KiB virtual + 64 KiB
log). Our fast-flash window is 8 KiB.

**Decision.** Do not shrink the library blindly. The 352 KiB slow flash at
`0x08020000` is the natural backing store; the fast window holds small,
boot-critical records (or nothing, if slow flash proves reliable enough).

**Alternatives.** Force `WL_VIRTUAL_SIZE`/`WL_WRITE_LOG_SIZE` down to fit 8 KiB
(fewer write cycles before wear, rushed); enlarge the fast-flash reservation now
(shrinks the code ceiling before we know the size).

**Consequences.** Phase 7 must answer Q7/Q8 (page size, write stall) before
choosing. Recorded now so the decision is not made under time pressure.

---

## D-012 — Host tests compile with the Zig wheel, not MSVC/MinGW

**Context.** The machine has no host C compiler, and the unit tests must be
runnable by anyone who can build the firmware.

**Decision.** `tools/test.ps1` uses `python -m ziglang cc`; the tests are plain
C11 with no dependencies.

**Alternatives.** MSVC (not installed, admin install); MinGW (not installed,
ABI drift); a RISC-V emulator (slow, and it tests the emulator).

**Consequences.** One `pip install` replaces a toolchain hunt. The test binary is
not the firmware binary, but the tested modules are compiled from the same
sources with the same warnings (`-Werror`).

---

## D-013 — Defer the top-level licence, record the reasoning

**Context.** Adding a licence is a legal statement. libhmk will be linked
(GPL-3.0), so the combined work is GPL-compatible; the owner may still want a
different split.

**Decision.** No `LICENSE` file yet. [LICENSES.md](LICENSES.md) states the
situation, the recommendation (GPL-3.0-or-later) and the obligations that follow
from each dependency.

**Alternatives.** Assume GPL and add it (silently binds the owner); assume MIT
(incompatible with linking libhmk).

**Consequences.** The code is all-rights-reserved by default, which is safe but
means it cannot be distributed until decided. Phase 5 cannot ship without it.

---

## D-014 — Drive no GPIO in Phase 0 except the opt-in UART

**Context.** Almost every pin is unverified. Driving the wrong net can back-feed
a rail or fight an output.

**Decision.** `board_init()` configures nothing but the optional USART1 console,
which is off by default. The mailbox is the observability channel.

**Alternatives.** Blink an LED (no verified LED pin exists); toggle unknown pins
to probe them (destructive guessing).

**Consequences.** Phase 1 needs no pin knowledge at all, which is what makes it
safe to flash. Probing only happens in Phase 2 with a meter in hand.

---

## D-015 — Bitwise CRC-32 instead of a 1 KiB table

**Context.** CRC-32 is used at boot and for config records, not for streaming
data. Flash is the scarce resource at 120 KiB usable.

**Decision.** Bitwise implementation (8 steps per byte), table generated at
runtime only if a future phase needs speed.

**Alternatives.** Static 1 KiB table (faster, costs flash); hardware CRC (the
CH32V305 has a CRC unit, but its polynomial configuration is another unverified
register to get wrong).

**Consequences.** Tens of cycles per byte, irrelevant at boot. Revisit if config
records grow large.

---

## D-016 — Run the PLL from the crystal by default

**Context.** D-002 started with HSI because the crystal was unverified. It is now
verified present, verified starting (`HSERDY` inside ~50 ms) and verified at
8.07 MHz by measuring a 3x PLL against the tick counter. HSI is a percent-level
RC oscillator; USB High Speed needs far better than that, so the crystal is the
only usable reference for Phase 4.

**Decision.** `HE36_CLOCK_USE_HSE` defaults to ON with `HE36_CLOCK_HSE_HZ=8000000`
and PLL 18x. The bounded HSE wait and the HSI fallback stay in the code, so a
board with a dead crystal still boots at 8 MHz and reports `degraded`.

**Alternatives.** Keep HSI by default (saves nothing, costs accuracy); HSE-only
(turns a failed crystal into a non-booting board, which is the failure mode this
project cannot afford).

**Consequences.** Observed: `RCC_CFGR0 = 0x0001040A`, `RCC_CTLR = 0x03036483`,
tick 18.00 MHz, `clock_flags = 6`, heartbeat 10.16 Hz. HSI remains one switch
away via `-DHE36_CLOCK_USE_HSE=OFF` or `tools/build.ps1` without `-Hse`.

---

## D-017 — Measure peripheral semantics, never assume them

**Context.** Two assumptions produced a firmware that looked alive but ran its
timebase 8x too fast: that `SysTick.STCLK=1` selects HCLK/8 (as on ARM), and that
a `reset` returns every peripheral to its reset value.

**Decision.** Treat every peripheral bit as unverified until a measurement
discriminates between the candidates, and record the measurement in
[HARDWARE.md](HARDWARE.md). Two concrete results: on this die `STCLK=0` gives
HCLK/8 and `STCLK=1` gives HCLK; and `PLLMULL` writes are silently dropped while
`PLLON` is set.

**Alternatives.** Follow the community headers (both were wrong or incomplete for
this die); copy the EVT examples (they never set `STCLK` at all).

**Consequences.** Each new peripheral costs one discriminating experiment before
it is trusted. Phase 0 paid for that with two debugging rounds and now has a
timebase that matches the host clock to 0.3%.

---

## D-018 — Historical debugger/programmer findings (retired)

> This entry is a non-operational record only. It contains no approved device
> sequence. Do not reconstruct commands or recovery steps from historical notes.
> Exact-action authorization and a separately reviewed image-specific plan are
> required for any future device operation; see `FLASHING.md` and `RECOVERY.md`.

Historical programmer and debugger results were inconsistent. They did not
establish image contents, startup, or continued operation. Any former wrapper
claims of verification are withdrawn. `tools/flash.ps1` performs limited input
integrity checks only; it does not authorize or establish a device result.

---

## D-019 — Phase 4 targets USBHS on PB6/PB7

**Context.** The operator confirmed the keyboard is wired to `PB6`/`PB7`, which
are the USB2 (high-speed) pins on the LQFP64 package; `PA11`/`PA12` (USB1) are
not connected as far as is known.

**Decision.** Implement the USB device on `USBHS` (`USB2`, 480 Mbit/s) with a
full-speed fallback only if the PHY turns out to need external components the
board does not have.

**Alternatives.** USBFS on USB1 (wrong pins); bit-banged USB (absurd at this
rate).

**Consequences.** Phase 4 owns the `USBHS_IRQn` slot question (D-008) and must
confirm the PHY's external component count before promising High Speed. The
endpoint plan does not depend on that answer.

---

## D-020 — The flash allocation stops at 0x0801DFFF

**Context.** OEM images in this family keep a configuration or calibration window
in the last 8 KiB of the fast flash (`0x0801E000..0x0801FFFF`). Nothing in this
project needs that window yet, but overwriting it would destroy data this project
cannot reconstruct, and the OEM image is already gone.

**Decision.** `FLASH_SIZE = 0x1E000` (30 sectors of 4 KiB). Every erase in the
port is bounds-checked against that constant, so a bug in the wear-levelling
layer cannot reach the reserved window.

**Alternatives.** Use the full 128 KiB (no reserved window, more records); rely on
the wear-levelling layer to stay in range (a single off-by-one becomes
unrecoverable).

**Consequences.** 120 KiB for code plus records, which is still far above the
measured image size. Lifting the limit is a one-line change plus a deliberate
decision to spend the window.

---

## D-021 — One-hot active-low bank select, implemented inside the port

**Context.** libhmk's analogue layer assumes a binary-coded multiplexer: it hands
`analog_task()` a mux index and expects the port to drive `ADC_NUM_MUX_SELECT_PINS`
select lines. The HE36 has no multiplexer at all. It has three separate sensor
banks (`PC13`, `PC14`, `PB10`), one per twelve-key group, and they are one-hot
active-low: exactly one line is low at a time and the OEM disables the previous
bank before it enables the next.

**Decision.** Keep libhmk's interface (`ADC_NUM_CHANNELS 12`,
`ADC_NUM_MUX_INPUTS 12`, `ADC_NUM_MUX_SELECT_PINS 3`) and present the three banks
as "mux" indices 0..2 whose codes happen to be the one-hot masks {1, 2, 4}.
`bsp/he36/sensor.c` maps a code to a pin and drives the group low while the other
two stay high. The deviation never leaves the port.

**Alternatives.** Patch libhmk's mux code to understand one-hot (a permanent fork
burden); present the banks as twelve separate "mux" states (breaks the 12-channel
ADC sequence, which reads all twelve pins of one bank in one DMA run).

**Consequences.** libhmk still believes it is driving a 3-bit multiplexer, which
is harmless because it only ever uses the codes the port advertises. The
one-hot interlock (disable all, settle, enable one) is enforced in one place and
is covered by host tests.

---

## D-022 — Run the ADC at 18 MHz and document the deviation

**Context.** The ADC clock is `PCLK2 / ADCPRE` with ADCPRE in
`RCC_CFGR0[15:14]` (2, 4, 6 or 8). At 144 MHz the slowest divider still leaves
18 MHz, and the RM's stated maximum for this ADC is 14 MHz. There is no divider
that satisfies the datasheet at this system clock.

**Decision.** Use `/8` (18 MHz), the slowest setting available, with a 239.5-cycle
sample time (252 cycles total, about 14 us per channel). Record the deviation in
`adc.c`, here, and in [PERFORMANCE.md](PERFORMANCE.md) as an open risk.

**Alternatives.** Drop HCLK to 112 MHz or less so that `/8` lands under 14 MHz
(costs 22% of the CPU for the whole product, to serve a peripheral used at 1%
duty); accept 24 MHz with `/6` (worse, and no benefit).

**Consequences.** The conversions are accurate in every measurement so far, but
this is an out-of-spec operating point: it must be re-examined if readings drift
with temperature, and it is recorded as a deviation rather than a fact.

---

## D-023 — Treat ADC counts as ratios of VDDA, not as voltages, and never as travel

**Context.** The operator measured 3.03 V on VDDA and 3.82 V on the Hall sensors'
supply. There is no divider between the sensors and the ADC pins, and the sensor
output is not linear in key travel. A decimated 12-bit reading therefore means
`count/4095 * 3.03 V`, and the useful quantity is the distance from the key's own
resting count.

**Decision.** Store and reason about raw counts end to end. The port never
converts to volts, never assumes a 3.3 V reference, and never maps counts
linearly to travel. Calibration is per key: a baseline captured while the key is
at rest, subtraction against that baseline, and (from Phase 6) a per-key
non-linearity table in the shape the OEM uses.

**Alternatives.** Assume 3.3 V (2.3% error on every voltage, invisible and
permanent); assume linear travel (an actuation point that moves with every key's
magnet geometry).

**Consequences.** Thresholds are expressed in counts above baseline and are
per-key. The 3.82 V rail being higher than VDDA is also why the sensor output can
saturate near 4095: the code must treat 4095 as a legitimate reading, not as an
error.

---

## D-024 — Smoothing lives in the port, with the OEM's 1/8 accumulator

**Context.** The OEM image runs a twelve-sample accumulator that settles to about
1/8 of a step per new sample, and libhmk applies its own exponential filter
(`EMA_EXPONENT 4`) inside `analog_task`.

**Decision.** Reproduce the OEM's `1/8` accumulator in the port
(`he36_smooth_u16`) so the value published to libhmk already has the shape the
rest of the pipeline was designed for, and let libhmk's EMA be the second stage.
`analog_read()` returns the raw count, as libhmk expects.

**Alternatives.** Rely on libhmk's EMA alone (different noise floor, no way to
compare against the OEM behaviour); filter in `main.c` (the wrong layer).

**Consequences.** Two cascaded low-pass filters, which costs latency (a few
milliseconds, acceptable for a 1 kHz scan) and is documented in
[PERFORMANCE.md](PERFORMANCE.md). The dead band (up to 7 counts) is a property of
integer `1/8` smoothing and is part of the test suite.

---

## D-025 — Historical debugger observations (retired; non-operational)

> Detailed debugger sequences, measurements, and reader workflows from this
> record are withdrawn and intentionally omitted. Do not reconstruct or execute
> device procedures from historical notes. `tools/read_state.py`,
> `tools/status.ps1`, and `tools/revive.ps1` are retired stubs. Current
> restrictions are in `AGENTS.md`, `FLASHING.md`, and `RECOVERY.md`.

Past debugger sessions produced inconsistent read, start, and status results.
Those observations could not establish boot or continued operation. Programmer
acceptance is not runtime evidence. There is no generic read, revive, or
readback workflow. Any future device action requires a newly reviewed,
image-specific plan and exact current-session authorization.

## D-026 — Phase 4 targets USBFS (USB1), not USBHS

**Context.** D-019 chose USBHS on `PB6`/`PB7` from a datasheet pin table plus an
operator statement that the connector was on pins 58/59. Two further pieces of
evidence contradict that choice:

* the operator now reports that the USB2 high-speed pair `PB6`/`PB7` is **not**
  connected to the PCB;
* the stock HE30 image drives the USBFS block at `0x50000000` and installs its
  USB handler in vector slot 99, i.e. `USBFS_IRQn` (83) — not `USBHS_IRQn` (85);
* a USBHS build on this board (controller clocked, device pull-up asserted,
  `BASE_CTRL=0x39` read back) recorded **zero** host events with the connector
  cabled to a PC: `MIS_ST` showed no reset and no SOF, the frame counter stayed
  frozen, and no interrupt beyond the first arrived.

**Decision.** The USB image builds the TinyUSB WCH **USBFS** driver
(`dcd_ch32_usbfs.c`), sets `CFG_TUSB_RHPORT0_MODE = DEVICE | FULL_SPEED` and
`CFG_TUD_WCH_USBIP_USBFS = 1`, keeps USBHS out of the build, and clocks the
controller the way the vendor's USBFS example does: USB PLL from the crystal
(4 MHz reference), PHY alive, 48 MHz taken from the PHY (`CFGR2` bit 31 = 1),
`CFGR0[23:22]` left at PLL/3 = 48.000 MHz, then the USBFS AHB gate (bit 12).
The interrupt handler is `USBFS_IRQHandler` (IRQ 83, vector slot 99). The
`platform/ch32v305/ch32v30x.h` stand-in grew the `USBFSD`/`USBOTG_FS` block,
copied field for field from the SDK header, because TinyUSB's USBFS driver needs
it.

**Consequences.**

* `platform/ch32v305/usb_hs.c` is no longer compiled; it is kept as the
  high-speed reference in case the pins are re-traced and USBHS turns out to be
  the connector after all.
* The USB descriptor set is full speed only: the device qualifier and the
  other-speed configuration are compiled out (`TUD_OPT_HIGH_SPEED == 0`). A
  full-speed device that advertises a qualifier makes the host ask for a
  configuration that can never be served.
* The pin *names* at MCU pins 58/59 remain unresolved (grade U): the datasheet
  numbering says `PB6`/`PB7`, the operator says those are not connected. A
  continuity check from the USB-C contacts to pads 44/45 (`PA11`/`PA12`) versus
  58/59 settles it; until then, treat a failure to enumerate as evidence about
  the wiring, not just about the firmware.

**Status.** Superseded by D-027. The image built and was flashed, and it did not
enumerate: the connector pair is `PB6`/`PB7` after all.

## D-027 — Phase 4 returns to USBHS on `PB6`/`PB7`, serviced by polling

**Context.** D-026 was written on three pieces of evidence, and the decisive one
turned out to be a measurement artefact:

* the operator's "`PB6`/`PB7` is not connected" statement was withdrawn by the
  operator, who re-traced the connector to MCU pins 58/59;
* the USBFS build recorded one suspend and zero bus resets on `PA11`/`PA12`, which
  is what an unconnected pin pair looks like;
* the USBHS build's "zero host events" was not a wired-up board: the same image
  on the same pins, once it was actually serviced, negotiated high speed and
  enumerated.

The reason a correct controller state produced no enumeration was found by
halting the core and reading the core CSRs and the PFIC:

| Observation | Value |
| --- | --- |
| `mcause` | `0x80000055` — interrupt 85 (`USBHS_IRQn`) *was* delivered once |
| `mstatus` | `0x00007888` — `MIE` set, so interrupts were globally allowed |
| PFIC `ISR` word 2 | `0x00200000` — IRQ 85 pending and stuck pending |
| PFIC `IENR` (all eight words) | reads `0` before **and** after a write of `1 << 21` to `0xE000E108` |
| `INT_FG` | `0x25` — `BUS_RST`, `SUSPEND` and `SETUP` latched, never cleared |
| `MIS_ST`/`SPEED_TYPE` | `0x21` / `1` — high speed negotiated |

So the controller latched the flags a host reset and a SETUP packet produce, the
core recorded interrupt 85 in `mcause`, and then the PFIC never delivered
another one while the pending bit stayed set. The PFIC enable register cannot
even be read back on this part, which makes `NVIC_EnableIRQ` unverifiable here.
The host-visible symptom was exactly "Device Descriptor Request Failed": the
device pull-up was up, so the host reset the port and asked for the descriptor,
but nothing ever acknowledged endpoint 0 because the bus-reset event never
reached the DCD, so `EP0` stayed at NAK.

**Decision.** USB stays on **USBHS** (`0x40023400`, `USBHS_IRQn` 85), with the
vendor clocking (D-019): USB PLL from the crystal, PHY PLL alive, 48 MHz from the
PHY, AHB gate bit 13. The device controller is serviced from the **main loop**:
`he36_usbhs_poll()` reads `INT_FG` and, when any enabled flag is set, calls
TinyUSB's `dcd_int_handler()`. `USBHS_IRQHandler` remains wired and calls the
same `usbhs_service()` routine, so an interrupt that does arrive is harmless and
the counters count events rather than deliveries.

**Evidence it works.** With the keyboard on the cable and the image running:
`DEV_AD` holds the address the host assigned, the bus-reset and transfer
counters advance (`snap[3]`, `snap[4]` in the mailbox), and Windows binds
`USB\VID_1209&PID_0001\HE36R-0001` as "USB Input Device" plus
`HID\VID_1209&PID_0001\...` as "HID Keyboard Device", with no unknown device
left on the port.

**Alternatives rejected.** Polling only (no reason to drop a working handler);
keeping the interrupt as the only path (measured not to work); moving to USBFS
(D-026, disproved by this enumeration).

**Consequences.**

* Nothing in the USB path may assume the PFIC delivers an interrupt on this
  board. Any future interrupt-driven peripheral (ADC/DMA completion, timers) has
  to be validated the same way before it is relied on.
* `he36_usbhs_poll()` must be called at least once per millisecond; a key scan
  that blocks longer than a few milliseconds will start dropping SETUP packets
  and must feed the controller in between.
* `platform/ch32v305/usb_fs.c` stays in the tree as the reference path but is
  not compiled.
* Q6 stays open: how the stock image enumerated through the USBFS block when
  only pins 58/59 reach the connector.

**Status.** In flash and running. Enumeration verified on a Windows host
(`USB\VID_1209&PID_0001\HE36R-0001`), and the interrupt IN endpoint is collected
by the host: 76 of 76 offered empty reports completed, which is what a host
polling `EP1` looks like.

## D-028 — LED data at 2.25 MHz, LED power enabled on `PA9`/`PA10`

**Context.** The LED transport was written from `wiring.json`: PB15 = key-chain
data (SPI2 MOSI), PB5 = bar-chain data (SPI1 MOSI), addressable chain, order
`GRB`, 36 + 5 pixels. It was clocked at 4.5 MHz with the `{0x8, 0xE}` nibble
pair, and `PA9`/`PA10` were left at their reset state because this project listed
them as "unverified, do not drive".

The donor firmware for this keyboard family (the `he30-v0.28` sources in
`epomaker-he30-alternate-web-driver`) says otherwise on two points:

* its LED SPI runs at **2.25 MHz** on both chains (`CTLR1 = 0x364`, i.e. MSTR,
  SSM/SSI, 8-bit, `BR = 4` → /32 from a 72 MHz APB1), with the same
  `{0x8, 0xE}` nibble pair we already used;
* `PA9` and `PA10` were traced by the owner to keyboard **LED VCC** through a
  high-side switch, and its bring-up drives both **high** as push-pull outputs
  ("both HIGH based on the user-traced NPN/P-MOSFET high-side switch
  topology"). Its sibling binary drives them low or leaves them floating.

**Decision.** The key chain uses 2.25 MHz (SPI2 APB1/32). After the bar
remained dark at 4.5 MHz, the operator requested a red-only test at 2.25 MHz SPI
and 562.5 kbit/s encoded RGB data; this uses SPI1 APB2/64 for the five-pixel bar
and retains SPI2 APB1/32 for keys. Each RGB bit is encoded as four SPI bits.
All illuminated key and bar pixels, including boot indication, are red-only
(G=B=0). `he36_led_init()` drives `PA9`/`PA10` high as push-pull outputs, setting
the output latch before switching the pins from input to output so the enables
rise without a low glitch. The bar frame is exactly five pixels; the key frame
keeps its existing padded length.

The operator-authorized rate/color/PA9 sweep tested SPI1 rates 9, 4.5, 2.25,
1.125 and 0.5625 MHz, each with PA9 low and high. It enumerated but the operator
saw no bar illumination; PA9 active polarity remains unknown. A subsequent
static PB5 GPIO diagnostic alternated low/high once per second. The operator
measured approximately 0 V / 3 V at PB5, confirming a changing MCU pad level but
not the route to the bar or the SPI waveform.

Historical operator reports describe a temporary connection between key-chain
and bar-chain data points, after which the bar reportedly illuminated. The exact
points and electrical conditions were not independently verified. Do not
reconstruct or repeat this wiring experiment: independently driven outputs may
be connected in the reported setup.

A later software-output image reportedly illuminated the bar with visible
flicker. Source review identified timing and inserted-gap concerns, and a
subsequent software-timed implementation attempted to address those concerns.
These reports do not establish signal waveform, component compatibility, or
present device behavior. This decision record contains no LED wiring or test
procedure.

**Consequences.**

* The pin mapping and switch topology remain unqualified. Historical static
  voltage and visual observations are not an electrical acceptance measurement.
* `PA9`/`PA10` can no longer be used for a diagnostic UART without disabling LED
  power (`HE36_DIAG_UART` must stay off, or move).
* The LED part is still unidentified, so the frame order (`GRB`) and the exact
  bit timing remain assumptions that the equal-channel grey in the bring-up
  image deliberately hides.

**Historical status only.** Past builds and programmer output are not evidence
of current device state or of waveform/lighting acceptance. The recorded
software-timing candidate digest is retained for artifact identification only.
SPI routing, fitted LED part, power behavior, waveform timing, and visual
acceptance remain unqualified. Do not use this status entry as a test or
deployment instruction.


## D-029 — Two flash arrays, one rule: hot code fast, everything else slow

**Context.** The CH32V305RBT6 exposes 128 KiB of flash at `0x08000000` and a
second, larger array at `0x08020000`. Until now the project treated the second
array as "the slow one from the datasheet" and reserved the last 8 KiB of the
first one for settings (D-011, D-020) without ever measuring either claim. The
owner asked for a performance-aware layout: keep the latency-critical path in
fast flash, put settings, profiles and bulk assets in slow flash, and verify the
second array instead of trusting the part number.

**What was measured** (probe `he36_flashprobe`, tick counter at 18 MHz, both
arrays read with the same code; `mcycle` is unusable on this core, it reads 0):

| Workload | Fast | Slow | Ratio |
| --- | ---: | ---: | ---: |
| 25,600 half-word data reads | 16,204 ticks | 145,453 ticks | 8.97x |
| 200 calls, 65-instruction loop | 1,828 ticks | 15,027 ticks | 8.20x |

Both arrays are real and writable: a zero-word program at `0x0801E000`,
`0x08020000`, `0x08030000`, `0x08040000`, `0x08060000` and `0x08070000` read back
as zeros. Unprogrammed flash on this die reads a uniform `0xE339E339` pattern, not
`0xFFFFFFFF`, so "erased" cannot be detected with a `0xFF` scan.

**Decision.** The linker script splits flash into three named regions -
`.fast_text`/`.text` in `0x08000000`-`0x0801DFFF`, an 8 KiB configuration window
at `0x0801E000`, and `.slow_text`/`.slow_rodata` at `0x08020000`-`0x08077FFF` -
with placement macros in `he36_memory.h` and asserts for every boundary.

* The whole per-keystroke path stays in fast flash: scan ISR, ADC pass, filtering,
  Rapid Trigger, HID assembly, USB polling, and their tables.
* Settings records, profiles, bulk assets and cold code (self-test, diagnostics)
  are what slow flash is for. An 8x instruction-fetch penalty inside an interrupt
  handler would be paid 1000 times a second; a settings read is paid once.
* Hot configuration is cached in SRAM by the module that owns it, so a keystroke
  never reads flash.
* Nothing moves to slow flash to save space while fast flash has room - about
  105 KiB of it, at 15.8 KiB used. Relocation is a response to a full fast array,
  not a default.

**Consequences.**

* Every build now writes `build/artifacts/<image>-memory.md` next to the map
  (`tools/memory_report.py`), with per-region utilisation, per-section placement,
  the largest symbols per region and the stack headroom. A build that quietly
  moves the scan loop into slow flash would show up there and in the report's
  slow-flash section.
* The configuration window is protected three ways: a linker assert, a validator
  check, and `he36_flash_*` refusing every address below `0x0801E000`. A firmware
  reflash can therefore never eat the settings, and the settings path can never
  eat the firmware.
* The layout costs nothing today and cannot be retrofitted cheaply later, which is
  why it exists before the application layer does.

## D-030 — Historical persistence observations (unqualified; Phase 7 blocked)

**Context.** Phase 7 needs a place for calibration records and user profiles. The
historical design used two A/B record slots with payload CRC, sequence number and
payload-then-header order. Production `store.c` now has host-only NOR simulation
coverage, but still lacks metadata CRC and a final commit marker; it is
experimental and not qualified for device use.

**What the hardware said.**

* The first save wrote a record into slot A (`0x0801E000`), and loading it back in
  the same session returned the right length, sequence number and CRC-32.
* A second save, into slot B (`0x0801F000`), could not overwrite the slot, and
  after a reset slot A read `0xE339E339` again - the pattern that unprogrammed
  flash shows on this die.
* A sector erase reports success and holds the controller busy for about 10 ms,
  with `STATR = 0`, `WRPRTERR` clear and no timeout; the controller believes it
  erased. The debugger, reading through the same address from an independent
  master, agrees with the array rather than with the core's post-write read.

**Decision.** The default image remains RAM-backed. The opt-in libhmk candidate
described below is available for physical qualification. The historical hardware
statements are not current evidence or instructions.

**Historical hypothesis only.** Earlier notes proposed a `.ramfunc` test. Do not
run it: the SRAM-code split is prohibited, and any future diagnostic requires a
new reviewed plan and exact current-session authorization.

**Consequences.**

* `AGENTS.md` forbids a flash write below `0x0801E000` and forbids relying on
  persistence until this entry is updated.
* The failure mode is recorded with its evidence, so this is not re-litigated from
  scratch: docs/MEMORY_MAP.md §1 "Persistence" carries the numbers.

D-011 and D-020 remain the allocation decisions; this supersedes only their
assumption that the slow array is merely "slower", and their assumption that a
write will survive a power cycle.

## D-031 — A keyboard is unplugged all day: USB recovery is a bounded ladder

**Context.** The owner's requirement was blunt: "make a way so that disconnect,
reconnect the keyboard still make it functional". The defect that motivated it
was real: Windows showed `Code 43` for the port after the device lost contact
mid-session, and plugging the cable back in did not always recover it without a
power cycle.

**What the hardware does and does not offer.**

* The controller has no "cable pulled" event. `INT_FG` reports bus reset,
  transfer, suspend, FIFO overflow and setup; none of them fires when the
  connector is pulled, because the PHY simply stops seeing the bus.
* `FRAME_NO` (11 bits) is the only host-liveness signal: it advances with every
  host frame and stands still when nobody is sending frames. Measured: 8000
  frames/s with a host attached, static with none.
* `tud_disconnect()`/`tud_connect()` are **no-ops on this port**: TinyUSB's WCH
  USBHS DCD implements neither `dcd_disconnect` nor `dcd_connect`. The only real
  detach is clearing `USBHS_DEV_PU_EN` (bit 4 of `USBHSD->CONTROL`), i.e. dropping
  the D+ pull-up.
* `tud_deinit(0)` + `tusb_init()` is a complete re-initialisation: class driver
  `deinit`/`init`, endpoint re-configuration, PHY re-programming and a fresh
  interrupt mask. The USBHS interrupt is masked for the duration so a latched
  event cannot be dispatched into a half-torn-down device stack.

**Decision.** Three recovery primitives, tried cheapest first, driven by the
pure watcher in `src/usb/usb_watch.c` (host-tested in `tests/test_usb_watch.c`):

| Silence | Action | Cost |
| --- | --- | --- |
| 400 ms | re-attach: pull-up down 60 ms, up again | host re-enumerates |
| +800 ms | rebuild: `tud_deinit` + PHY reset + `tusb_init` | device state lost |
| +800 ms | re-attach | |
| +800 ms | rebuild | |
| +800 ms | request a system reset | whole chip restarts |

* **Nothing happens before the first host frame has been seen.** A keyboard on a
  charger, or on a port that never enumerated, has no host to recover, and a
  self-reboot there would produce exactly the reboot loop that a `gave_up` flag
  would have to stop. A reset also restarts the count at zero, so the ladder
  cannot re-arm itself.
* **Suspend suppresses the ladder.** A host that selectively suspends an idle
  keyboard stops sending frames, which looks identical to an unplug. The DCD
  raises `SUSPEND`, and `tud_suspend_cb` marks the session; the next frame also
  clears the mark, because this DCD never emits a resume event.
* **Every attempt is counted in `usb[4]`** of the debug mailbox, so
  "did that replug recover by itself, or did the operator power-cycle?" is a
  measurement rather than an impression.

**Consequences.**

* `AGENTS.md` now forbids adding a recovery path that is not bounded by
  "a host was seen" and by the attempt budget.
* The ladder is deliberately in the main loop, not in the USB interrupt: the
  actions take tens of milliseconds and must never run inside a handler.
* `he36_usbhs_frame()` and `he36_usbhs_pullup()` are the only two platform
  entry points the session code needs; both are in `platform/ch32v305/usb_hs.c`
  with the register fact that justifies them.

## D-032 — The shipping clock is HSI 8 MHz x 18 = 144 MHz, not the crystal

**Context.** `HE36_CLOCK_USE_HSE=ON` was tried on hardware and produced a board
with no LEDs and no USB: the image was alive but its timebase was wrong, which
in this firmware means no LED frames and no USB PHY clock.

**Evidence.** With the HSE path selected the board goes dark. The clock plan
multiplies by 18; 8 MHz x 18 = 144 MHz is the SYSCLK the measurement expects,
so the applied crystal frequency is **not** 8 MHz - a 16 MHz crystal would give
288 MHz and an 8 MHz crystal would be indistinguishable from the current path.
The crystal's frequency on this board is therefore unproven, and the ESIG
register does not state it either.

**Decision.** HSI x 18 is the shipping configuration. The mailbox reports
`clock_src = 0` (HSI) and `clock_flags = 0x2` (crystal present, not the source)
so a reader can tell the paths apart. `HE36_CLOCK_USE_HSE` stays as a build
option, off by default, and turning it on requires measuring the crystal first
(a scope on the OSC pin or a clock-output experiment, not a guess).

**Consequences.**

* No image may be built with `-Hse` and flashed without a board that has been
  verified to run that way. `tools/build.ps1` passes the option explicitly on
  every configure for exactly this reason.
* The USB 48 MHz clock comes from the PHY (`HE36_USB48M_FROM_PHY=ON`) rather
  than from the PLL, so the HSI/SYSCLK choice cannot disturb enumeration.

## D-033 — Historical debug-link observations (retired; non-operational)

> Historical debug-link reports only. No command sequence or recovery procedure
> is retained here. The legacy reader and recovery scripts are disabled stubs.

Past sessions reported inconsistent debugger access and device availability.
These reports are not current device facts and do not establish a generic read,
start, or recovery method. Any future device action requires a new reviewed
plan and exact current-session authorization; see `AGENTS.md`, `FLASHING.md`,
and `RECOVERY.md`.

## D-034 The USB watcher has two rules, because USB has two failure modes

**Status**: accepted, implemented, host-tested (2026-11-25).

**Context**. After D-031 there was exactly one rule: frames stop -> detach,
rebuild, reset. Measurement on this board produced a second, opposite case:
`INT_FG=0x25` with the bus reset latched but never serviced, EP0 answering NAK
forever, the host sending SOFs the whole time and Windows reporting `Device
Descriptor Request Failed`. Under D-031 that device looks perfectly healthy -
the frame counter is moving - so nothing ever recovers it.

**Decision**. `he36_usb_watch_step()` now takes `mounted` as well as `frame`
and `suspended`, and applies two independent rules:

1. *Silence*, as in D-031: no frames, no suspend, 400 ms then the five-step
   ladder.
2. *Stalled enumeration*: frames arriving but not configured for 3 s -> one
   rebuild. Capped at 3 per configuration; a successful mount refunds the
   budget.

Two details that are easy to get wrong and are therefore tested:

- `mounted` must **not** veto the silence ladder. TinyUSB keeps
  `cfg_num != 0` until the next bus reset, so a device that is unplugged while
  configured stays "mounted" forever; treating that as liveness would disable
  the only rule that recovers it (`test_watch_mounted_does_not_block_...`).
- A rebuild resets the enumeration timer, because a rebuild is itself a
  detach: the host starts over and deserves the full delay.

**Rejected alternatives**:

- *Remote wake-up as a liveness probe.* The WCH USBHS DCD implements
  `dcd_remote_wakeup()` as an empty function, so the device cannot ask a
  suspended host whether it is listening. Without that probe, suspending is
  indistinguishable from being unplugged, and detaching on suspend would break
  "press a key to wake the machine" and churn on every idle laptop. Hence
  suspend still suppresses rule 1 completely (documented in `docs/USB.md` §5).
- *A bus-reset counter plus a "did we get a SETUP" timer.* It needs the same
  time constant, the same cap, and one more hardware counter to keep honest;
  `tud_mounted()` already carries the information and is available in the loop.
- *Rebooting the chip on a stalled enumeration.* The host is demonstrably
  present and its port is fine, so a chip reset would throw away the scan
  state, the calibration and the LED state to fix a peripheral that a rebuild
  alone repairs.

**Consequence**. `tests/test_usb_watch.c` grows to ten tests / 114 015 host
checks, including the budget exhaustion (`enum_attempts == 3`, then silence
forever) and the slow-but-successful enumeration that must not be punished.

## D-035 — Historical USB reconnect proposal (retired; non-operational)

> The former reconnect acceptance procedure and its device commands are
> withdrawn. Do not reconstruct a test from historical notes. No flash, read,
> reset, unplug/replug, or power-cycle procedure is approved here.

The former proposal relied on debugger telemetry and physical reconnect cycles;
those premises were not reliable evidence of device behavior. Offline verdict
logic is host-only and does not qualify hardware. Any future acceptance needs a
new reviewed plan and exact current-session authorization.

## D-036 — Blocking waits pump the polled USB controller

**Status**: accepted, implemented, verified on hardware (2026-11-25).

**Context**. The keyboard image polled the USBHS device controller from the main
loop (D-027) and had two multi-millisecond blocking sections in that same loop:
the LED transport (`he36_led_show()`: 41 pixels, ~2 ms of SPI) and the sensor
settle delay (`he36_delay_us()`). At high speed a control transfer that goes
unanswered for a few milliseconds is a host timeout, not a NAK the host will
retry, so enumeration succeeded only when the descriptor exchange happened to
land between two LED frames.

Measured, with the keyboard on this PC and a sampling harness waiting for it:

* Windows: `USB\VID_0000&PID_0002\...` — **"Unknown USB Device (Device
  Descriptor Request Failed)"**, `CM_PROB_FAILED_POST_START`;
* the controller: `FRAME_NO` advancing (49 480 at boot), `INT_FG=0`,
  `DEV_AD=27` — the address was assigned, so `SET_ADDRESS` completed and the
  very next control read was the one that timed out;
* the watcher's stall rule fired (`re-attaches 2, rebuilds 1`) and the rebuild
  did not help, because the blocking sections were still there.

This is the same *symptom* as D-033's latched-SETUP bug and the D-031 "Code 43"
report, with a different cause: the DCD was being serviced, just not often
enough.

**Decision**. A pump hook in the platform layer, installed by the application
once TinyUSB owns the controller:

1. `he36_pump_set(fn)` / `he36_pump()` in `he36_platform.h`; the pointer is
   null until `tusb_init()` has run, so early delays are unaffected — calling
   the device poll before the stack's queues exist would be worse than not
   calling it at all;
2. `he36_delay_us()` calls it every 64 loop iterations (a few microseconds);
3. `led_spi_send()` calls it after every byte (3.5 us at 2.25 MHz);
4. `main_kbd.c` installs `he36_usbhs_poll` immediately after `tusb_init()`.

**Evidence**. Same cable, same host, same image otherwise: before, the port sat
in "Descriptor Request Failed" for 22 s across two rebuilds; after, Windows binds
`USB\VID_1209&PID_0001\HE36R-0001` and
`HID\VID_1209&PID_0001\6&20CDC9E6&0&0000`, both `OK`, and the error node is
gone.

**Consequences**. Any new blocking wait in the hot path must pump, or it
reintroduces this failure intermittently — the worst possible failure mode,
because a slower build, a different host or a warmer room changes where the
frame lands. `AGENTS.md` §2b makes that a rule.

## D-037 — Unchanged LED frames are re-sent, so a rail glitch cannot leave the keyboard dark

**Status**: accepted, implemented (2026-11-25); the operator's confirmation that
the lights return on their own after a replug is still owed.

**Context**. The strips latch the frame they were last clocked and forget it
when their own supply dips. The MCU and the strip rail do not power-cycle
together: with the WCH-Link attached, the debug link's 3V3 keeps the chip
running when the keyboard's cable is pulled, so the strip supply comes back with
the firmware still in its idle state. The LED update used to be purely
event-driven — one frame per key event — so the keyboard came back **dark and
stayed dark until a key was pressed**, which is exactly what the operator
reported after the first replug cycle ("the keyboard did not light up after
cycle").

**Decision**. The frame is re-sent when a key changed (rate limited to 40 ms,
because `show()` blocks) **or** when nothing has been sent for 2 s. Cost: 1.2 ms
per 2 s, 0.06 % of the loop; `reserved[1]`/`led_frames` counts the frames, so
"is the keepalive running" is a mailbox read, not a guess.

**Rejected alternatives**:

* *Re-show only when the USB session reports a mount or an unmount.* Mount is a
  host event, not a rail event: in the reported failure the rail came back
  while the host saw nothing at all, and in the reverse case (host present,
  strip rail late) there would be no event either.
* *Re-show on every loop pass.* 1.2 ms per pass is a 1.2 ms hole in the USB
  service every pass — D-036 all over again.

**Consequences**. `docs/USB.md` §4 and §5 record the behaviour. The idle red is
now persistent enough to be an "is it alive" indicator, which is what the
operator needs before any host-side tool exists.

## D-038 — Historical debugger-read finding (retired; non-operational)

> This is evidence history, not a read/revive procedure. Detailed commands and
> measurements are withdrawn. `tools/read_state.py`, `tools/status.ps1`, and
> `tools/revive.ps1` are disabled stubs. Do not reconstruct a workflow from
> archived notes.

Historical debugger reads appeared to affect device execution and USB
availability, while subsequent start/read results were inconsistent. These
reports do not establish current device state or a safe diagnostic method. No
generic live reader or recovery procedure is approved. A future device action
requires a newly reviewed plan and exact current-session authorization.

## D-039 — Nothing in the hot path may block while the host is enumerating

**Status**: accepted, implemented (2026-11-25); enumerate-stability test still
to be run from a clean host port.

**Context**. D-036 made blocking waits pump the polled controller, which fixed
the descriptor timeout under load. It did not answer the other half of the
question: the first LED frame of a boot (~2 ms of SPI with 41 pixels) lands
within milliseconds of `tusb_init()`, i.e. exactly inside the window where the
host is fetching device, configuration, string and HID descriptors. The pump
runs inside that transfer (D-036), but the *host* also has to survive a device
that is slow on the very first control request after reset.

**Decision**. The keyboard image treats the bus as "enumerating" until the
host's frame counter has moved *and* `tud_mounted()` is true. The LED push is
gated on `!enumerating`, the boot signature is a bar-only flash of 200 ms at a
scaled brightness instead of a full-white keyboard, and `HE36_LED_LEVEL`
(CMake, `tools/build.ps1 -LedLevel`) scales every strip level so a build can be
tested with the strips dark without removing the LED code.

**Evidence**. With the strips dark (`-LedLevel 0`): 20 s undisturbed, then one
read — `uptime 21.500 s`, `heartbeat 86`, `frames 50 068`, `mounts 1`,
`re-attaches 0`, and Windows held `OK Keyboard` + `OK HIDClass`. With the
strips at 100 %: 25 s undisturbed, `uptime 26.500 s`, `frames 58 546`,
`re-attaches 0`, Windows `OK` again. No brownout, no reboot, no re-attach, at
either brightness, so the rail is not the variable that was failing — the read
in D-038 was.

**Consequences**. The boot signature no longer proves "all 36 strips work"; the
key-press LED path does, and a `-LedLevel 100` build must still be checked by
eye once. Boot flash current is now ~1/7 of what it was, which matters if the
board is ever run from a supply weaker than a PC port.

## D-040 - The watchdog is armed before anything else can hang, and it is only
armed once the LSI is really running

**Status**: accepted, implemented, and measured on the board (2026-11-25).

**Context**. The failure the operator keeps reporting is a keyboard that is
powered, lit and silent: nothing in the stuck core can recover it, and the only
remedy left is unplugging the cable. `platform/ch32v305/iwdg.c` exists for
exactly that case - an independent watchdog that is already counting when the
main loop stops - and `src/app/main_kbd.c` arms it before the clock stage, the
LED signature, the ADC and USB.

What the first shipped image actually did, read from the mailbox of a running
keyboard:

    log       watchdog did not arm

So the protection existed in the source and not on the chip, for as long as the
file has existed. The cause is one missing line: the IWDG is clocked from the
LSI, and the LSI is an ordinary RCC oscillator that software has to switch on
(`RCC_RSTSCKR` bit 0 `LSION`, bit 1 `LSIRDY`). With no LSI clock the prescaler
and reload writes never take effect, `IWDG_STATR.PVU/RVU` stay set, and
`he36_iwdg_start()` returns -1 - which is the *safe* failure, and also a silent
one.

**Decision**.

1. `he36_iwdg_start()` enables the LSI and waits for `LSIRDY` (bounded spins)
   before it touches `IWDG_PSCR`/`IWDG_RLDR`.
2. A failed first arm is not final: the main loop retries once a second and
   logs `watchdog armed late`, because a cold LSI can be slower than a warm one
   and an unarmed watchdog is the loss of the last line of defence.
3. The armed state is published in the mailbox (`boot_actions` bit 24), so the
   next person does not have to guess whether the protection was real.

**Historical evidence note.** A past debugger report described a watchdog
status read, but the live-reader workflow is retired and the result is not
current device evidence. `he36_iwdg_reset_flags()` preserves the reset-cause
field for software diagnostics; hardware watchdog behavior remains unconfirmed.

**Consequences**. An 8 s timeout is configured
(`HE36_KBD_WATCHDOG_MS`) to accommodate the cold-start software ladder. This is
a design setting, not evidence that watchdog recovery works on hardware or a
generic recovery guarantee.

## D-041 - A cold start is not a warm one: a bounded bring-up ladder, a
two-second detach, and a re-probed USB reference

**Status**: accepted, implemented, flashed (2026-11-25); one physical cold plug
still to be observed.

**Context**. The watcher of D-031 refuses to act until a host has spoken to this
power-up, which is right for a cable pulled mid-session and wrong for the case
that actually hurts: a power-up after which no host ever speaks. In that state
the watcher's own latch disables every recovery it owns, so the keyboard waits
forever. Nothing in the firmware ever repeats the one operation that is not a
digital re-initialisation: a reset of the chip, which alone replays the
analogue start-up (crystal, PHY, regulators).

**Decision**. A second ladder, `he36_usb_boot_step()` in `src/usb/usb_watch.c`
(pure, host-tested), runs while no host frame has been seen since power-up:

- nothing for 1.2 s, so a host that is simply slow to start is left alone;
- then a re-attach, a rebuild, a re-attach, a rebuild at 2.5 s spacing;
- then one chip reset, at most three per *power-up* - the count lives in the
  `.noinit` mailbox, so a reset cannot reset its own budget;
- after the budget is gone, a re-attach every 5 s, forever, never a reset.

Three further rules came out of measuring it:

1. **The detach before a host has spoken holds the pull-up down for 2 s**, not
   the 60 ms used mid-session (`HE36_USB_SESSION_COLD_DETACH_MS`).
2. **The ladder latches.** Once a host frame or a mount arrives, it answers
   NONE for the rest of the power-up, so a caller that keeps polling can never
   detach a working keyboard.
3. **The USB reference is re-probed on every cycle.** The clock stage has a
   finite HSE budget and records an HSI fallback in `clock_flags` bit 3; a
   USBHS link clocked from HSI cannot complete a high-speed handshake, so a
   one-shot analogue probe must not decide the fate of the power-up. When the
   crystal appears late, the session rebuilds the stack and clears the bit.

**Evidence** (all measured this session, with `tools/read_state.py`):

- A port that Windows had given up on, after a debugger system reset:
  `SPEED_TYPE 0` (full speed), `MIS_ST 0x05` (SUSPEND), `bus resets 5`,
  `DEV_AD 0`, `desc device 0`, `mounts 0` - the host reset the bus five times
  and never completed a descriptor request; the keyboard was absent from
  Device Manager for 67 s.
- Two 60 ms pull-up dips and a full `tud_deinit()`/`tusb_init()` rebuild left
  that state unchanged.
- The line-state samples prove a detach reaches the wire: with the pull-up down
  `USB_SUSPEND[5:4]` reads SE0, after it is restored it reads J. So "the host
  ignored our detach" and "our detach never happened" are now distinguishable
  without a scope.
- The first boot after the 2 s hold enumerated at high speed: `SPEED_TYPE 1`,
  `MIS_ST 0x21`, `bus resets 1`, `desc device 3`, `mounts 1`, `DEV_AD 32`,
  `re-attaches 0` in the bring-up counters.
- The watchdog now reports `armed` on the first attempt (D-040).

**Consequences**. A power-up that no host answers is no longer permanent: the
keyboard detaches and re-attaches like a cable removal, then resets itself a
bounded number of times, then keeps offering itself every 5 s. A keyboard on a
charger cycles its pull-up every 5 s and never resets. What is still unproven is
the *first* enumeration on a real cold plug - that needs one physical unplug,
because a debugger reset never dips the rails.



## D-042 - Enter canonical flash before PC-relative startup address setup

**Evidence:** RM CH32F/V20x_V30x_V31x V2.4 section 1.3 (printed p.17;
local reference `build-tests/docs/CH32FV2x_V3xRM.pdf`) maps program flash at
zero on reset. The prior keyboard image starts with `0x56f0106f` (JAL),
landing at alias PC `0x00001d6e`, not linked PC `0x08001d6e`. Its next
AUIPC/ADDI sequences consequently initialise gp to `0x18000000` and sp to
`0x18007e00`, rather than SRAM. The data destination is GP-relaxed and also
wrong. This is a statically demonstrated startup defect, before main or its
watchdog/USB recovery. It explains why manually setting PC to `0x08000000`
can conceal the failure; physical cold-boot resolution is not yet verified.

Replace the relative entry with non-relaxed LUI/ADDI/JALR to the absolute
`handle_reset`. Retain the 64-byte vector alignment and all memory windows.
The linker now requires a 12-byte trampoline; the ELF validator checks its
actual instruction encoding and canonical target. `tests/test_reset_entry.py`
independently executes entry instructions at both PC mappings and reproduces
the old JAL failure. Do not use a successful debugger release as cold-boot
acceptance. No option bytes, boot pins or clock parameters were changed.

**Confirmed on the board.** The operator power-cycled the keyboard after the
trampoline was flashed and reported it working (2026-11-25), which is the
evidence this decision was waiting for: on a real cold boot the entry lands in
canonical flash, not only under a debugger. What is still unproven is the
sustained case - repeated power cycles, and a cold plug into a host that is
slow to enumerate - not the entry instruction sequence itself.

## D-043 - The measurement channel is a second HID interface, because the
keyboard's own interface cannot be opened from user mode

**Status**: accepted, implemented, flashed, and answering on the host. The
first two versions of the report descriptor were rejected by Windows; the third
enumerates (see below).

**Context**. The one thing the operator has not been able to confirm is the
whole key matrix: names, order, every one of the 36 keys, press and release,
several keys at once. The firmware already publishes per-key raw, filtered and
baseline values plus a scan counter into the 236-byte window at `0x20007E00`,
but reading that window with the probe halts the core (D-038) - so every
session that reads it destroys the state it was trying to observe, and none of
it can be done while the operator types. A channel that lives on the same cable
as the keystrokes is the only one that can be read while the keyboard is doing
its job.

**What was tried first, and what it measured.** The obvious design is one more
top-level collection inside the existing keyboard interface: no new interface,
no new endpoint, and the keyboard's configuration descriptor stays untouched.
It cannot be read from Windows. Against the running keyboard image:

    CreateFileW(path, GENERIC_READ | GENERIC_WRITE, share=3) -> ERROR_ACCESS_DENIED
    CreateFileW(path, GENERIC_READ,                share=3) -> ERROR_ACCESS_DENIED
    CreateFileW(path, GENERIC_WRITE,               share=3) -> handle
    HidD_GetFeature(handle)                                 -> FALSE

`kbdhid`/`kbdclass` own the keyboard interface for the life of the device and
share it with nobody, so any handle that can read is refused and any handle
that opens cannot read a report. The collection is unreachable by construction,
not by a bug in the descriptor.

**What the host did to the first three descriptors.** The interface enumerated
and then failed to start. `USB\VID_1209&PID_0001&MI_01` showed Code 10 with
`ProblemStatus` `3221225657` = `0xC00000B9` = `STATUS_COULD_NOT_INTERPRET`
(`ntstatus.h`), which is `hidparse` refusing the report descriptor at start,
not a driver or an endpoint problem. Three attempts, one variable at a time:

| # | descriptor | result |
| --- | --- | --- |
| 1 | feature-only, 19 B | Code 10 on `.\MI_01` |
| 2 | + one inert 1-byte input field, 25 B | Code 10 on `.\MI_01` |
| 3 | + an explicit `Usage` on every main item, 29 B | started; the HID node is `OK` and answers |

The rule this cost two flash cycles to learn: a field that inherits only the
collection's usage is not enough for `hidusb`. Each main item (`Input`, `Feature`)
carries its own `Usage` item, so the descriptor reads `06 00 FF 09 01 A1 01
09 02 15 00 26 FF 00 75 08 95 01 81 02 09 03 75 08 95 3F B1 02 C0`.
`tools/validate_elf.py` still parses the descriptor out of the image, so a
regression fails the build instead of the operator's device list.

**Decision**.

1. A second HID interface (interface 1), usage page `0xFF00`, one 63-byte
   feature report, no report id. It never sends an interrupt packet; the
   traffic is GET_REPORT/SET_REPORT control transfers on endpoint 0.
2. It declares an interrupt IN endpoint because a HID interface must, and the
   endpoint is otherwise unused (EP2 IN, 64-byte packets).
3. `SET_REPORT` stores a 2-byte request (`[command][page]`); `GET_REPORT`
   returns `[command][page][status][payload]`. One stored request, no queue: a
   question was asked about the state *now*, and answering from a stale buffer
   is worse than asking again.
4. The application owns the payload (`src/app/he36_keydiag.c`); the USB file
   (`src/usb/he36_hid_vendor.c`) is transport only and holds no sensor
   knowledge, so the same transport can carry something else later.
5. Commands: identity (version, key and bank count, flags, uptime, press count,
   scan sequence, ADC errors, max delta, rest bound, last press, transfer
   counters), `KEYS` (10 records of raw/filtered/delta per page), `PEAK` and
   `HID` (30 words per page), `STATE` (pressed and ever-pressed masks).
6. Per-key peaks are recorded for every key, not only for presses, so a light
   touch that does not cross the actuation threshold is still visible. The
   "rest bound" is the largest deviation seen on a key that has *never* been
   pressed, and only after the references have settled for 2 s - it is the
   number that decides whether `HE36_KBD_PRESS_COUNTS` is safe.
7. Deltas saturate at the int16 limits instead of wrapping: a wrapped delta
   would read as a press in the opposite direction.
8. The report descriptor is parsed out of the built image by
   `tools/validate_elf.py`, which checks the keyboard descriptor for exactly
   64 bits of input and no feature report, and the vendor descriptor for
   exactly 504 bits of feature data on usage page `0xFF00`, both without report
   ids. A malformed descriptor enumerates and then goes silent, and recovering
   it needs the probe; it must fail the build instead.
9. `tools/keycheck.py` (stdlib `ctypes`, no packages) enumerates every HID
   interface of `1209:0001`, tries each one, and keeps the interface that
   answers the identity report - so the tool cannot break when collection
   numbering changes.

**Consequences**. `he36_kbd.bin` grows from 19 080 to 21 656 bytes, static RAM
from 2 396 to 2 884 bytes; the keyboard interface descriptor, its endpoint size
(8 bytes), its report layout and its polling interval are unchanged, so a host
that already accepted this keyboard sees the same keyboard plus one extra HID
device that no system driver claims. Nothing in the channel writes flash, and
every request is answered from values the scan loop already produced.

**Limits**. The channel is a diagnostic, not a protocol: 63 bytes per answer,
no authentication, no encryption, and no state change. It reads the scan block,
the key table and the press counters; it cannot press keys, change thresholds
or write settings. The peak and rest figures are per power-up and reset with
the keyboard.

## D-044 - The actuation threshold is measured: 400 counts to press, 250 to
release

**Status**: accepted, implemented, flashed, measured on the board.

**Context**. `HE36_KBD_PRESS_COUNTS` was 120 and `HE36_KBD_RELEASE_COUNTS` 60,
both guesses at "3 % of full scale" written before any key had been measured.
With the vendor channel (D-043) a press can be read while the keyboard runs, so
the guess has no reason to survive.

**What the first trace showed**. `tools/keycheck.py watch` logs the delta at the
instant a key crosses the threshold, which for the old value was always 120-132
while the same keys reached 1229-1323 counts on a firm press. A threshold
crossed by the first pre-actuation sample is a touch detector, not a keyboard:
every keystroke actuated within one 8 ms scan.

**The measurement**. `tools/keycheck.py tour` watches the per-key peak record
and prints each key as it is pressed. The operator walked all 36 keys once:

    Esc  1273   1  1188   2  1278   3  1311   4  1316   5  1297   6  1309
    Tab  1213   Q  1213   W  1230   E  1285   R  1349   T  1231   Caps 1255
    A    1275   S  1233   D  1259   F  1222   G  1236   LSh 1313   Z  1192
    X    1234   C  1172   V  1210   B  1243   LCt 1244   Fn  1231   LAl 1229
    Spc  1222   `  1323   F1 1270   F2 1250   F3 1214   F4 1253   F5 1246
    F6   not measured (physically out of reach in the operator's test position)

35 keys, minimum 1172 (C), maximum 1349 (R), median 1244: the whole board sits
within +/-7 % of one number. The keys that were never touched stayed 5-8 counts
from their reference, and a press reads **negative** (the Hall output falls as
the magnet approaches), which settles the polarity question in `PROGRESS.md`;
the detector keeps using `|delta|` so a reversed magnet would still be seen.

**Decision**.

1. Press at `400` counts: 34 % of the smallest measured travel, 50x the largest
   rest deviation, and clear of the pre-threshold ramp of a real press.
2. Release at `250` counts, leaving 150 counts of hysteresis so a key held
   mid-travel cannot chatter between states.
3. The numbers live in `src/app/he36_keylogic.h` next to the measurement that
   produced them, not in a configuration file - one board, one sensor, and the
   comment is the only place the reasoning survives. The transition rules they
   feed are a pure function (`he36_key_update`) so `tests/test_keylogic.c` can
   pin them on the host: hysteresis, a light tap that must not actuate, and the
   Rapid Trigger cases, which no test on the board could reach reliably.
4. A global threshold is enough *because* the spread is 7 %. Per-key travel
   gains nothing until the position has to be a number (analog output, Rapid
   Trigger, Phase 4); the peak record already holds each key's travel for that
   work.

**Consequences**. F4's first press measured 385 counts - a light touch, no
actuation, no character - and a firm second press measured 1253. That is the
desired behaviour at 34 % of travel, and it is also why the tour's completion
floor is 200 counts rather than the actuation threshold. Typing 35 keys through
the channel left `presses 117`, every key released (nothing in the `pressed`
mask) and no fault recorded.

**Limits**. The peak record is per power-up, so a key not pressed before a
replug has no measurement; F6 has none. One firm press per key is not a
repeatability figure: the spread between two presses of the same key, and the
effect of temperature on a cold keyboard, are still unknown. Nothing here
measures key *velocity*, which Rapid Trigger needs.

## D-045 - libhmk cannot persist settings on this part yet, so its wear levelling

> **Implementation superseded by D-046.** The original bit-clear-only flash
> workaround returned success for incomplete writes and used sectors below the
> repository's allowed settings boundary. It must not be used.

**Context**. Bringing libhmk up as a second image (`he36_hmk`) is the only way
to test the port against real behaviour. The first two attempts produced no USB
device at all while the image never faulted: the mailbox showed `board_init
done` and nothing after it.

**What was measured**. Breadcrumbs inside the port's flash driver (the mailbox
keeps only the newest log line) put the stop inside `flash_write`, reached from
wear levelling's consolidation path on the very first boot:

* `flash: erase start`, then `flash: erase ok` - the sector erase completes and
  reports success, as the earlier probe already recorded (D-030);
* `flash: write start`, then nothing: no fault record and no reset. The watchdog
  is not armed in this image, so a hang and a reset loop look different here,
  and this was a hang.

The store write is 8 KiB of `FLASH_EMPTY_VAL`, and since erase leaves this array
unchanged (`docs/MEMORY_MAP.md`), the cells are dirty: programming them needs
0 -> 1 bit transitions. A program that cannot complete keeps `BSY` asserted, and
because the core fetches from the same array the CPU stalls inside the store
with no trap and no reset. That is the hang.

**Original decision (withdrawn)**. `flash_write` programmed only half-words
whose write was a pure bit clear, while reporting success for skipped writes.
That did not provide a valid wear-levelling store, and the backing-store erase
range also violated the repository's flash-write boundary. D-046 replaces this
implementation with volatile SRAM storage and a fail-closed hardware flash API.

**Observed consequence of the original implementation**. The image was
reported to reach `tud_init` and enumerate three HID interfaces at
`VID_1209&PID_0001` (`mi_00` keyboard, `mi_01` with three collections, `mi_02`
raw). This did not establish correct typing or safe flash behavior. Settings do
not survive a reset; the recorded keyboard input capture failed before receiving
any reports.

**Limits**. Why erase has no effect here is still unknown: the sequence matches
the vendor's and the controller does go busy for about 10 ms. No libhmk image
may rely on flash persistence until this is resolved and separately reviewed.

**Also fixed by the same run**. `analog_init` waited for its first sample by
counting polls, and `he36_sensor_poll()` is non-blocking, so 64 iterations
finished in microseconds and the bring-up parked in `board_error_handler` at
stage 5. It now waits on the millisecond clock with a 100 ms bound. The port
also writes its progress to the mailbox `boot_stage` word (1 board, 2 timer,
3 flash, 4 analog start, 5 sensor up, 6 first sample, 7 scan task, 9 USB
attached), which is what made this findable without a debugger attached.

## D-046 - libhmk configuration is volatile; its flash port is read-only

**Context**. D-045's workaround both reported skipped flash writes as
successful and allowed upstream wear levelling to erase sectors 26..29, below
the repository's permitted settings boundary at `0x0801E000`. The underlying
flash erase/persistence behavior remains unexplained (D-030).

**Decision**. The `he36_hmk` image links `port/libhmk/wear_leveling_ram.c`
instead of upstream `src/wear_leveling.c`. Configuration reads and writes use
the libhmk-compatible cache in SRAM and are intentionally lost on reset. Its
flash API permits bounded reads only; `flash_erase()` and `flash_write()` always
return false and never unlock or operate the controller.

**Consequences**. No libhmk configuration path writes below or above the
settings window, and failed persistence cannot be mistaken for success. The
known-good `he36_kbd` image and its SRAM-backed behavior are unchanged. Future
persistence work requires a separately reviewed design, compliance with the
`0x0801E000` lower bound, and hardware evidence that erase/program operations
are safe and survive a power cycle.
## D-047 - Unprogrammed flash reads `0xE339E339`; two driver defects fixed; the
persistence question is now "clock or context"

**Historical context**. D-030 recorded unresolved flash behavior and D-046 kept
the libhmk settings store in SRAM. Vendor-source review corrected the erased
pattern interpretation. The notes below are historical source analysis, not a
current device procedure or hardware qualification. The
files are in the dependency tree:
`C:\GitHub\he36_reloaded-deps\ch32v307\EVT\EXAM\FLASH\FLASH_Program\User\main.c`
and `Peripheral\src\ch32v30x_flash.c`.

1. **The erased pattern is documented, and it is `0xE339E339`.** The example
   comment states it for the erased array - word `0xE339E339`, half-word
   `0xE339`, even byte `0x39`, odd byte `0xE3` - and `FLASH_BlankCheck()` blanks
   a word by comparing against `0xE339E339`, not `0xFFFFFFFF`.
2. **Above 120 MHz HCLK the flash operation must run with HCLK/2.** The same
   example says that above 120 MHz the flash word read/write and the option and
   boot-area reads need HCLK divided by two for the whole operation, so the
   FLASH access clock stays at or below 60 MHz. `FLASH_CTLR` bit 25 `SCKMOD`
   selects HCLK or HCLK/2 (bitfield comment in `ch32v30x.h`). This firmware runs
   at 144 MHz, so the operation currently runs at 72 MHz - above the cited limit. This source comparison does not establish the applicable
part behavior; the controller/access-clock design remains unqualified and must
not be exercised on-device without separate review and exact authorization.
3. **`FLASH_ROM_ERASE`/`FLASH_ROM_WRITE` are ordinary C**, not ROM calls, and do
   not by themselves implement any of the above.

**Decision**. Correct the source record and fix host-verifiable defects. No
hardware measurement or device operation is authorized by this decision.

* The claim "erase does not restore that pattern to something recognisable" is
  **withdrawn**. Reading `0xE339E339` after a sector erase means the erase
  worked. `docs/MEMORY_MAP.md` is corrected and now points here.
* `he36_flash_blank()` accepted only `0xFF`, so it could never report a blank
  sector on this part and `he36_store_erase()` always returned -1. It now accepts
  the die's pattern, through the pure predicate `he36_flash_blank_byte()`, which
  is host-tested in `tests/test_flash_blank.c` (suite: 182,166 checks).
* `he36_flash_program()` skipped every half-word equal to `0xFFFF` as "already
  erased". On this die that is false, so payload bytes of `0xFF` were silently
  left unprogrammed and the verify that follows would fail - a plausible cause
  for a save that reported failure. It now compares against the array and skips
  only a half-word that already holds the intended value.
* The old probe erased `0x08010000` and `0x08010100`, which `range_ok()` refuses
  because they are below the settings window, so both results were -1 refusals
  and measured nothing. No hardware conclusion may cite them.

**Withdrawn / quarantined**. This legacy probe had unresolved destructive
repeat-write, address-layout, operation-gating, clock/controller, and evidence
reporting defects found in the independent Phase 7 audit. Its described tests
were not hardware results and must not be run. `src/app/main_flashprobe.c` is
now inert, `tools/peek.py` performs no live reads, and `tools/flash.ps1` refuses
probe-named images and the audited legacy binary hash. See
`docs/VALIDATION_REPORT.md` for verified source findings and the revised,
hardware-gated roadmap.

**Current consequences**. No persistence safety or cold retention has been
established. `he36_kbd` is untouched by this work, no shipping image writes
flash, and settings remain RAM-backed. The production `store.c` now has fake-NOR
host tests for partial erase/program failure boundaries; this does not test the
production register driver or validate the current record format. Persistence
remains disabled pending a reviewed design, production-driver coverage, recovery
and service-interruption plan, separately authorized hardware gates, and the
1,000-cycle retention criterion.

## D-048 - Qualify an explicit A/B journal in slow flash

The opt-in `he36_hmk` candidate reserves the final 16 KiB of the WCH SDK's
documented 480 KiB address range. The old fast-flash configuration window
and the legacy probe stay separate. Firmware sections and load segments
must stay outside the journal partition.

The browser starts a save and polls raw HID for its result. There are no
automatic writes on boot or during input. Each save rewrites the inactive
slot, verifies the payload, and writes a final header page with a sequence,
commit marker, and CRCs for both metadata and payload. A failed or
interrupted save leaves the previous committed slot available. Settings
changes during the write cancel the transaction before the commit page.
A repeat save of unchanged settings consumes no erase cycles.

The writer runs from the first 1 KiB of SRAM with HCLK divided by four
during a page operation. It masks interrupts only within that operation,
respects the controller's separate write-buffer and operation-busy flags,
verifies readback, and restores the clock before resuming the normal loop.
Between pages it allows USB and scan servicing and waits for LED
transmission to finish. The timeout relies on the independent watchdog if
the flash controller remains busy. The writer uses the existing memory
configuration and follows WCH's CH32V30x SDK fast-page sequence.
[WCH reference manual, chapter 32](https://static.chipdip.ru/lib/820/DOC059820997.pdf)

The host tests inject torn pages at each erase and program step. They
establish the software fallback behavior. Hardware programming, USB service
during save, and retention after a full power removal remain qualification
items. The standard build stays RAM-backed.

## Three user layers with the existing stored profile layout

- The HE36 exposes Base, Fn1, and Fn2. The fourth stored keymap slot remains
  reserved to preserve the size and offsets of earlier profiles.
- The settings journal accepts the previous CRC-checked base palette as a
  prefix. Fn overrides and mouse speed start at their defaults and become
  durable on explicit Save. Existing flash slots and the commit protocol
  are unchanged.
- Relative mouse movement shares the existing HID mouse report. The firmware
  sends movement at 8 ms intervals when the endpoint accepts a report. No
  backlog is replayed after a busy endpoint.

## Opt-in fast scanning and boot-latched USB rates

Keep continuous ADC conversion because repeated starts were unreliable on the
bench. An opt-in double-buffered scanner targets 4 kHz by reducing conversion
time and overlapping processing with the next bank. The conservative build
remains available until settling and key stability are measured.

Store the USB rate in unused bits of the existing global options word so
settings records remain compatible. Latch the advertised polling interval at
boot rather than changing descriptors during an open USB session.

## Compare keyboard-first USB service without changing the descriptors

The priority candidate services pending controller events before TinyUSB
and moves raw-HID commands after input reporting. This shortens one path
from a completed transfer to re-arming input, at the cost of an extra
controller status read per loop. Use the same descriptors and scan tuning
as the fast-polling baseline so a change in the comparison can be attributed
to report scheduling. The build option remains opt-in pending hardware
timing evidence. See [USB.md](USB.md#8-khz-keyboard-timing-investigation).

## Provision RGB effect code from the validated browser update

The RGB Foundation build stages slow-linked rendering code inside the
application BIN. The installed recovery program already accepts and verifies
that single fast-flash image. At application startup, a dedicated page writer
can replace pages only inside the RGB partition. It compares each page with
the bundled copy and checks readback before enabling execution. A failed
write leaves palette rendering available. The application retains the seed
so a cold boot after an interruption can retry only the affected pages.
Suppress repair after a watchdog reset to keep the flash writer from causing
a boot loop if the controller stalls. See [Foundation RGB](../foundation/README.md#rgb-browser-update-build).

The lighting renderer issues at most one animated pixel per main-loop call.
Each zone uses its own saved preset and parameters, with the active Fn layer
using custom colors. The four profiles' editable lighting records remain in
SRAM for reads and unsaved edits. One shared frame buffer serves the active
profile. The settings journal appends the new fields to the previous palette
prefix and commits them on explicit Save.

## Use saved Profile 5 to compare slow-flash reads

Keep a RAM edit cache for all five profiles. When Profile 5 has a committed
record and no edits to its core configuration, libhmk's active-profile
lookup uses the validated record in slow flash. Edits to that profile fall
back to RAM until a successful commit publishes the new record. Profiles
1–4 always use the RAM cache. The profile count grows beyond the original
8 KiB slot capacity, so the five-profile build writes two separate 16 KiB
slots and reads the earlier ones for migration.

## Process each fresh bank once in the RGB Foundation build

Adopt the donor's 12 MHz ADC and 7.5 sample clocks. Keep the HE36 converter
running because restarting it per bank previously proved unreliable. Use the
DMA rank to reject passes sampled during mux settling and advance libhmk's
filter only when a bank publishes. Profiles still retain their configured
thresholds. Shorter sampling and the revised filter weight require physical
validation across switches and profiles.

Store one opt-in FX choice per keyboard preset and keep the overlay code in
the existing slow-flash RGB region. When FX is Off, the scheduler skips the
overlay and the gauge's depth pass. Older named settings records default to Off.

Add restart to resident USB recovery and advertise it in INFO. Accept it only
after verification commits a complete app in the current recovery session.
Wait for the restart reply to complete before disconnecting USB and resetting.


## D-050 - Give DMA1 channel 1 interrupt ownership of one-shot acquisition

The default-off experimental backend shares the finite transaction validator
with the timer-polled rollback path. DMA1 channel 1 enables TC and TE interrupts.
The ISR validates an entire twelve-rank sequence, copies the stopped DMA
buffer, switches banks break-before-make, rearms normal-mode DMA and starts
the existing TIM4 one-shot. An eight-slot queue with release/acquire ownership
publishes independent samples to the foreground. Full queues drop the newest
record and count the loss. The consumer resumes an ordered matrix at bank
zero after a gap. The journal pauses the scanner around page work and starts
from a fresh ADC rank-1 transaction after clocks are restored.

The eight slots cover roughly 333 us at 24,000 banks/s. The observed baseline
maximum foreground service gap was 95.33 us. Queue high-water and overflows
must be measured separately on the IRQ candidate under USB and RGB load.
The WCH CH32V30x SDK assigns DMA1 channel 1 to IRQ 27. The vector uses the
GNU machine-interrupt ABI under the existing QingKe startup configuration.
[WCH device header](https://raw.githubusercontent.com/openwch/ch32v307/main/EVT/EXAM/SRC/Peripheral/inc/ch32v30x.h)
[QingKe V4 manual](https://www.wch-ic.com/downloads/QingKeV4_Processor_Manual_PDF.html)

## D-051 - Pair logical input transitions with explicit owners

Physical switches own their press-time actions. Advanced bindings have
separate output slots for Null Bind, Dynamic Keystroke, Tap-Hold, Toggle
and each tracked macro press or tap. Deferred actions carry the same slot
as their destination and can be canceled before it is reused. HID counts
only distinct acquisitions and publishes a usage until its last owner
releases it. The most recently activated distinct consumer or system
usage wins within its report and falls back to an earlier held usage.

A profile change releases prior inputs, cancels deferred actions and
requires held switches to return to rest before acquiring the new profile's
actions. Layer changes keep existing physical keyboard and digital
gamepad ownership until release. USB remount refreshes the host's report
cache from the current ownership state. An acquisition restart releases
prior inputs. A terminal acquisition fault keeps input neutral while
USB/configurator service continues.

Digital XInput buttons are rebuilt from all physical owners each layout pass.
The existing independent physical gamepad mapping can coexist with an
advanced binding on the same key. Macro and other advanced output keycodes
have no XInput encoding in the current protocol. Analog axes retain their
existing max aggregation and curve handling. XInput uses a separate in-flight
USB DMA buffer so updating input state cannot overwrite a submitted packet.

## D-052 - Calibrate each physical key in the foreground

Use guarded per-key endpoints and the existing libhmk distance curve. Consume
only published bank generations and keep slow adaptation out of the acquisition
interrupt. Guided mode uses the existing input ownership reset and a temporary
RGB overlay. Keep the calibration journal separate from the profile settings
layout so those formats and ordinary Foundation application updates retain
their existing boundaries. The fast-flash writer remains opt-in pending
on-board write and power-loss qualification.
[Adaptive Per-Key Calibration](CALIBRATION.md)

## D-053 - Acknowledge keyboard state at transfer completion

Keep one immutable keyboard transfer in flight and credit it as delivered
only when the foreground TinyUSB callback confirms the bytes. Reset
transport state at USB session boundaries while preserving logical ownership.
The opt-in stage retains latest-state delivery and leaves the recovery and
descriptor paths in place. [USB-P1 report](USB-P1.md)

## D-054 - Keep one active input profile and migrate on explicit Save

The seven-profile candidate retains the entire fast-flash calibration area.
Splitting four profiles into that area would displace calibration and leave
insufficient room for two independent commits. All seven profiles share a
separate pair of slow-flash slots. Older records remain available after
interrupted migration and to older firmware after rollback.

Boot validates record geometry, checksums, version, magic and profile indices.
It prefers the newest valid record in the highest supported profile count.
New slots use factory defaults. The first explicit Save streams the combined
record to the inactive slot and writes its commit header last. A changed
draft cancels an in-progress save. Downgrade edits do not merge into a valid
seven-profile record on re-upgrade.

Unsaved input edits share 4 KiB of block storage. A packet exceeding that
capacity returns FF, the command ID and reason 01 without applying its complete
items. Earlier successful packets are still staged. Review and save those
edits, then retry the failed operation. No implicit saves occur on cycling.

## D-055 - Finish a macro once per trigger

Each running macro owns its timer bit independently of the physical trigger.
Further presses during playback have no effect. A new press after completion
starts from the head. Normal completion, a bad node, an unsupported action or
an attempt to exceed the 64-node profile pool releases that macro's tap and
persistent owners. A profile switch or input fault still cancels all owners.
The timer bitmap continues to run in ascending slot order. A byte for the step
count shares the former two-byte tick field with the byte-sized tick count.
This changes neither the saved profile format nor the size of each key state.

## D-056 - Keep the driver and the numbered firmware release together

The standard Windows build validates one Foundation application and places
its numbered BIN and SHA-256 manifest in `web/static/firmware/`. Pages packages
those exact files after the driver tests pass. The release number, version
and iteration are independent of the USB protocol and stored profile format.
Experimental builds stay local. The initial 1.0.0 listing preserved the tested
one-shot binary with its original 0.2.0 metadata. Subsequent releases embed
their published version and source Git ID.

## D-057 - Make the longer early-bank trial opt-in

`python tools/release.py --early-bank-8us` selects both early bank switching
and an 8 us acquisition floor. An explicit `--publish` also publishes this
trial with an experimental label. Standard builds keep both options off.
Apply the floor after validation in the sensor driver so longer requests are
respected. Keep the calibration signature tied to requested tuning so the
trial can use existing calibration. Adaptive calibration remains enabled.
Updates saved during testing can also be read after rollback.

## D-058 - Allow a saved bedside lamp on standby power

The LED driver already starts before USB enumeration. Keep that sequence
and opt in through the existing lighting settings. An unconfigured USB port
does not establish how much current is available. Default to the original
USB-controlled behavior. Lamp mode also applies during selective suspend.
Use a supply that supports the configured lighting load.

Use the reserved lighting policy byte for the preference. Old records read
as off. Before downgrading to 1.0.2, turn off Bedside lamp and save. That
reader restores the default lighting policy in RAM if the byte is nonzero.
The journal layout, keymaps and calibration format are unchanged.

## D-059 - Fixed release margin for ordinary keys

Use the AE64 Pro v0.19.5 normal scanner's separate hold threshold as a
reference (everglide-ae64-pro-webdriver 686aae693c503704b12aebee255e1932163ef8c8,
application offsets +835e and +86c4). HE36 represents 4 mm with 255 steps.
One step (about 0.0157 mm) is the nearest representable margin to 0.010 mm.
Keep the existing press threshold and lower it by one only while held,
provided the threshold stays above zero. A larger reversal can still
retrigger immediately. No timed lockout, change to Rapid Trigger, DKS
override or persistent setting is needed for this trial.
