# Writing RGB effects in C for HE36

## How the renderer runs

[`rgb_effects.c`](../port/libhmk/rgb_effects.c) computes one LED color at a
time. It gets a read-only effect configuration, a pixel descriptor, and the
frame time in milliseconds. The renderer returns RGB channel values in
`0..HE36_LED_CHANNEL_CAP` (32 in this build). The scheduler applies the
zone's 0–100% brightness afterward. The LED driver applies its existing
output cap and builds the DMA frame.

Each pixel has approximate normalized coordinates `x` and `y` from 0 to
255. The lightbar has five positions along `x`. `index` is its physical
chain position. The keyboard can also pass `held`, the age of a key's
last press, and the latest press origin. An age of `UINT16_MAX` means no
recent event. Every pixel in a zone frame uses the same frame time.

The USB-P2 baseline targets one frame per 25 ms for animations. It advances
one pixel per main-loop call, so Hall scanning and USB service can run
between pixels. Keep pixel work bounded and use unsigned arithmetic for
wrapping phases. Use integer math, fixed-size tables, and short helper
functions. Leave delays, flash, GPIO, USB, and DMA out of the renderer.

## A pulse that travels across the keyboard

1. Add an unused, explicit effect ID to
   [`he36_rgb_effects.h`](../port/libhmk/include/he36_rgb_effects.h).
   Keep existing IDs stable because profiles store them.
2. Add a case in `he36_rgb_effect()`. This example uses the precomputed
   `motion` phase, which already accounts for speed and direction.
   `peak()` gives full intensity at its centre and falls to zero at
   the requested width.

   ```c
   case HE36_RGB_SOFT_CHASE: {
       const unsigned phase = (motion - x + 128u) & 255u;
       light = peak(distance(phase, 128u), 48u);
       break;
   }
   ```

   The renderer multiplies the configured tint by `light` on return.
   Use `y` in place of `x` for vertical travel. Use `pixel->index`
   when the effect should follow the physical wiring order.
3. Allow the new ID for the intended zone in `mode_valid()` in
   [`led_config.c`](../port/libhmk/led_config.c). Add it to
   `rgb-effect-controls.svelte` in hmkconf and expose the parameters it uses.
   A still image effect can skip periodic redraws in `render_task()`.
