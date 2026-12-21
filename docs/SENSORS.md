# Sensors

> Status: the wiring, the conversion order and the banks are **verified** from
> the OEM image and from the operator's measurements. Polarity, settling time and
> linearity are **not** verified; nothing here claims otherwise. Grades: verified
> (measured or stated by the operator), probable (inferred from the OEM image),
> unknown.

## 1. Signal chain

```
 36 Hall sensors, 3 banks of 12
        |
        | one bank enabled at a time (one-hot, active low)
        v
 12 analogue outputs of that bank -> ADC1 channels IN4..IN15
        |
        | 12 conversions, one DMA sequence into s_buffer[12]
        v
 he36_sensor_poll(): map slots to key indices, smooth, subtract baseline
        |
        v
 analog_task()/analog_read()  (libhmk)  ->  matrix_scan()  ->  HID
```

There is no multiplexer and no external ADC. The three banks are three separate
supply switches for the Hall sensors, which is why only one group can be read at a
time and why the twelve channels of a bank are always converted together.

## 2. Electrical facts

| Quantity | Value | Grade |
| --- | --- | --- |
| Hall sensor supply | 3.82 V | verified (operator) |
| ADC reference (VDDA) | 3.03 V | verified (operator) |
| Series divider between sensor and pin | none | verified (operator) |
| Multiplexer | none | verified (operator) |
| ADC resolution | 12 bit, 0..4095 | verified (OEM configuration) |
| Volts per count | 3.03 V / 4096 = 0.740 mV | derived |
| Sensor output vs travel | non-linear | verified (the OEM ships a LUT) |
| Sensor output polarity | falls on press | operator capture on 35 reachable keys (D-044) |

Consequences that the code takes seriously:

* Counts are ratios of 3.03 V, **not** of 3.3 V. A 3.3 V assumption is a silent
  2.3% error on every reading (D-023).
* The sensor rail is 0.79 V above the reference. The output of a Hall sensor at
  the end of travel can therefore sit at or above 4095, so **4095 is a legal
  reading** and must not be treated as a fault. Saturation is reported as
  saturation, not as an error.
* A raw count says nothing about travel. Every threshold in this project is
  expressed as *counts above that key's own baseline*.

## 3. ADC channels and pins

| ADC channel | Pin | Physical column (left to right in the key map) |
| --- | --- | --- |
| ADC10 | PC0 | 11 |
| ADC11 | PC1 | 10 |
| ADC12 | PC2 | 8 |
| ADC13 | PC3 | 9 |
| ADC4 | PA4 | 7 |
| ADC5 | PA5 | 6 |
| ADC6 | PA6 | 0 |
| ADC7 | PA7 | 1 |
| ADC14 | PC4 | 2 |
| ADC15 | PC5 | 3 |
| ADC8 | PB0 | 4 |
| ADC9 | PB1 | 5 |

The pins are not in channel order on the package and the conversion order is not
physical order; both permutations are data in `bsp/he36/sensor_map.c` and are
covered by host tests, so neither can drift silently.

## 4. Banks

| Bank | Enable pin | Keys |
| --- | --- | --- |
| 0 | PC13 | 0..11 |
| 1 | PC14 | 12..23 |
| 2 | PB10 | 24..35 |

Active **low**, one hot: exactly one line is low, the other two are high. The
sequence is always "drive the previous bank high, settle, drive the next bank
low" — never overlap, because two enabled banks would put 24 sensors on the same
twelve ADC inputs.

libhmk's analogue layer has no concept of one-hot banks; it asks for "mux index"
0..2. The port presents the one-hot masks {1, 2, 4} as those indices and keeps the
translation in `sensor.c` (D-021).

## 5. The 36 key indices

`key = bank * 12 + slot`, where **slot is the conversion order inside the bank**
(channel 10 first, channel 9 last). This is what `analog_read()` and the whole
libhmk pipeline index, so it must not be confused with physical order.

