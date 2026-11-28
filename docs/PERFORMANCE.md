# Performance

> **Historical engineering record, not a current test procedure.** This document
> mixes local build measurements, derived budgets, and old debugger observations.
> Probe-derived values are not current device-state or acceptance evidence; no
> debugger, reset, flash, or power-cycle instruction here is authorized. Current
> device operations require exact current-session authorization and a separately
> reviewed plan (see [`FLASHING.md`](FLASHING.md) and [`RECOVERY.md`](RECOVERY.md)).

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
