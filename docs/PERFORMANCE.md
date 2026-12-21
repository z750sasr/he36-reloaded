# Performance

> **Historical engineering record, not a current test procedure.** This document
> mixes local build measurements, derived budgets, and old debugger observations.
> Probe-derived values are not current device-state or acceptance evidence; no
> debugger, reset, flash, or power-cycle instruction here is authorized. Current
> device operations require exact current-session authorization and a separately
> reviewed plan (see [`FLASHING.md`](FLASHING.md) and [`RECOVERY.md`](RECOVERY.md)).

## Seven-profile candidate 0x0109

Against the RGB timer performance build with matching options, static SRAM
fell from 24,064 to 20,836 bytes. The 24 KiB data region has 3,740 bytes free.
The separate 7,680-byte stack reservation is unchanged. The application grew
from 93,452 to 93,920 bytes. The relocated RGB section remains 3,840 bytes.
The stack high-water mark has not been measured on hardware.

The RV32 instruction harness in tools/bench_input.py compares the two libhmk
versions using the same five-profile ABI, GCC -O2, no LTO and simulated USB.
It counts one warmed layout and XInput pass, including harness dispatch.

| Workload | Previous instructions | Candidate instructions |
| --- | ---: | ---: |
| Keyboard idle | 1,288 | 292 |
| Gamepad idle | 2,951 | 329 |
| Four axis bindings idle | 3,043 | 329 |
| Keyboard press | 2,321 | 1,632 |
| Four axis bindings press | 4,414 | 3,813 |

The harness excludes ADC, matrix updates, real USB timing and RGB. These
results cannot establish scan rate or latency on the seven-profile hardware.

## Earlier performance records

Two kinds of numbers appear here:

- **measured** — produced by the current build tree on this machine.
- **budget** — a design target with its reasoning. Not a measurement.

Sections 1 and 2 are measured. Section 2's clock numbers were read back from
the running board; everything marked *derived* is arithmetic on those.

## 1. Image size (measured, `build/artifacts`, MinSizeRel, `-Os`)

| Section | Bytes | Notes |
| --- | --- | --- |
| `.init` | 4 | one `jal handle_reset` |
| `.vector` | 416 | 104 slots |
| `.text` (code, rodata, ADC driver, sensor tables) | 7200 | startup, clock, tick, selftest, formatter, `he36_adc`, `he36_sensor`, `he36_sensor_map` |
| `.data` | 28 | load image appended after `.text` |
| `.bss` | 52 | |
| `.noinit` (mailbox, optional) | 256 | not part of the binary |
| **binary** | **7704** | 7.5 KiB of 120 KiB usable |
| stack free below `0x20006000` | 24 496 | 23.9 KiB |

With `-DiagUart` the binary grows by roughly 400 bytes (the formatter and the
console path).
Both variants are validated by the build.

### Reproducibility (measured)

The banner embeds the git SHA and a build timestamp, so two builds of the same
source normally differ in those bytes only. Pinning the timestamp makes them
byte-identical:

```powershell
$env:SOURCE_DATE_EPOCH = "1700000000"     # or -DHE36_BUILD_TIME=2023-11-14T22:13:20Z
./tools/build.ps1 -SkipTests -BuildDir build-s1
./tools/build.ps1 -SkipTests -BuildDir build-s2
```

Result of that experiment (Phase 0 image): both binaries hashed to
`769bc219d122403abd2278f5a0ba171c2aaf37a105f178cf2083668d5ea97e91` (identical).
The hash of the current image is in `build/artifacts/he36_firmware.json`; the
property, not the 4908-byte image, is what this section claims.
Without a pin, only the timestamp and git fields change; the code is otherwise
deterministic because no build step depends on ordering, time or locale.

On a machine where the tree is not a git repository, the SHA field reads
`unknown` and `HE36_BUILD_ID` becomes `00000000`.

## 2. Clock and timebase (derived)

| Quantity | Value | How |
| --- | --- | --- |
| SYSCLK | 144 000 000 Hz | HSE 8 MHz x18 (measured 143.9 MHz, -0.04 %) |
| AHB / APB2 | 144 MHz | /1 |
| APB1 | 72 MHz | /2 |
| SysTick source | 18 MHz | HCLK/8 (`STCLK` = 0 on this die) |
| Tick resolution | 55.56 ns | 1/18 MHz |
| Ticks per µs | 18 | |
| 64-bit wrap | ~32 000 years | 2^64 / 18 MHz |
| Uptime wrap | ~49.7 d | 32-bit milliseconds |
| Loop period | 100 ms + overhead | heartbeat measured 10.16 Hz |

**Measured over a 10.013 s host-timed window:** 180 165 508 tick counts,
i.e. 17 993 159 Hz against the 18 000 000 Hz the firmware assumes. That is
-0.04 %, which is crystal tolerance plus the probe's halt latency, and it is the
number that matters: a 1 s delay is off by 0.4 ms, not 8 %.

The 64-bit counter is read with a hi/lo/hi retry, so a read that races a wrap
returns a consistent value instead of a torn one.

## 3. Budgets for upcoming phases

These are the numbers Phase 1-6 will be held to. They are targets, not results.

| Path | Budget | Reasoning |
| --- | --- | --- |
| Main loop latency (no USB) | < 50 µs | one scan + one report |
| Key scan, 36 sensors | < 900 µs (budget), ~840 µs computed | 3 x (168 µs conversion + 111 µs settle); see §6 |
| Scan rate | ~1.2 kHz computed | one bank per `analog_task()` call, three calls per full scan |
| USB report interval (HS) | 125 µs .. 1 ms | bInterval choice, Phase 4 |
| Per-key processing | < 20 µs | filtering + Hall calibration + HID mapping for 36 keys |
| RGB frame, 36 keys + bar | < 2 ms | DMA-paced, off the scan path |
| RAM | < 16 KiB used | half of SRAM, leaving 8 KiB stack + mailbox |
| Stack high-water | < 4 KiB | measured with a paint pattern in Phase 1 |

The CPU has 144 MHz / 8 kHz = 18 000 cycles per 125 µs report interval. A
36-sensor scan at 500 µs consumes 40 % of that; the rest pays for filtering,
USB and lighting. This is why the settle delay and the ADC configuration are
the first things Phase 3 must measure rather than inherit.

## 4. Sensor scan cost (computed from the configuration, Phase 2)

| Quantity | Value | Basis |
| --- | --- | --- |
| ADC clock | 18 MHz | PCLK2 144 MHz / 8 (ADCPRE), above the 14 MHz limit (D-022) |
| Sample + conversion | 252 cycles | `SMP=0b111` (239.5) + 12.5 |
| One channel | 14.0 µs | 252 / 18 MHz |
| One bank, 12 channels | 168 µs | 12 x 14.0 µs, one DMA run |
| Bank settle | 111 µs | OEM's 16 000-cycle wait; **not measured** as a minimum |
| One `analog_task()` call | ~279 µs | 168 + 111; measured ~270 µs in the phase-2 image |
| Full 36-key scan | ~837 µs | 3 calls, one per bank |
| Scan rate | ~1.19 kHz | 1 / 837 µs |
| CPU share of scanning | ~11 % | 837 µs per 7.2 ms of wall clock at a 1.2 kHz rate, i.e. of one 125 µs USB frame: 279 µs of every 3 frames |