| # | Key | Bank | Slot | ADC | Pin | Physical column |
| --- | --- | --- | --- | --- | --- | --- |
| 0 | ESC | PC13 | 0 | ADC10 | PC0 | 11 |
| 1 | 1 | PC13 | 1 | ADC11 | PC1 | 10 |
| 2 | 2 | PC13 | 2 | ADC12 | PC2 | 8 |
| 3 | 3 | PC13 | 3 | ADC13 | PC3 | 9 |
| 4 | 4 | PC13 | 4 | ADC4 | PA4 | 7 |
| 5 | 5 | PC13 | 5 | ADC5 | PA5 | 6 |
| 6 | 6 | PC13 | 6 | ADC6 | PA6 | 0 |
| 7 | TAB | PC13 | 7 | ADC7 | PA7 | 1 |
| 8 | Q | PC13 | 8 | ADC14 | PC4 | 2 |
| 9 | W | PC13 | 9 | ADC15 | PC5 | 3 |
| 10 | E | PC13 | 10 | ADC8 | PB0 | 4 |
| 11 | R | PC13 | 11 | ADC9 | PB1 | 5 |
| 12 | T | PC14 | 0 | ADC10 | PC0 | 11 |
| 13 | CAPS | PC14 | 1 | ADC11 | PC1 | 10 |
| 14 | A | PC14 | 2 | ADC12 | PC2 | 8 |
| 15 | S | PC14 | 3 | ADC13 | PC3 | 9 |
| 16 | D | PC14 | 4 | ADC4 | PA4 | 7 |
| 17 | F | PC14 | 5 | ADC5 | PA5 | 6 |
| 18 | G | PC14 | 6 | ADC6 | PA6 | 0 |
| 19 | LSHIFT | PC14 | 7 | ADC7 | PA7 | 1 |
| 20 | Z | PC14 | 8 | ADC14 | PC4 | 2 |
| 21 | X | PC14 | 9 | ADC15 | PC5 | 3 |
| 22 | C | PC14 | 10 | ADC8 | PB0 | 4 |
| 23 | V | PC14 | 11 | ADC9 | PB1 | 5 |
| 24 | B | PB10 | 0 | ADC10 | PC0 | 11 |
| 25 | LCTRL | PB10 | 1 | ADC11 | PC1 | 10 |
| 26 | FN | PB10 | 2 | ADC12 | PC2 | 8 |
| 27 | LALT | PB10 | 3 | ADC13 | PC3 | 9 |
| 28 | SPACE | PB10 | 4 | ADC4 | PA4 | 7 |
| 29 | GRAVE | PB10 | 5 | ADC5 | PA5 | 6 |
| 30 | F1 | PB10 | 6 | ADC6 | PA6 | 0 |
| 31 | F2 | PB10 | 7 | ADC7 | PA7 | 1 |
| 32 | F3 | PB10 | 8 | ADC14 | PC4 | 2 |
| 33 | F4 | PB10 | 9 | ADC15 | PC5 | 3 |
| 34 | F5 | PB10 | 10 | ADC8 | PB0 | 4 |
| 35 | F6 | PB10 | 11 | ADC9 | PB1 | 5 |

## 6. Timing

| Step | Value | Basis |
| --- | --- | --- |
| ADC clock | 18 MHz (PCLK2 144 MHz / 8) | measured configuration, above the 14 MHz datasheet limit (D-022) |
| Sample time | 239.5 cycles + 12.5 conversion = 252 | RM, `SMP=0b111` |
| One channel | 252 / 18 MHz = 14.0 us | computed |
| One bank (12 channels) | 168 us | computed |
| Bank settle after switching | 111 us | OEM's 16 000-cycle wait, **not** a measured minimum |
| Full 36-key scan (continuous DMA) | about 3 x 2 x 168 us = 1.008 ms, or 992 Hz | nominal calculation from `he36_sensor_poll()`, before loop jitter |

The continuous DMA scanner discards the first pass after each bank switch and
publishes the next pass. Earlier measurements near 1 kHz were taken on
`he36_kbd`. In the new libhmk image, **Calibration** shows full scans per second
from the firmware counter over approximately one second. USB report polling
and the advanced-key tick rate are separate.

libhmk uses `4095 - ADC` internally so travel increases during a press. hmkconf
converts the filtered readings back to physical ADC polarity for display. The
bottom-out threshold is a change in counts, not a second absolute ADC value.

### Fast-scan candidate

The opt-in libhmk build uses 41.5 sample cycles plus 12.5 conversion cycles at
the existing 18 MHz ADC clock. DMA alternates between two 12-sample halves.
The scanner discards any pass whose successor started before the 24 us
settling window ended. It copies the completed half before switching banks,
rejecting copies that crossed a DMA boundary. This keeps the converter running
continuously and overlaps processing with the next bank's settling.