4. Build with the command in the [Foundation README](README.md#rgb-browser-update-build).
   Use the host renderer test to cover direction, brightness bounds and
   representative pixels and times. Check the ELF memory report for
   `.rgb_effects`. Any out-of-line helper used only by effects can use
   `RGB_CODE`. Read-only tables can use `RGB_DATA` to travel with the
   slow-flash code.

## Settings and browser protocol

Each of five profiles keeps its 36-key base, Fn1 and Fn2 colors,
as well as the base and two Fn palettes for the five lightbar segments.
Unassigned Fn colors inherit the zone's saved base color. Both zones
return to their independent base presets when Fn is released. Switching
to a preset preserves the saved palettes. Preset ID, speed, direction,
tint, and brightness are per profile and zone. Brightness applies to
every layer of its zone. **Apply** updates live settings. **Save to keyboard**
commits the journal for use after power-off.

Speed 1 advances phase at one quarter of the old minimum. Rainbow applies a
moving hue to the eligible keyboard presets while retaining their intensity
pattern. Static uses the chosen tint. The LED encoder still enforces the
32/255 per-channel cap.

The lightbar also offers 1.5, which uses 10 quarter-phase units per update
between speed 1 (3) and speed 2 (16). The wire and saved value is 6.
The keyboard's speed choices and existing saved values keep their meanings.

Each keyboard preset also saves its own optional FX. **Press depth** raises
the pressed key's brightness according to calibrated travel. **Infection aura**
adds half-strength brightness to its immediate neighbors in the same physical
row. **Racing gauge** uses the deepest pressed key to fill F1 through F6 from
green to red, with 256 logical fill levels per segment before conversion to
the existing output cap. Esc keeps its base color. FN palettes take precedence
while held. FX defaults to Off, which skips overlay work and its frame updates.

On normal application HID, command `0x9A` accepts `profile, zone, operation`
followed on a write by `mode, speed, reverse, brightness, r, g, b, rainbow`.
Zone is 0 for keys and 1 for the bar. Operation is 0 to read and 1 to
write. The reply echoes the profile, zone and settings after its status
byte, then includes an availability byte for the installed effect code and
the confirmed rainbow flag.
Keyboard writes may include an FX value after `rainbow`. A zero byte preserves
the setting for compatibility, and bytes 1 through 4 set Off, Press depth,
Infection aura, or Racing gauge. The keyboard reply includes all 24 preset FX
values starting at absolute byte 13, with the Off preset in the last slot.
The existing color commands for both zones use the high nibble of the
profile selector for the layer. These commands exchange settings only.
Effect code comes from the validated application BIN.

## Zuoya donor evidence

The supplied `Zuoya-HE30-FD50-V115-20250707.bin` is 155,056 bytes and
has SHA-256 `535cf2b0d2ff5f6e696da48659bbb249a2d7dd74df243eb5ee69baa2efe368d5`.
REA's firmware scanner requires a Linux Binwalk provider, and its native
loader rejected the raw RISC-V format on this host. Local RISC-V
disassembly and byte inspection used execution alias `0x5000`.

The main dispatcher at `0x14870..0x1491E` tests for IDs 0 through 22,
loads the jump table at `0x1883C`, and branches to distinct render
routines. The default handler clears the key colors. The HE30 web driver's
catalog provides the labels used in hmkconf for that range. Representative
dispatch targets include Spectrum at `0x12108`, Breathing at `0x11FC4`,
Waves at `0x11664`, and Ripples at `0x12378`.

The bar dispatcher at `0x1467A..0x146C8` uses the table at `0x18828`.
The handler at `0x14582` uses nine RGB triplets at `0x1880C`, including
one black step. The HE36's Palette Cycle uses those colors scaled to the LED
cap. The handler at `0x14640` forwards zero RGB values to donor outputs
29 and 30. HE36 renders across five segments. hmkconf offers Custom
colors, Spectrum, Static, Breathing, Waves, Palette Cycle, and Off.

The HE36 presets implement the donor catalog with independent C renderers,
HE36 coordinates, and a 25 ms animation target. Donor timing, palette
variation, and visual parity on physical hardware have not been measured.

## RGB-P1 30 FPS experiment

Build `build-rgb-p1-30fps-smooth` uses `-RgbSmooth30Fps` with the specified USB-P2
options. The new flag defaults off. The disabled build reproduces the
`build-usb-p2-transition-queue` application and its commit byte for byte.
The two LED chains retain the existing PB15 SPI2 DMA1 CH5 and PB5 TIM3 CH2
DMA1 CH3 paths, respectively. Both output caps remain 32/255 per channel.

### Rendering and delivery

The USB-P2 renderer targets 25 ms between frames, restarts its scheduler
from the service time, and independently timestamps the two zones. Its
breathing profile is a squared triangle with 25 ms time quantization. The
factory comparison is limited to the blocking DMA waits described in the
task. No factory source was found in these checkouts. RGB-P1 keeps
incremental foreground rendering and encoding and retains nonblocking DMA.

RGB-P1 advances one shared schedule from its previous deadlines in
33/33/34 ms intervals. At most the latest waiting frame survives an
overrun. An active render can finish its bounded work. The bar has first
preference for an ordinary pair and service rotates under backlog. Both
zones use the same deadline timestamp when they render the same frame.
This timestamp stays fixed across all pixels. Uniform modes calculate color
once per zone. Spatial modes share the time calculation and retain their
per-pixel offsets.

Breathing phase is 16-bit and the raised-cosine table stores 128 Q16 values
in 256 bytes of RGB read-only data. Mirroring provides the descending half
and interpolation uses an exact full-scale midpoint. The continuous time
scale follows the original rates. The nominal durations below are calculated
from 51,200 ms divided by the retained rate.

| Saved speed index | Rate | Breathing period |
| --- | ---: | ---: |
| 1 | 3 | 17.067 s |
| 2 | 16 | 3.200 s |
| 3 | 24 | 2.133 s |
| 4 | 32 | 1.600 s |
| 5 | 44 | 1.164 s |
| 6, bar 1.5 | 10 | 5.120 s |

In ordinary effects the Q16 intensity and profile brightness are multiplied
with 32-bit intermediates before rounding to an output channel. Reactive
overlays retain their original priority and brightness composition. Existing
palette, brightness and speed settings remain compatible. The encoder still
applies the electrical cap and existing build-level scaling. The physical wire
output has 8-bit channels and the 32 cap still limits dynamic range. RGB-P1
uses no temporal dithering.

The driver freezes the next colors at encoding start. Later requests only
update the latest shadow state. Once the line is idle, equality is checked
against the last valid output after the same cap and global scaling used by
the encoder. When the frame matches, it can skip both encoding and DMA.
The application stops the old unconditional 2 s refresh. Power-state changes
still queue the appropriate output, and a DMA failure permits one retry in a
static scene. The software cannot detect an independent strip power loss
unless it coincides with an observable power or transport event.

### Changed implementation

- `port/libhmk/led_config.c` changes `render_task()`, `refresh_zone()`,
  `press_age()`, `he36_led_config_init()` and `he36_led_config_task()`.
  `schedule_frame()` and `begin_render()` implement shared frame selection.
- `port/libhmk/rgb_effects.c` changes the RGB-P1 path in `he36_rgb_effect()`
  and adds `he36_rgb_prepare()` and `he36_rgb_breathing()`. Its header
  supplies the phase context and `he36_rgb_clock_poll()`.
- `bsp/he36/led_strip.c` changes `he36_led_poll()`, `set()`,
  `he36_led_fill()` and `he36_led_set_power()`. Its snapshot helpers handle
  equality, encoding start, completion and error retry. `he36_led_strip.h`
  exposes per-zone diagnostics and the output-cap helper shared by the
  existing `limit()` in `led_encode.c`.
- `port/libhmk/analog.c` removes normal periodic LED refresh for RGB-P1
  only. `CMakeLists.txt` and `tools/build.ps1` select the experiment.
  `tools/test.ps1`, `tests/test_rgb_effects.c` and
  `tests/test_led_transport.c` exercise the enabled and legacy paths.

### Verification and hardware gate

The 60-second host clock simulation emitted exactly 1,800 scheduled frames
across timer wrap. Tests also cover missed deadlines without catch-up
transmissions, common lightbar/key phase, every breathing speed, all 65,536
phase inputs, minimum and maximum, monotonicity, profile/layer updates,
calibration overlay, settings compatibility, transport recovery and the
existing SPI/PWM encoding tests. The mocked driver completed the first
snapshot despite a new frame request on every poll, left active DMA data
intact, and skipped repeat output after completion. Both USB-P1/P2 suites
and the full firmware host suite passed.

RGB-P1 is 86,220 B (+3,584 B) with 23,932 B static SRAM (+296 B).
The static SRAM region has 644 B free, and the dedicated stack bounds are
unchanged at `0x20006000`0x20007E00`. The RGB section occupies 3,840 of
4,096 bytes, with its existing fast-flash load copy and slow-flash run
address. The BIN SHA-256 is
`d9a587971be3863ffbea7fee6dd1fca75a4938b45032b753521b77180814f1be`.
All file-backed application ELF segments and initialized-data loads fit
their original partition. The commit matches application length and CRC.
The reset stub, Foundation recovery, and scanbench binaries are byte-identical
to USB-P2. Eighteen frozen objects match after discarding debug and
unneeded symbols, including the USB controller, HID transport, descriptors,
clock, ADC driver, settings writer, and RGB installer. Disassembly shows
direct stack frames of 64 B for the LED poll, 176 B for the RGB configuration
task, and 80 B for the effect renderer. On-device stack watermark is pending.

The `g_he36_rgb_frames[0]` key and `[1]` bar records distinguish scheduled
deadlines, finished renders, changed output, unchanged skips and DMA
starts/completions. They include errors, missed deadlines and discarded
work, encoding restarts, maximum render wall time in SysTick ticks,
maximum encoding wall time in microseconds, and peak and latest transfer
intervals. `completed_millifps` is the rate from the last successful
completion interval. Use differences in completion and schedule counts
over a common time window for sustained rates, especially when colors
repeat. Render and encoding wall times include foreground service gaps.

Physical completed FPS, CPU cost, electrical, thermal and scan-throughput
deltas remain unmeasured. Use the application-only Foundation path to
compare the candidate with USB-P2. With static, breathing and spatial
effects verify both chains, no flicker, profile/layer changes, calibration
overlay, power gating and recovery. Compare processed and acquired scan
rates using the 2% limit, and repeat USB-P2 input and enumeration checks.
Record supply voltage, USB current, regulator/MCU temperature where accessible,
and raw Hall noise/drift with RGB off, red, green, blue, white, breathing
and rainbow before increasing either brightness cap. RGB-P2 remains gated
on that qualification.

### Temporary brightness range experiment

Build `build-rgb-p2-brightness-experiment` adds `-RgbBrightnessExperiment`.
The updated hmkconf **Lighting** tab detects the firmware capability and
shows independent peak selectors for the keyboard and lightbar. The choices
are 32, 64, 128 and 256. The 256 label represents the 255 maximum on the
8-bit wire. Both settings return to 32 on keyboard restart. Settings saves
continue to use the original 0`32 palette and do not persist the test limits.

At final output, each chain keeps its baseline full-white duty sum
(keys 3,456, bar 480). A Q16 multiplier scales the zone proportionally
when the chosen gain would exceed that sum. A sparse channel can reach
the selected peak. Full-zone white still averages 32 per channel. The
duty bound is a numerical constraint and has not been qualified as a
current or temperature limit. The 30 FPS scheduler, USB transport and
application-only Foundation update remain in use.

Firmware advertises `he36RgbBrightnessExperiment` and exposes `0xA6`.
Commands contain version 1, operation 0/1 (read/set), zone 0/1 (keys/bar)
and cap index 0`3. Both selected indices are returned with the status.
The feature is application-only and defaults off in other builds.


### Saved brightness limits and read-only diagnostics

The `build-rgb-persistent-diagnostics` revision lets **Save to keyboard**
commit the two selected caps alongside normal settings. It uses the existing
zero-filled palette alignment byte. The journal size, ADC tuning offsets,
flash regions and stored color range remain the same. Older records with the
untagged byte start both zones at 32. Selecting a limit before saving applies
it immediately to the current session.

**Settings ` Diagnostics ` Refresh diagnostics** reads the existing ADC
telemetry at application command `0xA0` and new read-only snapshots at `0xA7`.
The new command uses version 1 and page 0 for USB keyboard queue and
transport counters, page 1 for keyboard RGB and page 2 for lightbar RGB.
The reply starts with command, version, page and status, followed by
15 little-endian 32-bit words. ADC scan rates use wrap-safe differences
between two hardware-clock snapshots. Counts and maxima are measured since boot.

## Bounded transport recovery and 60 FPS lightbar

The comparison baseline is `build-usb-remote-wake`. A missing DMA
completion or error kept the affected zone in `LED_DMA` indefinitely.
A stuck SPI busy bit kept the key zone in `LED_SPI_DRAIN` indefinitely.
Both states denied the RGB clock-safety check shared by the settings and
calibration page writers. Host fault injection reproduced the block in the
baseline with the mock clock advanced one second.

### Transport timing and recovery

| Phase | Nominal wire time | Deadline |
| --- | ---: | ---: |
| Keys DMA | 1,707 ?s for 480 bytes at 2.25 MHz | 5,000 ?s |
| Bar DMA | 153 ?s for 122 slots at 1.25 ?s | 1,000 ?s |
| Key SPI drain | A few byte clocks at 3.56 ?s each | 250 ?s |

The deadlines leave margin for foreground polling. The DMA age begins at
arming, and the drain age begins at observed DMA completion. The poll
processes available error and completion flags before timing out. Measured
maxima are time **to the observing poll**, including foreground delay.

On a fault, the driver disables the affected request source and clears that
DMA channel's enable bit. It verifies disable by readback before releasing
the waveform buffer and clears only the channel's flags. It writes the
GPIO output latch low before switching PB15 or PB5 to push-pull GPIO.
The key path disables and resets SPI2 alone. The bar path disables TIM3
counting and output, loads zero into both the compare preload and active
compare through an update, and resets TIM3 alone. The APB1 reset bits are
SPI2 bit 14 and TIM3 bit 1. [WCH CH32F/V20x/V30x/V31x reference manual ??3.4.5 and 11.4](https://atta.szlcsc.com/upload/public/pdf/source/20250114/3020F1FD898AACEC1298F6176560F8E0.pdf#page=50).

The driver verifies GPIO mode and request/timer stop. After a verified
stop it invalidates the frozen output, holds the data pin low for at least
320 ?s and encodes the newest pending scene. The first retry can launch
after the latch interval. Subsequent faults impose a 100 ms cooldown.
New frame requests coalesce during cooldown. Reinitialization and AF
handover occur just before launch, after the quiet period, so ordinary
foreground and flash work can continue during the cooldown. A completed
recovery frame clears the retry state. If hardware ownership or a safe
stop cannot be verified, the driver enters a separate quiescence state,
rechecks at 100 ms intervals and keeps the affected waveform buffer and
flash clock changes blocked. The other chain continues independently.

The shared settings/calibration safety check still requires neither DMA
channel to be enabled and neither zone to be emitting a clock-sensitive
waveform. The 100 ms cooldown leaves a flash opportunity between repeated
failures once the hardware is quiescent. The USB suspend gate and the
existing remote-wake flash deferral still apply. An interrupted bright
frame is replaced by the current effective scene, including black if
USB has suspended.

### Animation cadence

`build-rgb-transport-recovery-60fps` schedules the lightbar at 60 FPS
and key animations at 30 FPS. Both zones skip identical outputs, so DMA
completion rates vary by effect. The operator reported a scan-rate drop
from over 9,000 Hz to approximately 7,700 Hz with the 120 FPS experiment.
The 120 FPS scheduler option and build were retired. The updated 60 FPS
build still requires an on-device throughput check.

### Diagnostics and files

Command `0xA7` keeps version 1, all previous fields and existing pages
0?2. Read page 3 for keys or page 4 for the bar using the existing request
and response header. The 15 little-endian words are:

- Words 0?3 count DMA timeouts, DMA transfer errors, SPI drain timeouts,
  and peripheral restart attempts.
- Words 4?8 count recovered frames, failed peripheral initialization,
  unverified quiescence, pending requests coalesced in cooldown or
  quiescence, and faults entering the slower retry path.
- Words 9?10 contain maximum observed DMA and SPI-drain times in ?s.
- Word 11 reports state (0 idle, 1 encoding, 2 DMA, 3 SPI drain, 4 latch,
  5 cooldown, 6 quiescence). Word 12 is 1 while GPIO isolation is active.
  Words 13?14 are reserved zero. Aborted frames never advance completion.

Files changed are `CMakeLists.txt`, `tools/build.ps1`, `tools/test.ps1`,
`bsp/he36/led_strip.c`, `bsp/he36/include/he36_led_strip.h`,
`platform/ch32v305/include/he36_regs.h`, `port/libhmk/led_config.c`,
`port/libhmk/include/he36_rgb_effects.h`, `external/libhmk.patch`
(the pinned libhmk `src/commands.c` handler), `tests/test_led_transport.c`,
`tests/test_rgb_effects.c` and this document.

### Validation and artifacts

The host suite passed 68 Python tests, 244,486 core C checks and the
existing scanner, USB, RGB, calibration, recovery and flash suites.
New host checks cover missing completions, exact and late completion
boundaries, timer rollover, stuck SPI, DMA transfer errors, scoped flag
clears and channel ownership, latch intervals, retry and suspend behavior,
both flash-writer gates and the 30/60 FPS scheduling cases. The host
renderer completed 60 lightbar and 30 keyboard frames in a simulated second. No hardware fault injector is built into the firmware.

The 60 FPS application is 95,204 bytes, up from 93,700.
Static SRAM is 24,260 bytes, up from 24,156, leaving 316 bytes below
the 7,680-byte reserved stack. The
ELF load ranges, application commit and ADC DMA/USBHS/TIM6 vectors were
checked. Recovery, reset-stub and scanbench binaries and USB descriptor
arrays match the baseline. All files below are in the build's
`artifacts` subdirectory.

| Artifact | 60 FPS build SHA-256 |
| --- | --- |
| he36_hmk.bin | `56af08acf87068f8cd40c3c1d3722591e36e52e1d01d8d36e00f478c3ffabc53` |
| he36_app_commit.bin | `0c1a4728dd86cc755eea6e6af5ccc505a2530cb07a789c15c052bb32d70a3dc3` |
| he36_hmk.elf | `095df5fa7c2e71fd58bb62d4d776384823a23888390ac4e08d33c647c67b0bfb` |
| he36_hmk.map | `ee533d75f6a2deadcbc9f20a8c483b61cebfa0a8324205358cf15515760fbd03` |
| he36_foundation.hex | `7ad0643318b8fa785d1b15d8f0252ca77bfa2b9a88608348dffaa2ca8197ae04` |
| he36_recovery.bin | `d97e245da6f3020e3de6b5a3abb02a9855eb542985719b9d1122764eca34377a` |
| he36_reset_stub.bin | `6ce2de1e7e7c238901ae1afb284db964cf2fa5cf37824bc96d7d1762aed356db` |
| he36_scanbench.bin | `6ea431e053b907810943850f27c92201586f71d8871e9f3e8b89850482e1780b` |

Install through [Foundation application-only USB recovery](README.md#usb-updates-after-commissioning)
and retain the existing `build-usb-remote-wake` image for rollback.
Start with constant and animated RGB on the same profile. Compare
scheduled, rendered and completed rates and the ADC queue/throughput
counters against the baseline. Test Caps Lock, inactivity, suspend, key
wake and host-initiated resume. Check both settings and calibration saves
during animation and with controlled transport faults. On a scope, check
recovery pin-low intervals and the first good frame on each zone. Confirm
the unaffected zone continues to run and investigate any increase in ADC
overflows, snapshot drops or foreground service gaps. Physical behavior
and active performance remain unverified. No firmware was flashed.