The scan is synchronous: `analog_task()` waits for the DMA, publishes the bank,
switches the next bank, waits 111 µs and restarts. No interrupt and no RTOS are
involved, which makes the cost deterministic and the failure modes observable
(a timeout increments the error counter and is visible in the scan block).

At a 1 ms report interval the scanner costs 837 µs out of every 1000 µs, which is
too much: Phase 3 must either raise the report interval to 1 ms with a faster
scan (shorter settle, fewer samples per key) or move the wait into an interrupt.
The budget above is the constraint; the OEM's 111 µs is an inherited number, not a
requirement.

## 5. CRC-32 cost

`crc32.c` is bitwise (no table) to keep 1 KiB of flash free for code. Cost is
roughly 8 shift/xor steps per byte, i.e. tens of cycles per byte: fast enough
for boot-time use and config records, not for streaming USB data. If a later
phase needs table-driven speed, the table is generated at runtime into RAM
rather than burned into flash.

## 6. Historical startup-cost estimate (probe result withdrawn)

Older indirect debugger observations were inconclusive and must not be used as
startup timing or current hardware evidence. The former timing table is
withdrawn. Static host/build budgets remain distinct from any future
instrumented hardware acceptance.

## 7. Experimental ADC diagnostics

The opt-in `HE36_SENSOR_RAW_ONLY` path retains `g_he36_scan.raw[]` and the
fixed 236-byte debugger block, but omits the BSP filter and baseline updates.
The libhmk adapter consumes the raw array in this mode; it continues to perform
its own key calibration and RGB profile/effect work. `HE36_ADC_INTERLEAVED_POLLING`
adds scan service points around existing main-loop work without reordering those
tasks. The full `he36_hmk` image keeps `HE36_RGB_EFFECTS` enabled.

`HE36_DIAGNOSTIC_FIXED_ADC_TUNING` applies sample code 1 and a 12 µs settle
window in the active image without writing over saved `0x9E` tuning. Foundation
builds expose read-only raw-HID command `0x9F` for active code/window, ADC and
tick rates, and scanner state, even when counter instrumentation is disabled.
Response version 1 keeps the existing offsets: 0 command, 1 version, 2 sample
code, 3–4 settling time in little-endian microseconds, 5–8 ADC Hz, 9–12 tick
Hz, and 13–60 twelve little-endian `uint32_t` values. The counters are, in
order: poll calls, DMA boundaries, observations with both DMA flags set,
unsettled rejections, incoherent-snapshot rejections, accepted banks, accepted
banks after 1, 2, 3, or 4+ passes, maximum poll gap in ticks, and maximum bank
time in ticks. Byte 61 indicates raw-only processing, byte 62 indicates the
compiled fast-scan path, and byte 63 indicates that scan counters are compiled
in. Counter values are zero when byte 63 is clear. The separate read-only `0x9E`
query returns saved tuning; it is not necessarily the active setting if a build
uses the diagnostic override. `tools/hmk_analog.py config` reads both settings
and active status, falling back to the existing `0x96` rate/error statistics
when an older Foundation image does not implement `0x9F`.

With `HE36_BUILD_SCAN_BENCHMARK`, `he36_scanbench` is a separate acquisition-only
Foundation image: no USB, libhmk matrix/layout work, or LED renderer, while the
fast settled scanner, raw-only mode, and RGB-effects clock branch remain
compiled. It is intended to distinguish acquisition from application-loop
costs after a separately reviewed and authorized hardware plan. Build and host
tests prove compilation and static layout only. USB enumeration, scan rate,
settling margin, data coherence, and sensor accuracy require independent
hardware acceptance.

`HE36_ADC_TIMER_TRIGGERED` is a separate, opt-in Foundation + fast-scan
experiment (`tools/build.ps1 -AdcTimerTriggered`); it remains OFF by default and
leaves continuous circular-DMA acquisition as the normal fallback. TIM4 CC4
starts one 12-channel ADC sequence after a clock-derived delay. The scanner
poll acknowledges DMA boundaries and re-arms the next sequence after bank
switching or a rejected snapshot. The planner budgets twelve ADC conversions plus requested
settling and a guard. Its 24 kHz sequence target is an upper planning input, not
a measured event rate: software polling/re-arm adds latency, three banks are
needed per full matrix, and neither coherent 8 kHz full-matrix throughput nor
analog accuracy follows from the arithmetic. Host timing/scanner tests and
cross-builds do not validate the target's TIM4-to-ADC route, trigger edge, DMA
behavior, USB responsiveness, or sensor settling; hardware qualification is
still required before this backend can be considered for use.

## 8. One-shot DMA interrupt scan experiment

The running keyboard answered two read-only 0x9F queries 1.252 seconds apart.
It reported sample code 1, 5 us settling, a 12 MHz ADC clock and an 18 MHz
SysTick clock. The counters advanced by 38,212 polls, 19,107 DMA boundaries and
19,107 accepted banks, or approximately 30,528 polls and 15,265 valid banks
per second. The separate 0x96 window reported 5,054 full scans/s and zero
scanner errors. Maximum poll gap and bank time were 1,716 and 1,711 ticks
(95.33 and 95.06 us). These are observations of the running keyboard before
experimental installation. The older diagnostic protocol does not expose
actual TIM4 registers.

The no-delay build cache had interleaved polling disabled. The interleaved
candidate enables the existing service points with the remaining no-delay
options intact. The next candidates add diagnostics for the unchanged
continuous and one-shot polled backends, plus a separate DMA IRQ backend.
Both acquisition-only benchmarks use the measured sample code 1 and 5 us
settling. The normal applications still read persisted tuning at startup.
The bench has no USB or configurator. Its ELF exposes the
g_he36_scanbench_window_* and g_he36_scanbench_tick_hz symbols; calculate
full matrices/s as window_matrices times tick_hz divided by window_ticks.
The bench is a stand-alone diagnostic image and is excluded from the
normal Foundation manifest.

Command 0x9F stays version 1. New read-only 0xA0 telemetry uses byte 1 of
the request as a page selector. The response starts with command, version 1,
page, status, then fifteen little-endian 32-bit words.

- Page 0 provides backend ID (0 continuous, 1 timer-polled, 2 DMA IRQ), the
  nominal rate and actual TIM4 input clock, PSC, ATRLR, CH4CVR, CTLR1,
  CHCTLR2, CCER, ADC CTLR1/2, both error counters, SysTick Hz and target-period
  overruns. CTLR1 is instantaneous and CEN can change during a DMA transaction.
- Page 1 includes the device tick, valid/queued/processed bank counters,
  complete acquired/processed matrix counters, faults, timeouts, IRQ entries,
  queue depth high-water, overflows, dropped banks and restarts.
- Pages 2 through 4 contain timing triples (observations, total ticks modulo
  2^32 and lifetime maximum), plus settings-pause count and IRQ enable state.
  Bank interval excludes deliberate settings pauses and synchronized restarts.
  The ISR duration measures its C body. IRQ entry/prologue/return are excluded.
  Arm-to-observation includes programmed settle, ADC conversion and the time
  until software sees completion. Exact DMA-edge latency requires an
  independent hardware timestamp. Settings pauses are recorded in ticks;
  their timebase slows along with HCLK during flash operations.