Two 36 us passes per bank give a nominal 216 us full scan, or about 4,630 Hz
before software delays and extra discarded passes. The 24 us settle time is
an experimental setting. Use Calibration to confirm at least 4,000 full scans
per second on hardware, with all 36 keys stable at rest and responsive under
rapid presses and RGB activity. Compare ADC spread and travel with the
conservative image before treating this timing as qualified.
[WCH reference manual, ADC sampling-time register](https://ch32-riscv-ug.github.io/CH32V20x/datasheet_en/CH32FV2x_V3xRM.PDF)

### RGB Foundation fast scan

The HE30 v0.28 donor source uses a 12 MHz ADC clock and 7.5 sample cycles in
its fast path. The RGB Foundation adopts that timing, giving a computed
20 us 12-channel pass. It preserves the HE36 continuous DMA design and uses
the current DMA rank and elapsed SysTick time to accept only fully settled
passes after the experimental 12 us mux window. Only a fresh bank advances
its 12 keys' filters and actuation state. A two-pass bank cadence corresponds
to about 8,333 full scans/s before foreground scheduling overhead. The rate
and the shorter sample window's stability still need HE36 hardware measurements.

## 7. Where the code lives

| File | Responsibility |
| --- | --- |
| `platform/ch32v305/adc.c` | ADC1 + DMA1 channel 1, 12 half-word conversions per bank, clock, calibration, bounded waits |
| `bsp/he36/sensor_map.c` | pure tables and helpers: channels, pins, banks, key names, HID usage, smoothing |
| `bsp/he36/sensor.c` | bank interlock, scan state machine, publish into the `.noinit` block at `0x20007E00` |
| `port/libhmk/analog.c` | libhmk adapter: `analog_init`, `analog_task`, `analog_read` |

The scan block is deliberately placed in `.noinit` SRAM so the last scan
survives a reset and can be read by a debugger (see [MEMORY_MAP.md](MEMORY_MAP.md)).
Its header carries a `stage` marker for bring-up, which is how "how far did it
get" is answered without a UART.

## 8. Filters

Two cascaded low-pass stages, both intentional:

1. **The port's 1/8 accumulator** (`he36_smooth_u16`), matching the OEM:
   `next = prev - prev/8 + raw/8`. Integer arithmetic gives it a dead band of up
   to 7 counts, which is exactly the noise floor the thresholds must clear.
2. **libhmk's EMA** with `EMA_EXPONENT 4`, applied on top inside the library.

`analog_read()` returns the **raw** count, because libhmk expects raw values and
applies its own filtering; the smoothed value is published in the scan block for
observation.

## 9. Baselines

Phase 2 captures a baseline per key on the first complete scan and reports it in
the scan block. It is **not** yet a calibration:

* there is no drift compensation,
* there is no per-key actuation point,
* there is no persistence across power cycles (that is Phase 7),
* `HE36_CMD_SCAN_ZERO` re-captures the baseline on demand from the debug channel.

Phase 6 replaces this with the OEM-shaped model: per-key float baseline,
`baseline - value` distance, a 201-entry non-linearity table per key class, and a
configurable actuation point.

## 10. Open questions (must be answered on the bench)

| # | Question | Experiment |
| --- | --- | --- |
| Q-S1 | Which direction does a count move when a key is pressed? | Historical live-read proposal is retired; no approved device read workflow exists. Revisit only in an independently reviewed, explicitly authorized hardware plan. |
| Q-S2 | Is 111 us of settling enough? | Hardware measurement deferred; requires an independently reviewed, explicitly authorized plan. |
| Q-S3 | Do the twelve pins of one bank belong to the keys the OEM image says? | Hardware measurement deferred; requires an independently reviewed, explicitly authorized plan. |
| Q-S4 | Does any sensor saturate at 4095 at rest or at bottom-out? | Hardware measurement deferred; requires an independently reviewed, explicitly authorized plan. |
| Q-S5 | Is the noise floor below the dead band (7 counts)? | Hardware measurement deferred; requires an independently reviewed, explicitly authorized plan. |
| Q-S6 | Does the OEM's 201-entry table cover 0..4095 or a normalized range? | static analysis of the OEM LUT at `0x1244C` (stride 402 bytes) before Phase 6 |

## 11. Historical bench procedure (not currently approved)

Previous bench notes used `tools/flash.ps1`, debugger reads, and physical
power cycles to inspect sensor values. Those operations require exact current-
session authorization and a reviewed image-specific plan; the command sequence
is intentionally omitted here. See [FLASHING.md](FLASHING.md) and
[RECOVERY.md](RECOVERY.md) for current restrictions.

When an authorized sensor-validation plan exists, it should identify the exact
image and digest, safe read method, tested key indices, expected movement, and
stop conditions. Do not treat old captures or source/build results as current
device evidence.

## Early bank selection experiment

The opt-in Foundation application switch -AdcEarlyBankSelect requires the
timer DMA interrupt backend. After validation of the completed transaction,
TIM4 and DMA1 channel 1 must be disabled and fenced before the GPIO switch.
The CPU then owns the frozen buffer until all twelve samples have been
copied. Rearm is forbidden in this intermediate state. The snapshot retains
the previous bank identity, generation and diagnostic selection timestamp.
The next bank settles throughout the copy and rearm and still receives the
full configured TIM4 delay and 2 microsecond guard. The additional physical
settling interval has not been measured with a scope.

For offline comparison of captures, tools/hmk_analog.py raw-noise reads
calibration command 0xA5 operation 2 on an exclusive raw HID handle. The
readings are asynchronous snapshots of the most recent unfiltered ADC
value. Each round samples all 36 keys in a reproducibly shuffled order.
Compare the same key at rest across runs with unchanged tuning and lighting.
Filtered analog-info readings cannot establish raw noise improvement.

## One-shot hardware comparison on Profile 7

Measured on one HE36 via Foundation USB, in standard, early, early, standard
order. The two middle trials used the same boot. The first reboot selected
Profile 7 after Profile 1 was active before the update. All four trials
used Profile 7, sample code 1, a configured 5 us settle interval, the 2 us
guard, nominal 12 MHz ADC and nominal 18 MHz SysTick. Calibration generation
remained 22. The standard image was restored and verified after the test.

| Trial | Acquired and processed Hz, nominal ticks | Processed Hz, host clock | Mean per-key SD (ADC counts) | Mean peak-to-peak |
| --- | ---: | ---: | ---: | ---: |
| A1 | 10723.99 | 10809.08 | 3.2300 | 19.47 |
| B | 10651.19 | 10736.70 | 3.2275 | 19.61 |
| B2 | 10651.21 | 10736.76 | 3.2087 | 19.31 |
| A2 | 10724.10 | 10810.84 | 3.2400 | 19.69 |

The rates use page 1 counter differences over ten host seconds per trial.
The reported device rate agreed with nominal SysTick timing. The observed
tick deltas corresponded to 18.143 to 18.146 MHz against host monotonic
time. The offset was present in both builds. Its cause was not isolated.

Each subsequent raw capture collected 384 snapshots per key. The mean of
the 36 per-key population standard deviations fell from 3.235 to 3.218
counts, but bank 0 rose by 0.003 and bank 2 rose by 0.041 while bank 1
fell by 0.094. An exploratory paired bootstrap across keys (10,000 draws,
seed 7515) gave a central 95% interval of -0.058 to +0.025 counts for the
change. Shared bank effects and the small number of boots limit inference.
This is insufficient evidence to enable early selection in the standard build.

No DMA, synchronization, trigger, timeout, sensor or ADC errors, restarts,
settings pauses or additional queue losses were seen in the measurement
windows. Counters were already nonzero by the first post-boot checks.
Standard had 175 queue overflows and 176 dropped banks. Early had 173
and 175. Both reached depth 8. The source of those early losses remains
unresolved. These results cover idle scans and raw polling only.

Local captures are build-oneshot/noise-A1.json and noise-A2.json, and
build-oneshot-early/noise-B.json and noise-B2.json. Each includes the
image SHA-256, raw values and three counter snapshots.

### 1.0.2 longer settling trial

Verified in source and host tests. With `-AdcEarlyBankSelect -AdcLongSettle`,
the application takes the greater of 8 us and the validated request. For a
saved 5 us (0x9E), 0x9F reports 8 us. The normal 2 us guard brings the
programmed wait after arming to 10 us. At 144 MHz, expect TIM4 PSC 0,
ATRLR 1441 and CH4CVR 1440. The bank also settles during copying and rearm.
The ADC rank sampling window is unchanged.

Estimate only. At sample code 1, adding 3 us per bank to the previous early
trial gives approximately 9,720 matrices/s. Longer requests or slower ADC
sampling can reduce throughput further. The cause of the reported G repeats
is unknown. In the four idle captures above, G (index 18, bank 1, ADC6)
had population SDs of 3.258, 3.037, 3.373 and 3.175 counts in trial order.
These measurements do not establish a supply routing issue or reproduce a
keypress. Compare G on the same profile with unchanged actuation settings.