Use python tools/hmk_analog.py scan-telemetry --legacy for the baseline or
python tools/hmk_analog.py scan-telemetry for a diagnostic candidate. The
latter calculates valid sample and acquired/processed matrix rates from
device-timed counter differences. The measured performance target is at
least 24,000 valid banks and 8,000 acquired and processed matrices per second.
Periodic TIM4 and smaller settle delays are outside this experiment.

## 9. DMA IRQ regression evidence

The installed build-experimental-bench-irq application enumerated as USB
1209:0001 and answered the raw-HID configurator. Page 1 of command 0xA0 reported
the following lifetime counts after key input stopped.

| Counter | Observed |
| --- | ---: |
| Valid acquired banks | 15,459 |
| Published queue records | 12,220 |
| Processed banks | 9,065 |
| Acquired / processed matrices | 5,153 / 1,935 |
| DMA IRQ entries | 15,459 |
| DMA / synchronization errors | 0 / 0 |
| Timeouts / restarts | 4 / 3 |
| Queue overflows / high-water | 3,239 / 8 |
| Dropped banks, including resynchronization | 6,394 |

Page 0 reported four scanner errors. Page 4 reported IRQ27 disabled after
the terminal timeout and QingKe interrupt control 0x7888. Command 0x96
reported zero current scans/s. Active tuning remained sample code 1, 5 us
settling and 12 MHz ADC. TIM4 used a 144 MHz clock, PSC 0, ARR 1009 and CCR4
1008 for a 7 us compare delay.

The 120-byte first-failure record from SRAM address 0x20004810 identifies
scanner-stall reason 22 after 15,459 completed banks. It captured bank 0
armed and triggered, DMA1 CH1 CNTR=0, INTFR=0x07 (GIF, HT and TC),
CFGR=0x258B (EN, TCIE and TEIE set, HTIE and CIRC clear), and TIM4
INTFR=0x1F with OPM set and CEN clear. This proves a bank reached DMA
completion without being collected. Earlier IRQ entries prove that initial
DMA interrupt delivery worked. The first-failure path masks IRQ27 before
capturing the record, which cannot tell whether the PFIC marked IRQ27
pending before that mask. USB HID temporarily disappeared after the debugger
read. When it returned, the same installed image had stopped after 15,457
banks, again with four timeouts and three restarts. Over a one-second
window it processed zero new banks while the main loop continued to poll.
The accumulated accepted-bank intervals were 0.5032 s, close to the end of
libhmk's 500 ms matrix calibration, after which the USB stack starts. This
timing supports testing the isolated USB correction and does not establish
that entry into IRQ85 caused the stall.

The original app's USBHS vector tail-jumps through usbhs_service to
dcd_int_handler, whose exit is RET. The isolated USB correction uses MRET.
The corrected IRQ app also enables PFIC IRQ27 before the first intentional
timer trigger, retains DMA pre-trigger validation, and retries unstable
completion snapshots up to four times. An unverified IRQ completion faults
the transaction. A timeout with a completed DMA bank is recorded explicitly
as interrupt delivery failure. The queue capacity, ADC tuning and one-shot
timer remain unchanged.

For the corrected IRQ app, python tools/hmk_analog.py scan-telemetry
--evidence includes new 0xA0 page 5. This reports the first failure reason
and DMA/TIM4 evidence, current DMA flags/count/config, IRQ27 enable/pending/
active state and the raw IRQ27 and IRQ85 priority bytes. It also reports IRQ85
active state. The app keeps the existing pages and introduces no PFIC
priority changes. The WCH SDK identifies IRQ27 and documents the PFIC layout.
[WCH peripheral header](https://raw.githubusercontent.com/openwch/ch32v307/main/EVT/EXAM/SRC/Peripheral/inc/ch32v30x.h)
[WCH PFIC header](https://raw.githubusercontent.com/openwch/ch32v307/main/EVT/EXAM/SRC/Core/core_riscv.h)

## USB-PERF-01 measurement build

### Baseline and source findings

The reproducible baseline is `build-rgb-transport-recovery-60fps`
(`35fac42`, application SHA-256
`56af08acf87068f8cd40c3c1d3722591e36e52e1d01d8d36e00f478c3ffabc53`).
It has the eight-entry completion-aware keyboard FIFO and press-time usage
ownership. A separately identifiable INPUT-01 physical transition-preservation
build was unavailable. The layout in this baseline reads the current matrix
state and detects changes against its previous pass, so a press and release
entirely between layout passes can be outside the USB FIFO's visibility.

Two read-only idle trials of the connected HE36 ran for 2.015 and 2.016 s.
The running application hash was unverified. Status version 1 reported
mounted, requested/boot/config-descriptor interval 1/1/1, report protocol,
28 bytes, idle 0. No new keyboard reports were needed during the second
trial. Acquired matrices were about 10,447/s and processed matrices about
9,239/s. The two trials saw 2,833 and 2,857 ADC queue overflows, 4,936 and
4,981 dropped banks, high-water 8, and zero DMA/synchronization errors or
acquisition restarts. Keyboard queue high-water was 2, with zero recorded
overflows and zero transfer errors. Stable hardware acquisition with incomplete
foreground publication is a separate observed issue. These trials did not
measure controller-to-rearm latency or attribute the ADC drops to USB.

The active generated WCH USBHS DCD reports High Speed unconditionally in its
reset event. TinyUSB speed and the generated `bInterval=1` therefore describe
the stack's configuration. Confirm actual speed with host-side enumeration
and the booted diagnostic build's raw USBHS `SPEED_TYPE`. At High Speed,
`bInterval=1` allows a 125 µs service interval. Successful completions depend
on actual reports and cannot establish the host's IN-token cadence.

With keyboard priority enabled, `main.c` services the USBHS controller before
`tud_task()`. In `usbd.c` TinyUSB clears the endpoint busy/claimed state and
dispatches the class callback during `tud_task()`. The keyboard callback checks
the generation, length and bytes, then retires the transfer. The queue normally
gets its next submission in `hid_send_reports()` from `layout_task()`, after
interleaved acquisition, analog work and layout traversal. This establishes a
possible software gap, whose duration and impact remain to be measured.

The supplied `AE64-Pro-v0.12-complete-source.txt` binds scan, key processing,
report scheduling and endpoint writes to the stock image. Its board code also
documents the native ring's lack of full-queue rejection. The custom gamepad
code separates physical evaluation from USB submission, uses an eight-record
bounded digital queue and defaults to a 1 ms service gate. Those design
choices do not establish the scheduling or speed of native keyboard reports.

### Diagnostic image and protocol

`build-usb-8k-deterministic` enables `-UsbPerfDiagnostics`
(`HE36_USB_PERF_DIAGNOSTICS`, default OFF). The image keeps the baseline
scheduler and USBHS dual service path. It adds no sample producer and changes
no descriptors, endpoint setup, acquisition tuning or queue policy. The
diagnostic consumes 272 bytes of static SRAM (24,532 bytes total, 44 bytes of
conservative static headroom, with the existing 7,680-byte stack reservation).
Application size increases from 95,204 to 96,924 bytes. Compare scan counters
against the default build before interpreting heavily loaded timing captures.

The host suite passed all 70 Python tests and the C suites, including new
wraparound, timing-pairing and queue-barrier tests. ELF and Foundation
package validation passed. Static USB descriptors and dereferenced USB
strings matched the baseline. Recovery, reset stub and scanbench binaries
matched byte for byte. With diagnostics OFF, the application, commit page
and Foundation image also matched byte for byte.

| Artifact | SHA-256 |
| --- | --- |
| `he36_hmk.bin` | `c355eed2b6482fee683afb5ef4a1771c8fac7d50c04f48b360ee9890f0cc50d0` |
| `he36_hmk.elf` | `3e994cb3286ee2cbef2be7a60e65944b054a7c7851ac57cfcbd7eb5070d9592b` |
| `he36_app_commit.bin` | `4aee5dff18965a7dfa19216ebc74ea4c474da8cd83c8878f70323141bedc4837` |
| `he36_foundation.hex` | `3cfe604362a4f5be8c6238e3f4fd8d2dc8c35afed288ae80f4935e787d0277f7` |

- `platform/ch32v305/usb_hs.c` and `include/he36_usb_perf.h` distinguish IRQ
  handler entries, foreground calls and service passes with flags. The
  controller observation is the transfer flag with the IN token for keyboard
  endpoint 0x81. It is software observation of a latched indication for a
  one-packet report. It cannot date when the flag was first raised or count
  host IN tokens or NAKs. The IRQ-mask interval measures the local IRQ85
  exclusion around foreground DCD service, including intervening interrupt
  work. It does not measure all global interrupt masks.
- `platform/ch32v305/usb_perf.c` records six phases. Report arming is timestamped
  at entry to an accepted TinyUSB submit call. There is one extra queue-slot
  timestamp per report. Valid callback pairing requires a single observed
  keyboard IN, falling between submission and callback. An already queued
  successor is sampled from both the callback and controller observation.
  Session and queue barriers discard pending rearm samples. Counts, totals
  and bins use unsigned wraparound. Maximums are since boot.
- `external/libhmk.patch` reproduces the trace points in libhmk
  `matrix.c`, `layout.c`, `hid.c` and `commands.c`. Physical
  edge-to-commit is a sampled correlation of the latest calibrated transition
  with the same key and direction in ordinary layout processing and the
  resulting report batch. It cannot attribute individual keys in a batch or
  see presses lost before layout. Raw physical edge counts include unmapped
  keys and cannot be subtracted from report counts to infer key loss.
- `0xA8` version 1 remains 3 pages. Version 2 accepts the same read operation,
  returns 8 pages and retains the old contents for pages 0–2. Page 3 reports
  controller evidence, SysTick frequency, IRQ/PFIC state, raw speed,
  clock-control registers and frame number. Pages 4–6 each contain two
  7-word timing records in the order decoded by `tools/hmk_analog.py`.
  Each record is count, total, max and bins under 25, 25–<125, 125–<250,
  and at least 250 µs at the 18 MHz tick rate. Page 7 reports press edges,
  release edges and unpaired valid callbacks.

### Hardware comparison procedure

1. Keep the 60 FPS recovery baseline available. Capture baseline and diagnostic
   runs on the same host and USB port using `python tools/hmk_analog.py usb-perf
   --baseline --seconds 15` and `python tools/hmk_analog.py usb-perf --seconds 15`
   respectively. Select 1, 2, 4 and 8 kHz and reboot as required for the boot
   setting. Verify actual speed and endpoint 0x81's descriptor in a host USB
   view or capture. Compare USBHS `SPEED_TYPE` (1 = High Speed), `bInterval`,
   the HID protocol and report length in each run.
2. At each rate capture idle, ordinary typing, Rapid Trigger, simultaneous and
   advanced-key transitions, then repeat with both zones animated, XInput
   enabled and configurator activity. Preserve the same input patterns and
   Keyboard Inspector settings. Use a USB analyzer for actual bus timing if
   available. Compare ADC throughput, both queue overflow counters, dropped
   banks and reports delivered. Where the endpoint is idle, expect zero
   completed reports with HID idle 0.
3. A consistent callback-to-arm delay under queued load supports testing one
   bounded keyboard-only service immediately after `tud_task()`.
   A dominant controller-observation or dispatch delay instead calls for
   examining the existing controller and event servicing. Verify ordinary
   releases, modifiers, boot/report mode, wake and RGB recovery, then check
   calibration and settings persistence. A hardware timing histogram and a
   same-host Keyboard Inspector comparison are still required before choosing
   any scheduling change.

### First measured comparison and fast-rearm candidate

The operator's 15.119 s diagnostic capture confirmed raw USBHS speed type 1,
mounted report protocol, 28-byte NKRO and requested/boot/descriptor interval 1.
It observed all 439 successful keyboard IN reports via IRQ service, with zero
unpaired completions, failed reports or keyboard queue overflows. The
foreground controller fallback saw no service flags during this window.
The IRQ path remains paired with the existing independent polling fallback.

| Measured interval | Samples | Mean | At least 125 µs |
| --- | ---: | ---: | ---: |
| Matched matrix edge to report commit | 111 | 118.1 µs | 56 |
| Commit to arm | 439 | 6.8 µs | 7 |
| Arm to controller observation | 439 | 69.7 µs | 27 |
| Controller observation to callback | 439 | 91.4 µs | 127 |
| Callback to next arm, queued successor | 7 | 137.5 µs | 7 |
| Controller observation to next arm, queued successor | 7 | 310.0 µs | 7, of which 6 were at least 250 µs |

The capture measured 10,454 acquired and 8,769 processed matrices/s, 26,874
ADC queue overflows, and 53,582 dropped banks. The stock workload run
measured 10,444 acquired and 9,015 processed matrices/s, with 362 successful
reports and 23,378 ADC queue overflows. Different input volumes prevent an
isolated overhead comparison. The paired timing bins identify a software
rearm delay when the queue is waiting. They also identify an earlier
dispatch delay that this first change leaves for a separate measurement.

`build-usb-8k-fast-rearm` keeps `-UsbPerfDiagnostics` and adds the default-off
`-KeyboardFastRearm`. A validated completion requests one early foreground
service if the FIFO already has a successor. The main loop consumes that
request immediately after `tud_task()` returns. The same keyboard sender
checks session, ownership, queue age and endpoint readiness. A transport
barrier invalidates the request. Pending USB events, input suppression and
guided calibration defer to the normal path. The callback never submits
reports. Shared HID, XInput and layout cadence retain the existing call
order, with no changes to the USBHS or ADC interrupt paths.

The candidate application is 97,100 bytes (+176 relative to the instrumented
baseline), with identical static SRAM use. All 70 Python tests and the C
suites passed, including early rearm, barriers and normal retry. The ELF
checks and Foundation packaging passed. Static USB descriptors, recovery,
reset stub and scanbench matched the instrumented baseline.
With fast rearm disabled and build metadata pinned, the application, commit
page and Foundation image matched the instrumented baseline byte for byte.

| Candidate artifact | SHA-256 |
| --- | --- |
| `he36_hmk.bin` | `bb1918e14f5fe463e803523584eb00dcd188aa2330c4d61b70f8e3100850bc49` |
| `he36_hmk.elf` | `2ccf2c7e1c1d33f46d756819ef7e832469b506a508cb6e6bc9492d9253393d72` |
| `he36_app_commit.bin` | `998abbb10c9c2f9b0758a9df01237d1a389e6752b58cc9e97f34ccc69222a21c` |
| `he36_foundation.hex` | `21e2bfbda5bf473dbada2dd57a1070135a056d9223cf6b6f491a4d9519920ea0` |

After manually installing the candidate, run
`python tools/hmk_analog.py usb-perf --seconds 15` under the same 8 kHz typing
pattern and settings. Compare the two pending-successor histograms using
their sample counts. A repeat with rapid alternating keys can yield more
pending samples. Check processed scan rate, both overflow counters, and
ordinary press/release and USB resume behavior. The candidate still needs
that hardware capture.

### Fast rearm result and early-dispatch candidate

The operator's fast-rearm run completed 462 keyboard reports. Callback-to-arm
averaged 9.4 µs for the two queued successors, and both were below 25 µs.
The previous seven queued successors averaged 137.5 µs and all took at
least 125 µs. Controller observation-to-arm for queued successors fell
from 310.0 to 207.2 µs on average. The small samples establish that the
shorter path runs. They do not estimate a reliable tail percentile.

Controller observation-to-callback averaged 90.2 µs, compared with 91.4 µs
before fast rearm. Of 462 callbacks, 124 took at least 125 µs and nine took
at least 250 µs after controller observation. Scan throughput was 10,446
acquired and 8,854 processed matrices/s (previously 10,454 and 8,769), with
25,817 ADC queue overflows (previously 26,874). There were no failed or
unpaired keyboard completions, keyboard queue overflows or ADC restarts.

`build-usb-8k-early-dispatch` keeps the same diagnostics and rearm settings.
It adds one foreground checkpoint after analog work and the existing scan
service, immediately before layout. It runs only while a mounted, awake
keyboard has a report in flight and the TinyUSB event queue is nonempty.
The app-only `external/tinyusb-usbd-one-event.patch` caps this checkpoint
at one event from the same FIFO with a zero timeout. It leaves the normal
top-of-loop drain in place. The event at the head can belong to another
USB interface, which preserves wire event order. No new dispatch runs from
an ISR. The build keeps the USBHS polling fallback and ADC service points.
The default-off build option is `-KeyboardEarlyDispatch`.

The application is 97,564 bytes (+464 bytes compared with fast rearm), with
the same 24,532 bytes of static SRAM use. The host suite, ELF checks and
Foundation packaging passed. Static descriptor payloads, recovery, reset
stub and scanbench match the fast-rearm image.

| Candidate artifact | SHA-256 |
| --- | --- |
| `he36_hmk.bin` | `d3bef337f6452697b10b41b10421a55dcfef39903af2c0d5bb8ff0e220918cd1` |
| `he36_hmk.elf` | `539290c9c39007da6448ab6b41d2bde2325df279fb06abca8431ed9e08cd1f50` |
| `he36_app_commit.bin` | `1775408811b2b9028978537bb149d2d8d2ad00e292a229090e46234e5fac7d40` |
| `he36_foundation.hex` | `2b702ee7576257746f9721cb78ae5cba884227f98f721c235a24912149f67d6f` |

In the operator's 15.117 s early-dispatch capture, controller
observation-to-callback averaged 58.5 µs (previously 90.2 µs).
Two of 379 callbacks took at least 125 µs (0.5%, previously 124 of 462,
26.8%). None took at least 250 µs (previously nine). All 379 successful
reports paired with a controller observation. There were zero keyboard
report failures or queue overflows. No report was waiting when a callback
completed, so the queued-successor rearm histograms have no samples.

Acquisition was 10,459 matrices/s and processing was 8,812 matrices/s
(previously 10,446 and 8,854). ADC queue overflows increased from 25,817
to 27,724 and dropped banks from 51,394 to 53,331. The input volumes
differ between runs, so this capture does not establish that the change
caused the ADC counts to rise. A matched workload with simultaneous keys
and Rapid Trigger is needed to compare queue headroom and queued rearm.
Host event timing and physical transition preservation remain unverified.

A second early-dispatch capture ran for 15.116 s and completed 960 reports
without a failed or unpaired completion or keyboard queue overflow.
Controller observation-to-callback averaged 59.9 µs. Eleven callbacks
(1.15%) took at least 125 µs and none took at least 250 µs. All 960 reports
armed within 25 µs of commit. The keyboard queue high-water remained one,
so this run also yielded no queued-successor rearm samples.

Acquisition held at 10,463 matrices/s, while processing fell to 8,717
matrices/s. There were 28,805 ADC queue overflows and 56,050 dropped banks,
with zero DMA errors or scanner restarts. These counts concern sensor
snapshots. The 1,027 detected physical edges and 960 completed reports
cannot be compared one for one because a report can carry multiple
changes and physical edges can leave logical keyboard state unchanged.

The paired UCX and Keyboard Inspector captures confirm that the Inspector
goal remains open on early dispatch. UCX endpoint rundown identified the
High Speed interrupt IN endpoint 0x81 with `bInterval=1`. Of 587 interrupt
completions, 547 were successful 28-byte keyboard transfers. The other 40
were 64-byte configurator transfers on 0x01 and 0x83.

The 18.31 s keyboard completion window contained 580 HE36 Inspector events.
Folding timestamps onto a 125 µs period gave a normalized 8 kHz phase
concentration of 0.154 at UCX completion and 0.061 at Inspector input.
Zero denotes uniform phase and one denotes identical phase. Exactly
8,000 Hz was the strongest phase component tested across 7,900–8,100 Hz
at UCX, where phases still occupied the full period. Inspector had no
distinct 8 kHz peak. These measurements show a weak 8 kHz component
in the Windows USB transfer completion timestamps that is weaker by
Inspector. They do not locate the first loss of timing coherence: UCX
timestamps are taken in software after the electrical transaction.
The next discriminating measurement is a physical High Speed USB capture
of endpoint 0x81 against SOF, or a same-host AE64 control at the UCX and
Inspector points if physical capture is unavailable. No firmware change
is justified by the two timestamp streams alone.

## XInput performance on the early-dispatch baseline

The candidate starts from `build-usb-8k-early-dispatch` and retains the
same build options, including USB timing diagnostics, early dispatch and
fast rearm. It brings forward only the XInput work and targeted host
checks from the earlier GP-01 experiment.

The earlier idle hardware comparison measured about 10,453 acquired and
8,809 processed matrices/s with XInput off. With XInput on, three windows
measured 10,449–10,452 acquired and 7,233–7,254 processed matrices/s.
ADC queue overflows rose from 1,894/s to 3,662–3,682/s and dropped or
resynchronized banks from 3,558/s to 6,724–6,732/s. XInput-on timing was
31.89 µs mean bank interval, 36.11–36.13 µs mean foreground service
interval, 26.36–26.40 µs mean foreground publication time and 5.69 µs
mean DMA ISR body. The acquisition counters held steady. The measured
slowdown in that comparison was in foreground processing. These are
historical observations on the installed comparison image. They are
not a benchmark of the new candidate.

- `xinput_task()` checks the endpoint and TinyUSB readiness and busy
  state ahead of analog preparation. The existing claim and immutable
  transfer-buffer rules still apply. Rejected and failed submissions
  leave the latest report eligible for retry.
- Each stick caches its four direction aggregates and each trigger caches
  its aggregate independently. The curve, profile and stick settings
  participate in cache invalidation. Clear, suppression and USB session
  boundaries invalidate results explicitly. Digital button collection
  and transport retry remain independent of analog cache hits.
- A zero vector bypasses all square roots. For a single nonzero axis,
  the maximum vector magnitude is 255 and the circular correction
  multiplies that axis by one. The same analog curve can be applied
  directly. Diagonals keep the existing math and integer rounding.
- The aggregation pass resolves the mapping once and avoids redundant
  press-state writes. Layout uses one profile for gamepad lookups during
  the pass. Its pending profile switch still applies after the pass.

Use `build-xinput-performance` for the hardware A/B. For each firmware,
keep USB interval, ADC tuning, profiles and RGB settings fixed and run
`python tools/hmk_analog.py scan-telemetry --seconds 30`. Compare XInput
off, enabled with no mappings, mapped idle, cardinal and diagonal
movement, changing distances, multiple axes and triggers, and keyboard
activity with RGB enabled. Compare hardware-acquired and processed rates,
foreground and ISR timing, queue overflow and drop rates. The candidate
needs to sustain at least 8,000 **processed** matrices/s with XInput on,
with no new input or USB failures or increased queue pressure under
matched workloads. Existing scan telemetry suffices for that gate.

The build passed all 70 Python tests, the C suites, ELF validation and
Foundation validation. The XInput host test compared 262,144 stick
vectors against the original arithmetic across square/circular and
snappy/non-snappy modes. It also exercised opposite directions, curve
edits, independent triggers and digital buttons, duplicate owners,
layer/profile changes, busy-endpoint coalescing, failure retry,
suppression and reconnect. Static descriptors, recovery, reset stub
and scanbench matched the early-dispatch baseline. The keyboard and
XInput still share the same polling-interval selection path.

The application is 98,064 bytes (+500). Fast-flash code and constants
occupy 98,020 bytes. Static SRAM is 24,552 bytes (+20), leaving 24 bytes
below the stack floor in the memory report and retaining the 7,680-byte
stack reservation. Additional profiling and lookup tables were deferred.
Windows found no connected HE36 application interface during this turn.
Candidate hardware throughput, latency and queue pressure remain untested.

| Artifact | SHA-256 |
| --- | --- |
| `he36_hmk.bin` | `f8ead6f2e0b04cd9ef1932f0e937cd8bf044b171f40c4693703cb50360a8c085` |
| `he36_hmk.elf` | `c57c744d34b5640491921031ac02d6781609a0f8edb487e442d7f298a70b6a35` |
| `he36_app_commit.bin` | `6c13da0a79664ab3a52b28714b030dacd19e72fb2ca0163404f94130d4205c8c` |
| `he36_foundation.hex` | `cdd6693499b53a7682309d1637d3c1bfa3e9405440552761097309200ec73fbd` |

## Comprehensive firmware performance candidate

The candidate is built from source commit 02bb307 in
build-comprehensive-performance. The control is build-xinput-performance.
The staged control build reproduced all 18 original BIN and HEX files. The
independent clean candidate build reproduced all 18 candidate files using
the committed dependency patch and the saved generated/he36_build.h.

| Commit | Changes |
| --- | --- |
| 67ff853, 346496e | Aligned word copy, fill, and comparison. Exact SPI nibble encoding and a black tail prepared at initialization. |
| b4f2a1b, d1f912a | Break-before-make switching from the canonical wiring in flash. Fewer DMA configuration accesses with readback and transaction checks preserved. Matrix reads foreground-owned samples after bank validation. |
| 2c65c3c, c401d16 | Optional scan phase timing, watchdog pacing, inter-page clock reads only during the active gap, and shared foreground timestamps. |
| d07b58d, 346496e, e7cdb00 | Combined calibration sample and result, unchanged-key layout exit, unmapped XInput fast path, and exact 8-bit square-root factors. |
| 3b0cdd9, 02bb307 | Performance preset, opt-in application LTO, and newline-independent TinyUSB patching. |

### Offline results

| Image | BIN bytes | Fast flash bytes | Static SRAM bytes | Free below stack floor |
| --- | ---: | ---: | ---: | ---: |
| XInput performance control | 98,064 | 98,020 | 24,552 | 24 B |
| Standard candidate | 97,760 | 97,716 | 24,492 | 84 B |
| Candidate with detailed ADC timing disabled | 97,172 | 97,128 | 24,348 | 228 B |
| Candidate with application LTO | 95,844 | 95,800 | 24,504 | 72 B |

All four executables passed the 84 application ELF checks. The three candidate
variants passed Foundation packaging and produced byte-identical recovery and
reset-stub binaries to one another. The linker still reserves the same stack
region and 3,840 bytes of RGB code in slow flash. Disassembly confirms that
the ADC and USB interrupt handlers return with mret in the standard and LTO
images. It shows aligned word accesses in the memory fast paths and a call
to __udivdi3 from he36_millis(). Sharing timestamps reduces how often the
foreground needs the extended timebase conversion.

The host suite ran 70 Python tests and skipped the archived legacy probe
check because its fixture binary is absent. All 728,070 checks in the main C
suite and the separate scan, Foundation transfer, RGB, keyboard queue, wake,
calibration, and flash-controller suites passed. XInput ran 327,680 vectors,
including the full circular input grid with a linear curve. The RGB test
compared all 256 bytes with the original bit-at-a-time encoding in both
channel orders. The recovery transfer test accepted the 97,760-byte candidate.

Standard application SHA-256
d2929427775de29ce53fe244676c8187925de40f0006e462a1d42cc08cb245e0.

The control and candidate each have a he36_hmk-memory.md in their artifacts
folder. The candidate includes the ELF, linker map, ELF validation JSON,
application BIN, and matching Foundation package.

### Reproduce the build

From the project root with xPack GCC and Ninja installed, use the candidate
dependency directories. They contain pinned libhmk with external/libhmk.patch
applied and pinned TinyUSB.

~~~powershell
$existing = (Resolve-Path build-comprehensive-performance).ProviderPath
$libhmk = Join-Path $existing 'dependencies/libhmk'
$tinyusb = Join-Path $existing 'dependencies/tinyusb'
$ninja = (Get-Command ninja.exe).Source
python -m cmake -S . -B build-performance-repro -G Ninja -C cmake/comprehensive-performance.cmake --toolchain=cmake/riscv-none-elf.cmake "-DCMAKE_MAKE_PROGRAM=$ninja" "-DHE36_LIBHMK_DIR=$libhmk" "-DHE36_TINYUSB_DIR=$tinyusb" "-DHE36_BUILD_TIME=2026-12-14T00:00:00Z"
Copy-Item -LiteralPath (Join-Path $existing 'generated/he36_build.h') -Destination build-performance-repro/generated/he36_build.h -Force
python -m cmake --build build-performance-repro
~~~

Use source commit 02bb307 and copy the saved generated header after
configuration for an exact rebuild. Select a separate build directory with
-DHE36_ENABLE_LTO=ON to build the LTO variant. Set
-DHE36_DETAILED_PERF_TIMING=OFF to suppress optional ADC phase measurements
while retaining scan counters, extrema, and fault reporting. Detailed USB
timing remains independently selectable with HE36_USB_PERF_DIAGNOSTICS.

### Pending hardware measurements and deferred optimizations

Hardware before/after performance and reliability are pending. Record the
actual saved ADC tuning, sustained acquired and processed matrix rates, bank
intervals, ISR and foreground timings, queue pressure, and USB errors under
identical settings and workload. Include typing, multi-axis gamepad input,
profiles 1 and 5, Rapid Trigger, macros, configurator reads, RGB brightness,
suspend and reconnect, and settings and calibration saves. Check all 36
physical keys and measure real-time macro cadence as the loop gets faster.

Further changes to HID idle tracking, curved XInput caching, calibration
distance caching, RGB policy scheduling, flash-backed profile reads, and
dirty layout traversal need hardware evidence of a bottleneck. The small
static SRAM margin also weighs against additional caches. DMA retains its
address reload, transaction validation, and synchronization checks.

## Final low-risk performance comparison

Build E is the current build-comprehensive-performance application. Builds A
through D are under build-comprehensive-performance/comparison. The five
builds use the same 144 MHz baseline feature set and build metadata. The
scanbench settings are sample code 1 and 5 ?s. The application still reads
its active ADC tuning from saved settings at startup. Active tuning on the
physical keyboard is pending verification.

| Build | LTO | Detailed ADC timing | RGB idle fast path | BIN bytes | Fast flash bytes | Slow RGB bytes | Static SRAM bytes | Free below stack floor |
| --- | --- | --- | --- | ---: | ---: | ---: | ---: | ---: |
| A | Off | On | No | 97,760 | 97,716 | 3,840 | 24,492 | 84 B |
| B | Off | Off | No | 97,172 | 97,128 | 3,840 | 24,348 | 228 B |
| C | On | On | No | 95,176 | 95,132 | 3,840 | 24,504 | 72 B |
| D | On | Off | No | 94,576 | 94,532 | 3,840 | 24,364 | 212 B |
| E | On | Off | Yes | 94,528 | 94,484 | 3,840 | 24,364 | 212 B |

LTO saved 2,584 BIN bytes in A versus C. Turning detailed ADC timing off
saved 588 BIN bytes and 144 static SRAM bytes in A versus B. E saved another
48 BIN bytes over D. The idle host test checks that an empty poll performs
zero microsecond clock reads and that a request to either strip wakes the
encoder. The stack region is the same in every build. The free-column
values are static margins from the memory report. Peak stack use on the
keyboard remains unmeasured.

### Retained changes and validation

- Application LTO compiles eligible application and TinyUSB objects with
  -flto and links at -O2 -flto. ADC and USB interrupt code, flash writers,
  relocated RGB code, and the other sensitive objects retain a later
  -fno-lto. The RGB effects object also retains -fno-jump-tables and
  -fno-tree-switch-conversion. The linker map and ELF show the vector table
  at 0x08000140, the settings writer at 0x20000000, and RGB code at 0x08030000.
  Both interrupt handlers return with mret.
- Counters-only builds retain scan diagnostic, transport diagnostic, USB
  status, and USB timing features. E retains scanner stall and timeout
  handling and legacy gap measurements. The phase timing object is absent
  from B, D, and E. Disassembly of A and B confirms that the SysTick reads
  for detailed timing disappear from the DMA ISR, ADC collection, and
  foreground analog processing. The host diagnostic test verifies that
  zero-count timing triples produce unavailable latency values and that
  page 4 still returns the pause and interrupt fields.
- E checks both phases and pending flags before reading the clock. Power,
  output, Caps Lock, brightness, and scheduled changes still queue work.
  Recovery queues a retry and remains serviceable through its existing
  states. The host tests cover transport deadlines, DMA ownership, recovery,
  power transitions, and flash gating.
- All five applications passed 84 ELF checks and Foundation packaging.
  The recovery BIN, reset stub BIN, and scanbench BIN match byte for byte
  across A through E. The host suite passed against E, including 728,070
  main C checks and the separate ADC, USB, XInput, calibration, RGB, settings,
  and recovery suites. Python ran 71 tests with one skipped legacy-probe
  fixture. Build and test logs are in the comparison folder.

The E application SHA-256 is
f43824c5f272d1b59a20b4c4cb51e7ed8c2b1e46e67f28c2bd27ac92c7a8da7e.
The application BIN and matching Foundation HEX are in the E artifacts
directory. Each variant has an ELF validation JSON, linker map, and memory
report next to its firmware.

### Reproduce a variant

Use source commit 99ccc0d for A?D and dd79bcc for E in a checkout of this
project. Select the variant before running these commands. Keep the saved
generated header if you need to reproduce the published hash, including
its common Git metadata. The build command below uses the same pinned
dependencies that produced the published images.

~~~powershell
$variant = 'E'
$published = 'C:\GitHub\he36_reloadeduild-comprehensive-performance'
$output = "build-low-risk-repro-$variant"
$env:SOURCE_DATE_EPOCH = '1797206400'
$baseline = @{
    Foundation = $true
    OptimizeForSpeed = $true
    PersistentSettings = $true
    FastScan = $true
    AdcTimerTriggered = $true
    AdcDmaIrqScan = $true
    PerKeyCalibration = $true
    CalibrationFlashWrites = $true
    KeyboardPriority = $true
    KeyboardFastRearm = $true
    KeyboardEarlyDispatch = $true
    ReliableKeyboard = $true
    KeyboardTransitionQueue = $true
    RgbEffects = $true
    RgbSmooth30Fps = $true
    RgbLightbar60Fps = $true
    RgbTransportRecovery = $true
    RgbBrightnessExperiment = $true
    UsbRemoteWakeup = $true
    TransportDiagnostics = $true
    UsbStatusPages = $true
    UsbPerfDiagnostics = $true
    CompatibilityStage = 5
    RawOnlyScan = $true
    InterleavedAdcPolling = $true
    ScanDiagnostics = $true
    BuildScanBenchmark = $true
    ScanBenchSampleCode = 1
    ScanBenchSettleUs = 5
    LibhmkDir = Join-Path $published 'dependencies/libhmk'
    TinyUsbDir = Join-Path $published 'dependencies/tinyusb'
}
./tools/build.ps1 @baseline -BuildDir $output -EnableLto:($variant -in 'C','D','E') -DisableDetailedPerfTiming:($variant -in 'B','D','E') -SkipTests
$original = if ($variant -eq 'E') { $published } else { Join-Path $published "comparison/$variant" }
Copy-Item -LiteralPath (Join-Path $original 'generated/he36_build.h') -Destination "$output/generated/he36_build.h" -Force
python -m cmake --build $output
~~~

### Pending hardware A/B

Keyboard and gamepad scan rates, queue pressure, ADC and USB errors, input
latency, stack high-water, and RGB behavior on the physical keyboard remain
pending. Compare sustained runs at identical active ADC tuning, profile,
polling rate, and lighting settings. Use the instrumented A or C for ADC
phase and ISR timing. Use D versus E to isolate idle polling with lighting
off, static, animated, and reactive, including Caps Lock, brightness,
suspend/resume, recovery, and flash saves. Verify Rapid Trigger, advanced
keys, output release, and USB reliability on the keyboard. Keep detailed
USB latency instrumentation for these runs. The optional F variant is
deferred until the hardware comparison shows a reason to trade it away.

## Production-performance pass

Build E is the control and remains in build-comprehensive-performance.
The diagnostics-only variant is in build-production-performance/comparison/diagnostics
and the complete candidate is in build-production-performance. All three
use the same functional feature flags and -O2 LTO. The earlier instrumented
builds remain available for profiling.

| Build | USB performance and scan-poll profiling | Application BIN | Fast flash | Slow RGB code | Static SRAM | Free below stack floor |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| E | On | 94,528 B | 94,484 B | 3,840 B | 24,364 B | 212 B |
| Diagnostics reduced | Off | 92,732 B | 92,688 B | 3,840 B | 24,072 B | 504 B |
| Production | Off | 93,208 B | 93,164 B | 3,840 B | 24,072 B | 504 B |

The instrumentation cut saves 1,796 BIN bytes and 292 bytes of static SRAM.
The diagonal math and timestamp changes together add 476 BIN bytes over the
diagnostics-only variant. Production is 1,320 BIN bytes smaller than E.
These are build measurements. They do not measure throughput or CPU cycles.

Commit 4dd80f2 makes scan-poll profiling optional. Detailed scan timing
forces poll profiling on. With poll profiling disabled, the IRQ scanner
still reads its functional timeout clock, and fault, queue, acquired and
processed matrix, and bank-overrun counters remain. Bit 1 of byte 63 of
0x9F marks the poll rate and maximum poll gap as unavailable. Bit 0 retains
the existing essential-counter flag. The CLI presents those fields as null
and can report USB status v1 when the firmware explicitly rejects v2 timing.

Commit c200c16 uses a nine-step restoring square root for the 17-bit sum of
two squared axes and a 256-entry table for the exact normalized magnitude.
The generic unsigned square root remains available with the same results.
The settings task consumes the foreground millisecond timestamp and tells
the caller to refresh it after journal or calibration flash service. It
retains the microsecond inter-page gap and USB resume deferral.

The split timebase quotient passed 56,063 arithmetic checks covering
counter rollover, millisecond wrap, additional clock rates, and long
uptime. RISC-V disassembly showed that its common branch uses two native
divide and two remainder instructions in place of the libgcc division
call. Target cycle measurements are pending, so the existing coherent
counter reads and timebase conversions remain in production.

All three application ELFs passed 84 checks. The two new variants have
byte-identical recovery, reset-stub, and scanbench BINs. The relocated RGB,
RAM flash writer, vector placement, interrupt return instructions, and
sensitive LTO exclusions were checked. The production host suite passed
728,070 main C checks, 130,051 direct square-root comparisons, 327,680
XInput vectors, and the ADC, USB, RGB, settings, calibration, and recovery
suites. Python ran 72 tests with one skipped legacy probe fixture. The
production Foundation transfer test accepted the 93,208-byte application.

Use the full baseline PowerShell splat in the preceding build recipe.
Set UsbPerfDiagnostics to false and use both -DisableDetailedPerfTiming
and -DisableScanPollProfiling with -EnableLto. For the diagnostics-only
variant use commit 4dd80f2 and the libhmk dependency from Build E.
For production use commit c200c16 and the dependencies/libhmk directory
in build-production-performance. Use TinyUSB from Build E for both.
For a byte-identical build copy the saved generated/he36_build.h after
configuration as in the preceding recipe. The production firmware-source.txt
lists every source and build-input section used to produce the image.

Hardware comparison remains pending. Use Build E, the diagnostics-only
image, and the production image at matched saved settings. Record sustained
rates, queue pressure, input correctness, and RGB and USB behavior under
the specified workloads. The 8,000 Hz target has not yet been measured
for this candidate.

## RGB and timer performance pass

The application in `build-rgb-timer-performance/artifacts/he36_hmk.bin` was
built from 1a5ebd7 with the production-performance CMake settings and pinned
dependencies. The application SHA-256 is
`801434e6e71af3f69fffb28649d2434f6ca3120c3ff3c6be5f6839457d386b72`.
Use the production recipe above with `-BuildDir build-rgb-timer-performance`
and the original production libhmk and Build E TinyUSB directories.

| Build | Application BIN | Fast flash | Slow RGB | Static SRAM | Free below stack floor |
| --- | ---: | ---: | ---: | ---: | ---: |
| Production control | 93,208 B | 93,164 B | 3,840 B | 24,072 B | 504 B |
| Uniform batch | 93,252 B | 93,208 B | 3,840 B | 24,072 B | 504 B |
| Plus RV32 timer conversions | 93,120 B | 93,076 B | 3,840 B | 24,064 B | 512 B |
| Plus waveform reuse | 93,344 B | 93,300 B | 3,840 B | 24,064 B | 512 B |
| Plus pixel geometry | 93,452 B | 93,408 B | 3,840 B | 24,064 B | 512 B |

- **Uniform rendering** completes a 36-key frame in six service calls and a
  five-pixel lightbar frame in one. Complex frames still render one pixel
  per call. The foreground host test rendered all 30 keyboard and 60 lightbar
  frames scheduled during one simulated second of uniform breathing.
- **Timestamp conversion** uses one native division before the SysTick
  high word changes. Across the tested rollover and long-uptime values,
  the original path used 61–80 RV32 instructions and the new path used
  nine before high-word rollover and 23 after. The original full-width
  microsecond API, coherent read loop, and large-divisor fallback remain.
- **Waveform reuse** compared the running target transport before and after.
  The uniform keyboard frame fell from 7,408 to 5,623 instructions and the
  uniform lightbar frame from 1,941 to 1,049. In the alternating-color
  case it added 350 and 40 instructions per frame, respectively. Mixed
  pairs also improved. The DMA buffers matched in all six measurements.
  Host tests additionally cover both pad formats, Caps Lock, cap changes,
  and retry after a transfer fault.
- **Geometry** reduced mean renderer instructions per pixel from 133.5 to
  99.2 for Galaxy and 127.2 to 92.3 for Rotation, with 984 samples per
  effect across both zones. Waves remained at 87.8. The host comparison
  checks physical positions, all brightness settings, all flag combinations,
  and the equivalent headings 256 and 0. The renderer links at 0x08030000.

The timer, encoding and geometry instruction counts came from independently
built RV32 application ELFs executed in an emulator. The counts describe
executed instructions in isolated functions or software service calls.
Hardware cycle timing and whole-keyboard performance require physical runs.
The final build passed 84 ELF checks, Foundation packaging, and the full host
suite, including the Foundation application transfer. The reset stub and
recovery image hashes match the production control.

Physical A/B measurements are pending for RGB off, uniform breathing,
Galaxy and Rotation, rainbow and reactive effects, gamepad with animated RGB,
and gamepad plus Rapid Trigger with animated RGB. Measure sustained acquired
and processed scan rates, foreground gaps, RGB cadence, missed frames,
overflows, dropped banks, and USB report failures at matched settings.
