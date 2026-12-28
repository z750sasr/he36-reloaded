# Progress

## 1.0.4 - Local fixed actuation trial

Based on 1.0.3 with the same early bank selection and 8 us minimum settle.
The synthetic G test in tests/test_input_ownership.c failed on the old
matrix and passed with the new release rule. It exercises filtered travel
128 to 127 and back, release at 126, an immediate new press and return to
rest. Actual G chatter, scan rate and gameplay remain untested on hardware.

## 1.0.3 - Local bedside lamp candidate

Based on the 1.0.2 early-bank build. The saved lamp option keeps effects
available on 5 V alone. The existing inactivity policy controls which
zones go dark. The lightbar repeats its black frame once after 20 ms.
The reported blue glow, current draw, physical timing and late USB
connection still require hardware checks. See [USB notes](USB.md#bedside-lamp).

## 1.0.2 - Early-bank settling trial

Retain one-shot macros and seven profiles. For the reported G double inputs,
test a longer settling interval on all three banks without changing thresholds,
Rapid Trigger, sample code, or stored tuning. Host coverage includes the
standard, early and longer early IRQ modes, invalid requests, restart and
settings pause. Physical G behavior, scan rate and ADC noise remain unverified.

## Unified HE36 releases

Imported the configurator history and seven-profile working tree under
`web/`. The [release command](../README.md#build-and-publish-firmware)
builds the standard one-shot preset from pinned dependencies. The initial
numbered rebuild matched the 94,032-byte tested application except for
seven bytes of version and Git metadata. Reset stub, recovery and scanbench
matched byte for byte. This comparison involved no device operations.

## One-shot playback and separate ADC experiment

Both seven-profile candidates passed the Foundation simulator and 84 ELF
checks each. The application is 94,032 bytes with standard acquisition and
94,336 bytes with early bank selection. Each uses 20,836 bytes of static RAM.
The host suite covers partial and invalid macros, output ownership, timer wrap,
concurrent advanced-key types, 4,000 timer guard cases, DMA fault recovery and
all 96 interrupted migration operations. Foundation verified the standard, experimental and restored standard
application transfers on the same HE36. The final reboot returned to Profile 7
with calibration generation 22. No settings command was used to save or change
the configuration. The early switch remains disabled. See SENSORS.md for the
paired noise measurements and the startup queue losses. Physical macro
playback was not exercised by this read-only sampling test.

## Seven-profile candidate 0x0109 - offline validation

The Foundation RGB build accepts four- and five-profile settings, expands the
lighting layout, and exposes seven profiles to hmkconf. Host tests simulate
each of 96 interrupted operations on the first migrated save and invalid
records with both bad and valid checksums. Input tests include held keys,
profile cycling, macro cancellation and retry after draft exhaustion.
The Foundation transfer simulator accepted the 93,920-byte application.
No device operation was performed. Physical USB, calibration, RGB, flash
persistence, power-loss recovery and sustained input performance are pending.

## ADC timing test candidate — offline implementation

Built `build-adc-testing/artifacts/he36_hmk.bin` from the profile-maintenance Foundation/RGB configuration with experimental ADC sample-code (0–7) and settle-window (1–500 µs) controls. Settings are staged until explicit Save; a manual restart is required to apply them. The configurator also exposes a pause that stops only live per-key ADC snapshots, not firmware sensing or typing. Journal migration preserves the prior palette prefix and upgrades older layouts with a zero-initialized, aligned timing record.

Verification: 62 Python tests, 244,103 C checks, Foundation recovery tests, RGB/settings/suppression/profile-cycle tests and 59 flash-controller checks passed. The firmware ELF/layout validator passed; image size 54,320 bytes, end address `0x0800D530`, below the reserved `0x0801E000` window. hmkconf Svelte/TypeScript check (0 errors/warnings), production build and changed-file Prettier check passed. This candidate has not been installed or measured on hardware; ADC limits and timing behavior remain unqualified. See [FLASHING.md](FLASHING.md#adc-timing-test-candidate-offline-only) for its path and checksum. The hmkconf changes remain local/unpushed because the intended GitHub remote has not been confirmed.

## Windows process profile switcher — offline implementation

Added `tools/profile-switcher`, a small Windows Python utility that checks process names every five seconds, activates the mapped HE36 profile, and returns to its configured default when no rule matches. Rules are ordered for deterministic handling of multiple running applications. The utility opens the raw HID handle only for each check and releases it immediately so the configurator can use the interface between polls. It changes the active profile in RAM and never issues the onboard Save command.

The utility uses HMK command `0x08` to read the current profile and HE36 command `0x9D` to select one. Command `0x9D` is now available in the HE36 libhmk build without requiring RGB effects; the pinned `external/libhmk.patch` carries that change. Build metadata for the current `build-keyboard-priority` configuration reports four profiles. The newly built local artifact contains the command, but the physical keyboard has not been updated or tested. Installation of a compatible image remains subject to the exact-action device authorization rule above.

Fourteen utility tests use fake HID responses and offline config fixtures. These cover config validation, rule priority, report framing, device ambiguity, rejection handling, and avoiding unnecessary or persistent writes. They do not prove Windows HID behavior on the keyboard.

> **This file includes historical deployment notes and programmer output.** It
> is not authorization for hardware work. All deployment sequences, scripts,
> measurements, and operator reports below are historical records only; do not
> treat them as procedures, current device state, or acceptance evidence. Current
> hardware work requires exact-action authorization in this session and a
> reviewed plan under [`FLASHING.md`](FLASHING.md) and [`RECOVERY.md`](RECOVERY.md).

## Settings journal candidate

The new `build-layer-rgb/artifacts/he36_hmk.bin` candidate adds per-profile
Fn1/Fn2 key colors, four relative mouse bindings, adjustable mouse speed, and
full scan-rate telemetry. It retains the older base colors and packed profile
storage when loading a legacy journal. hmkconf shows physical ADC polarity
in Calibration. The pinned programmer reported sector erase and matching
readback for this image. Cold boot and device features still need testing.

The separate fast-scan and polling candidate builds with
`tools/build.ps1 -PersistentSettings -FastScan -BuildDir build-fast-polling`.
Its nominal rate is about 4.6 kHz. Confirm at least 4 kHz, stable live ADC
readings, and host USB polling on the board before qualifying it.

The opt-in libhmk build saves all four profiles, global options and per-profile
RGB to the slow-flash A/B journal and loads the newest valid snapshot before
initializing USB. The updated hmkconf configurator exposes Save to keyboard.
Its key editors use the HE30 row geometry with HE36 sensor indices. The host tests exercise
blank boot, save and reload, a failed page at each step, corruption fallback,
and cancellation during an edit.

The pinned programmer reported successful sector erase and matching readback
for the 42,140-byte persistent candidate listed in [FLASHING.md](FLASHING.md).
After USB replug, the operator reported that the keyboard registered and typed.
The same session verified a live hmkconf connection and lighting readback.
Save on physical hardware, input during Save, retention after full power loss,
and XInput operation remain open.

On 2026-11-26 Windows reported a High Speed keyboard pipe at 125 µs on the
attached HE36R-0001. The Inspector screenshot lacks a distinct 8 kHz peak
at its 16 kHz binning rate. Successful transfer cadence and the fast-scan
rate are still unmeasured. See [USB.md](USB.md#8-khz-keyboard-timing-investigation).

The operator's 32 kHz re-bin also lacks a clear 8 kHz peak. The
`build-keyboard-priority` candidate passed offline validation with 60 Python
tests, 243,978 C checks and 59 flash-controller checks. The operator
reported that the scatter persisted after flashing it. A Windows ETW
capture confirmed HE36 transfers but did not establish bus timing. A subsequent
local rebuild added the runtime profile-selection command; its new hash and
bounds are recorded in [FLASHING.md](FLASHING.md#images-and-erase-bounds). The
rebuild has not been installed on the keyboard.

## libhmk HID non-blocking recovery — programmer write accepted; hardware acceptance pending

The `he36_hmk` HID sender no longer waits in a loop for an endpoint while the
board's USBHS controller is serviced by the main loop. It attempts a report
only when TinyUSB marks the endpoint ready, advances its sent-state snapshot
only when TinyUSB accepts the report, and retries changed/current state on each
`layout_task()` pass. The libhmk board starts the independent watchdog during
board initialization and feeds it from `analog_task()`; if this loop stops
servicing analog, the watchdog is intended to restart the image. This removes
the identified software busy-wait/service-starvation path, but does not prove it
caused the reported key-spam freeze or address the separate cold-start issue.

Clean build: `tools/build.ps1 -Clean -BuildDir build-keyspam-fix`; all ELF
validators passed, including 72 checks for `he36_hmk`. `tools/test.ps1` passed
34 Python tests and 196,398 C checks. New `tests/test_hid_nonblocking.py`
regression guards cover the non-blocking sender, retry-on-loop behavior,
acceptance-based snapshot updates, and watchdog hooks. The resulting UART-OFF
`he36_hmk` binary is 38,308 bytes, SHA-256
`4c48ad2cb673a95da010b6fba151f49d110ecf8fedd500a8e63864059cdf1228`.
After explicit user authorization, `tools/flash.ps1 -Image
build-keyspam-fix/artifacts/he36_hmk.bin` reported `HE36_WRITE rc=0`,
`HE36_RUN rc=0`, and accepted the start request. These are programmer results,
not independent proof the image booted. Cold power-on, USB enumeration, rapid
key input/release behavior, watchdog reset behavior, and lighting remain to be
confirmed by the operator. Settings remain RAM-backed; no flash persistence was
enabled.

## Historical recovery and safer lightbar candidate — deployment evidence only

Historical note: the prior candidate was reported to leave the keyboard
nonfunctional. A hash-verified backup (`backup/he36_kbd-flashed-lighting-fix.bin`,
SHA-256 `e1c93b3d5b90c8933d4ed4f7826ce07b1f801ef608895072e97d9e563e5ce510`)
was previously sent through the then-active restore wrapper and programmer
write/start was reported successful. This is not a current recovery procedure;
`tools/restore_kbd.ps1` is now disabled, and independent cold-boot verification
of that historical backup was not recorded.

Revised transport keeps key LEDs on the prior SPI2/PB15 path (DMA1 ch5) and
uses TIM3_CH2/PB5 PWM/DMA (DMA1 ch3) only for the five-pixel bar. This avoids
the unverified TIM1 complementary-output path from the previous candidate.
This is a conservative rollback of the key transport, not a proven diagnosis
of the prior failure. It retains the `AFIO_PCFR1` offset correction. The clean
build passed ELF validation; the host suite passed 30 Python tests and 196,398
C checks. The normal candidate was flashed; programmer reported `write ok` and
`run start accepted`. Neither this nor the earlier restore verifies a cold
boot, USB enumeration, key input or visible lightbar behavior.

Flashed image: `build-rgb-recovery/artifacts/he36_hmk.bin`, 37,756 bytes,
SHA-256 `a275d674551d3b56cb701553146a39d14130886a9d27f636c6526c17663efb01`.

Found and fixed a definite register-layout defect: `he36_afio_regs_t.PCFR1`
was at 0x00 (ECR), but SDK/RM specify 0x04. Offset assertions now guard PCFR1,
PCFR2 and timer compares. Earlier SPI1 remap failures cannot be used as proof
that a correctly configured SPI1 route fails. Physical cause of color cycling
still needs acceptance; memory corruption has not been measured on-chip.

Bar timings at 144 MHz: PSC0, ARR179, zero 45 ticks (312.5/937.5 ns), one
115 (798.6/451.4 ns), nominal 800 kbit/s. Keys retain the old SPI2 four-symbol
format at 2.25 MHz; datasheet timing compliance for fitted LEDs is unknown.
Primary manufacturer PDF revisions/pages and candidate timing tables are in
TESTING. Actual LED model, oscillator/waveform frequency and logic voltage
remain unknown.

DMA1 ch1 remains ADC HIGH priority; LED DMA ch3/ch5 are LOW. Waveform SRAM is
602 B plus 123 B shadow colors; the bar uses two zero-duty tail slots and a
nonblocking >=320 us reset. Encoding is one pixel per poll, active buffers
cannot be overwritten. Config/suspend blanking and conservative channel caps
are active; current estimates are not measurements. Compile-only UART variant
must not be flashed as an RGB test.

The final clean build produced a structurally validated `he36_hmk` image with
37,704 B fast flash use, 13,440 B static SRAM and 11,136 B stack headroom. The
normal UART-OFF image was flashed as authorized. Optional-UART and diagnostic
images were not flashed. Flash/start result is not boot evidence. Physical
confirmation of USB/input, stable colors, current, voltage and concurrent
USB/scanning performance is still required.


## Phase 5 application exit — complete

The Phase 5 exit criterion in `docs/ROADMAP.md` is “the keyboard types.” The
operator-confirmed `he36_hmk` candidate types; all 36 keys map correctly and
register, and operation continued through multiple unplug/replug cycles. This is
the hardware acceptance evidence for Phase 5. The exact cycle count and whether
all image/configuration behaviors were exercised are not recorded.

The application layer uses the four unmodified libhmk hardware interfaces, an
SRAM-only settings store, and generated keymap/configurator headers. The
keymap-to-HID generator and linked keyboard/NKRO, generic HID and raw-HID
descriptors are checked offline. A new regression test decompresses the emitted
configurator metadata and verifies its four profiles, four layers, 36 keys, 32
advanced-key slots, and the default keymaps against the sensor-map table.

Verification in this work session: after the metadata regression was added, the
normal and optional diagnostic-UART builds both compiled all images, passed ELF
validation, and each ran the offline host suite: 27 Python tests plus 182,169 C
checks. `python tools/gen_he36_libhmk.py --check` also passed. No firmware build
was flashed; no reset, debugger access, or device write was performed. Phase 5 completion does not
imply Phase 3 sensor acceptance (actuation, repeatability, drift, rollover or
scan time), Phase 6 lightbar diagnosis, or Phase 7 persistence.

## Earlier Phase 5 deployment check — prior libhmk image (superseded by latest candidate)

The current HSI-default `he36_hmk` build passed all six image validations,
11 Python tests and 182,166 C checks. `he36_hmk.bin` is 33,948 bytes with
SHA-256 `1fe28e5449fb928bc0eea1277335480c6dc7e4f307f0f766f0f1c92e2e0a3081`;
the known-good recovery image `he36_kbd.bin` is 21,956 bytes with SHA-256
`e1c93b3d5b90c8933d4ed4f7826ce07b1f801ef608895072e97d9e563e5ce510`, matching
the preserved backup.

After a live baseline through the vendor HID interface (36 keys, 3 banks,
1,450,993 scans, zero ADC errors), the user-authorized write of `he36_hmk.bin`
reported `HE36_WRITE rc=0` and an accepted `resume`. This is write evidence,
not proof that the image booted. Afterwards Windows reported
`USB\\VID_0000&PID_0002` as `Unknown USB Device (Device Descriptor Request
Failed)`; the HE36 diagnostic and keyboard interfaces were absent. That state
persisted through an 8-sample, 40-second host observation, and `keycheck.py`
plus the input-report monitor found no HE36 HID interface.

The operator then physically unplugged and reconnected the keyboard. Windows
subsequently enumerated `USB\\VID_1209&PID_0001` as a healthy composite device,
with an `OK` HID keyboard node (`MI_00`) and all other reported interfaces `OK`;
this verifies USB enumeration after a cold power cycle. The HE36 vendor
diagnostic query (`keycheck.py status`) did not receive a response from any
interface. The input-report monitor failed to open the keyboard path (Windows
error 6; zero reports), and a Raw Input listener confirmed the HE36 keyboard
collection is registered but captured no identifiable HE36 key events during
its observation window. An earlier Raw Input sample saw Tab events only from
an unknown source and is not attributed to the keyboard. Because physical key
presses during those passive observation windows were not confirmed, the lack
of captured events is inconclusive, not evidence that the firmware cannot type.
The operator subsequently confirmed that typing works after the power cycle.
This is operator-observed typing evidence for the deployed image. Per-key
coverage, mapping/rollover, and diagnostic scan counters were not captured in
this session and remain open. No debugger reset/read or recovery-image write was
made. If the experimental image needs rollback, restoring the hash-verified
`he36_kbd` backup requires its own explicit flash authorization.

## Latest `he36_hmk` candidate — operator verification update

The latest `build-candidate/artifacts/he36_hmk.bin` (36,120 bytes, SHA-256
`7750c1720ab7eb6874b97ee1feeef0d8b265782d11da9d5067a40af1fbb88802`) was
flashed after explicit authorization in this session. The operator reports that
all 36 physical keys map correctly, all 36 keys are registered, and keyboard
input is registered by the host. The operator also reports that the keyboard
continues working after multiple unplug/replug cycles. This is direct operator
verification of key mapping/input and repeated plug-cycle operation for this
candidate; exact cycle count, diagnostic counters, and whether each cycle kept
the board powered were not recorded.

Actuation-threshold measurement is still open: the operator has not yet
measured actuation behavior. The current libhmk build sets
`DEFAULT_ACTUATION_POINT` to 89 on its normalized 0–255 distance scale. Added
`tools/hmk_analog.py`, a Windows raw-HID reader for read-only
`COMMAND_ANALOG_INFO` snapshots, single-key watch, and guided rest/held-press
captures; it reports per-press ADC movement and distance plus repeatability
spread across multiple press/release cycles. Ten offline tests cover
request/response packing, page boundaries and measurement summaries. One live snapshot was subsequently read successfully from the currently
enumerated keyboard over `MI_02`: all 36 replies decoded, ADC values ranged
1196–1359, and normalized distances were 0–3 in that single uncontrolled
snapshot. This confirms the host transport end to end for one read session; it
does not establish a controlled rest baseline, key actuation, repeatability, or
threshold acceptance. Settings remain RAM-backed; persistence across power
cycles is not implemented or verified.

## `he36_hmk` 0.2.0 — solid red lightbar (flashed; visual check pending)

The project minor version is now 0.2.0. The libhmk board port initializes the
PB5 software-GPIO lightbar path, fills its five pixels solid red, and sends a
red keepalive frame every two seconds from the existing analog task. The key
strip remains at its dim neutral idle color. This reuses the GPIO sender that
was operator-observed lighting the bar on the custom keyboard image; the
`he36_hmk` version has only been built and statically validated so far.

`build-lightbar/artifacts/he36_hmk.bin` is 36,432 bytes, SHA-256
`8a4a4ca3ad6889c47af64b5ecb60bdedabf47b16e36c3d1edf93a0ed1ff2c5ad`. The
isolated 0.2.0 build passed all six image validations, 16 Python tests, and
182,169 C checks at that time; the current suite has 26 Python tests after the
later host-side analog utility work. After explicit operator authorization, `tools/flash.ps1`
reported `HE36_WRITE rc=0`, `HE36_RESET rc=0`, `HE36_PC rc=0`, and
`HE36_RUN rc=0`. The operator now reports that the currently running keyboard's
lightbar cycles colors instead of remaining solid red. Static source review of
this image shows a constant red bar buffer, first transmitted in `board_init()`
and re-sent unchanged every two seconds from `analog_task()`; no color-cycling
effect or changing color command is present in this image's bar path. This source
intent conflicts with the observed result. The exact emitted waveform, LED part,
color order, and physical data-line behavior have not been measured, so the cause
is not yet determined.

## Phase 5 offline gates: validate libhmk HID descriptors and keymap wiring

`tools/gen_he36_libhmk.py` now checks that all 36 sensor-table legends map to
their stated HID usages, that names/usages are unique, and that generated
keymap/configurator headers are current (`--check` is read-only). Four Python
regression tests cover the valid table, mismatched mappings, duplicate usages,
and generated-header freshness. Both clean default and diagnostic-UART builds
pass all six image validations; their build-time test runs passed 15 Python tests
and 182,166 C checks. A further stale-file regression test was then added, and
the final standalone suite at that time passed 16 Python tests plus 182,169 C
checks; the current Python count is 26. These
checks remain offline evidence and do not measure key travel or per-key
actuation.

Source analysis found that the ELF validator only recognised the custom
`he36_kbd` report descriptors. For `he36_hmk`, it incorrectly reported that the
image carried no USB descriptors even though the linked application contains
keyboard/NKRO, generic HID, and raw-HID descriptors. The validator now reads and
checks those exact linked bytes: keyboard report size and LED output, generic
report IDs and layouts, raw-HID input/output size and usage page, collection
balance, and descriptor parsing. Python regression tests cover valid layouts,
malformed/truncated descriptors, missing descriptors, and report-size changes.
The project test script now discovers the full Python host suite.

Historical verification before the generator change: default and diagnostic-UART
firmware builds and ELF validation passed; the actual `he36_hmk` descriptor set
passed the new checks. At that point, Python host tests: 11 pass (later 15 after
generator regression tests); C host suite: 182,166 checks, 0 failures. A build-
warning pass also corrected the persistence probe payload's declared length and
its `main` return type. Hardware observations for that earlier image are recorded
in the historical deployment note above; latest-candidate operator results are
recorded separately.

## Phase 5 USB recovery integration — built and operator-checked

The tested USB recovery watcher/session is now included in `he36_hmk`. Its
service runs from libhmk's `analog_task()` hook, and the sensor adapter publishes
only completed banks. Source review of TinyUSB 0.20 found that its WCH USBHS DCD
hard-codes bus-reset, setup, and transfer events to RHPORT0. The libhmk image's
TinyUSB root-port selection and recovery caller therefore use RHPORT0, with a
compile-time assertion in `platform/ch32v305/usb_hs.c` to catch mismatches. The
libhmk `BOARD_USB_FS` selector is also defined for port 0 while `BOARD_USB_HS`
retains the high-speed descriptor and clock configuration.

Offline verification at the time: the candidate build passed all six image
validations, 16 Python tests, and 182,169 C checks. The current suite has 26
Python tests; `python tools/gen_he36_libhmk.py --check` reports generated
headers current. The
candidate was subsequently flashed and operator-checked as described above.
The offline checks do not establish diagnostic scan counters, actuation
thresholds, rollover behavior, or persistence. Any further hardware action
requires separate authorization.

## Persistence: erased-pattern correction; store host simulation; hardware unqualified

Historical review and current host-only follow-up (no hardware touched).

2026-11-25, later in the same day. Lighting is closed: the operator confirmed the
five-LED bar lights bright white with no visible flicker, and `he36_kbd` on the
board is unchanged at 21,956 bytes, SHA-256
`e1c93b3d5b90c8933d4ed4f7826ce07b1f801ef608895072e97d9e563e5ce510`. The same
bytes are preserved as `backup/he36_kbd-flashed-lighting-fix.bin` before anything
else was built, so the image on the keyboard can be restored exactly.

No hardware was accessed in this session: no flash, no debugger session, no
power cycle. Everything below is source review, code, tests and documents.

**The vendor sources settle what `0xE339E339` means.** Reading WCH's own flash
example and driver (`EVT/EXAM/FLASH/FLASH_Program/User/main.c`,
`Peripheral/src/ch32v30x_flash.c`, `Peripheral/inc/ch32v30x.h` in the dependency
tree) shows that pattern is the *documented erased state*: the example comment
gives it for word, half-word and byte, and `FLASH_BlankCheck()` blanks a word by
comparing against `0xE339E339`. The earlier reading - "erase reports success but
the sector still reads the pattern, so erase did nothing" - is therefore
withdrawn, and `docs/MEMORY_MAP.md` now says so.

**Two source defects were identified and corrected.** The blank-byte rule has a
pure host test; the store's production record logic now also runs on a fake NOR
backend. A reader CRC finalization mismatch and empty-payload read handling were
corrected during hostification. These fixes/tests do not qualify controller or
hardware persistence behavior.

* `he36_flash_blank()` accepted only `0xFF`, so it could never pass on this part
  and `he36_store_erase()` always failed. The rule is now a pure predicate,
  `he36_flash_blank_byte()` in `he36_flash.h`, accepting the die's pattern (and
  `0xFF`, for a part that behaves the usual way), tested in
  `tests/test_flash_blank.c`.
* `he36_flash_program()` skipped every half-word equal to `0xFFFF` as "already
  erased". On this die that skips payload bytes of `0xFF`, leaves them
  unprogrammed, and makes the following verify fail. It now compares against the
  array and skips only a half-word that already holds the intended value.

A third item was not a defect but a bad measurement: the old probe erased
`0x08010000` and `0x08010100`, which `range_ok()` refuses because they are below
the settings window, so both results were -1 refusals and neither was hardware
evidence.

**The legacy probe described below was later withdrawn and quarantined.** Its
claimed 144/72 MHz tests, sector operations, and record save were source
intentions only; no hardware probe run or retention measurement occurred. The
4,132-byte artifact hash `b65aebcc74307849486eb22faf11fa7895c51ab9d02d4a564ac8c089ecd18d0d`
is retained as an identified legacy image and must not be flashed. The current
`src/app/main_flashprobe.c` is inert, `tools/peek.py` performs no live reads, and
new probe ELFs fail validation if known flash/store writers are linked.
`tools/flash.ps1` refuses probe-named images and both audited legacy hashes and
requires an exact expected SHA-256; these are integrity guards, not operator
authorization. `tools/restore_kbd.ps1` is disabled; `docs/RECOVERY.md` now
contains no executable recovery recipe.

The host store tests exercise production `store.c` on a simulated NOR backend;
the separate fake-register suite now exercises production `flash.c` control
flow. Neither validates CH32V305 register semantics/timing, physical erase or
program behavior, power-loss safety, retention, or anything about typing. The
experimental record format still lacks metadata integrity and an explicit
commit marker. Settings remain RAM-backed. Build success, ELF validation, host
tests, programmer output, USB enumeration and visible LED behavior are distinct
evidence and must not be conflated.

## Acceptance update - all-key travel measured, typing path exercised

2026-11-25. Through the vendor channel (D-043), with the keyboard running: 35 of
36 keys were pressed once and every one moved 1172-1349 ADC counts (F6 was out
of reach in the operator's test position), untouched keys stayed 5-8 counts from
their reference, and a press reads negative. The actuation thresholds were set
from that measurement - 400 press, 250 release (D-044) - replacing the 120/60
guess. `presses 117` accumulated with nothing stuck in the `pressed` mask and
`faults 0` recorded. Still open for Phase 3 acceptance: the character a host
receives for each key has not been checked against the key's legend, and F6 has
no measurement.

## Current acceptance update — reset-alias fix works after power cycle

Operator confirmation in the project chat: "your fix worked! keyboard works
after the power cycle". This follows the authorised flash of the D-042 reset
trampoline image, `build/artifacts/he36_kbd.bin`, 19080 bytes, SHA-256
`29d0c4e3873600cbc5dbbdd519b05993d3a89895e6a1ba3f6af02fbb076cb2a7`.
The write reported success. Cold-boot keyboard operation is now operator-verified;
no debugger readback was performed after that test. The number of successful
cycles and all-36-key coverage were not reported. Repeated-cycle, mapping,
calibration and release/rollover acceptance remain open. Earlier claims below
that cold boot or physical typing have never worked are superseded.

Using the original user specification: the standalone-startup gate in Phase 1
is passed for this operator test; next close Phase 3 analog/key validation and
Phase 2 USB reliability, then complete Phase 4 libhmk application integration.
The repository ROADMAP uses a different phase numbering scheme.

Last updated after the halted-core discovery: five images build and validate
(`he36_kbd.bin` 17 668 B, 114 015 host checks, 37 validator checks), the board
boots, scans at about 1 kHz with `errors == 0`, and enumerates **reliably** as a
HID keyboard (`USB\VID_1209&PID_0001\HE36R-0001` plus
`HID\VID_1209&PID_0001\6&20CDC9E6&0&0000`, both `OK`).

Two real firmware defects were found and fixed earlier: a ~2 ms blocking LED
transfer starved the polled controller, so the host timed out on a control read
and marked the port failed (D-036), and the lights needed a keepalive because the
strip rail can dip while the chip keeps running (D-037).

The *rest* of the "dead keyboard" reports were tooling, not firmware: attaching
the debug link for a memory read stops the core, the `resume` is accepted and
ignored, and a stopped core still holds D+ up, so Windows records Code 43 and
disables the port until the cable is replugged (D-038). Measured after the fix:
25 s undisturbed with the strips at 100 %, `uptime 26.500 s`, `frames 58 546`,
`re-attaches 0`, `rebuilds 0`, `longest gap 3 ms`, Windows `OK` on both nodes.
Historical state-reader and revive workflows are retired; `tools/read_state.py`,
`tools/status.ps1`, and `tools/revive.ps1` are disabled stubs. Still unproven:
**a physical keypress producing a HID report on the host**.

[FLASHING.md](FLASHING.md) and [RECOVERY.md](RECOVERY.md) preserve historical
operational notes but do not authorize device work. The Phase 7 probe is inert;
all current hardware actions require exact current-session authorization.

## 1. Historical phase status (records prior claims; see current status above)

| Phase | State | Evidence |
| --- | --- | --- |
| 0 Foundation | **complete** | this document, `build/artifacts/he36_firmware.json` |
| 1 Bring-up | **complete** (one item open) | §3: 144 MHz from the crystal, 7/7 self-tests, 10 Hz heartbeat, 0 faults |
| 2 Board verification | **in progress** | §4: sensor pins, banks and key map verified from the OEM image + operator; shift register, LEDs, USB PHY still open |
| 3 Sensors | **in progress** | §5: ADC+DMA driver, one-hot bank scan, baselines, stage markers; bench confirmation pending |
| 4 USB | **in progress** | high-speed image (`he36_usb.bin`, 12 860 B) on USBHS `0x40023400`, serviced by polling: **enumerates** — Windows binds `USB\VID_1209&PID_0001\HE36R-0001` and `HID\VID_1209&PID_0001\...`; a keypress reaching the host as a report is still unproven, see D-027 and §8 |
| 5 Application (libhmk) | **in progress** | 0.1 candidate operator-verified for all 36 keys, mapping, input, and multiple plug cycles; 0.2.0 is reported running, but the lightbar cycles colors instead of the intended solid red; read-only analog capture utility added, but hardware actuation measurement, rollover, diagnostic scan counters and persistence remain open |
| 6 Lighting | **partial** | custom image has operator-confirmed steady white lightbar and red keys; libhmk 0.2 source sets a constant red PB5 GPIO frame with 2 s keepalive, but operator reports color cycling on the running image; waveform/color behavior unresolved |
| 7 Persistence | **blocked; settings RAM-backed** | Production store/flash remains unqualified; legacy probe is inert/quarantined; no cold-retention or 1,000-cycle evidence |
| 8 Hardening | not started | — |

## 2. Phase 0 deliverables

| # | Deliverable | State |
| --- | --- | --- |
| 1 | libhmk audit | [LIBHMK_AUDIT.md](LIBHMK_AUDIT.md) |
| 2 | CH32V305 compatibility assessment | LIBHMK_AUDIT §4 (gaps G1-G9) |
| 3 | HAL interface inventory | LIBHMK_AUDIT §2 (four headers, 16 functions) |
| 4 | Dependency/toolchain report | [DEPENDENCIES.md](DEPENDENCIES.md), `deps.lock` |
| 5 | Repository structure | `platform/`, `bsp/`, `src/`, `include/`, `linker/`, `cmake/`, `tools/`, `tests/`, `docs/` |
| 6 | Verified + provisional memory map | [MEMORY_MAP.md](MEMORY_MAP.md), enforced by linker + validator |
| 7 | PCB reverse-engineering checklist | [PCB_REVERSING.md](PCB_REVERSING.md) |
| 8 | Phased roadmap | [ROADMAP.md](ROADMAP.md) |
| 9 | Standalone bring-up build target | `he36_firmware`, builds, validates, runs |
| 10 | Documentation set | 16 documents under `docs/` plus README, AGENTS and external/README |

## 3. Phase 1: what the board actually did

Every number below was read from the board through the debug probe, in sessions
that attached and read **without resetting** it — the only kind of session whose
readings can be trusted (D-025). The tick measurement in particular compares two
readings taken 10.013 s apart in two such sessions: noise cannot produce 17.993 MHz.

| Claim | Measured |
| --- | --- |
| The image boots and reaches `main` | Historical observation only; it does not establish the current device state or operation. |
| It runs at 144 MHz from the crystal | `RCC_CFGR0 = 0x0001040A` (`PLLSRC=HSE`, 18x, `SW=SWS=PLL`, `PPRE1=/2`), `RCC_CTLR = 0x03036483` (`PLLRDY`, `HSERDY`) |
| The tick counter runs at HCLK/8 = 18 MHz | 180 165 508 counts over a 10.013 s host-timed window = 17.993 MHz (-0.04 %) |
| `he36_millis()` tracks the host | uptime delta matched the host window within one 100 ms beat |
| The 100 ms loop period is right | heartbeat 10.16 Hz over 5 s windows |
| The FPU works under `ilp32f` | self-test bit `FPU` set |
| CRC-32 matches the standard check value | self-test bit `CRC` set |
| The mailbox survives a reset | `boot_count` increments across a reset |
| All seven self-tests pass | `selftest_status = 0x7F`, `selftest_detail` populated |
| Nothing faults | `fault_count = 0`, `fault_cause = 0`, `fault_epc = 0` |
| The crystal is 8 MHz | 3x PLL from HSE measured 24.2 MHz on the tick counter |
| The image was compared with a `.bin` | Historical debugger report only; the reader is retired and no generic readback workflow is approved. |

Clock accuracies, for the record: the HSE path is 0.0-0.3 % from the host clock
(crystal-limited); the HSI path is ~0.4 % short at 144 MHz and drifts with
temperature, which is why HSE is now the default (D-016).

## 4. Phase 2: the sensor half is settled

Verified from the OEM image (static analysis, no hardware) plus the operator's
measurements:

| Fact | Basis |
| --- | --- |
| Twelve sensor outputs on `PC0..PC3`, `PA4..PA7`, `PC4`, `PC5`, `PB0`, `PB1` = ADC channels 10, 11, 12, 13, 4, 5, 6, 7, 14, 15, 8, 9, in that conversion order | OEM ADC configuration and the operator's channel sequence |
| Three bank enables: `PC13`, `PC14`, `PB10` | OEM init sequence, operator |
| Banks are **one-hot active low**, one at a time, previous disabled first | OEM drive sequence, operator statement, no multiplexer on the board |
| 12 Hall sensors per bank, 36 keys, key map per column | operator's key map image, cross-checked column by column |
| Hall supply 3.82 V, VDDA 3.03 V, no divider | operator measurement |
| ADC 12-bit, DMA, 12 half-words per bank, ~1/8 smoothing, per-key baseline, non-linear LUT | OEM image |

All of it is encoded as data in `bsp/he36/sensor_map.c` and pinned by the host
test suite, so a wrong number shows up as a failing test rather than as a
mis-typed key.

## 5. Phase 3: what is in the image now

| Piece | State |
| --- | --- |
| ADC1 + DMA1 driver (`platform/ch32v305/adc.c`) | 12 channels, 239.5-cycle sampling, 18 MHz clock, bounded waits, calibration with a non-fatal fallback, error counter |
| Bank scan (`bsp/he36/sensor.c`) | one-hot interlock, 111 µs settle, publish, advance, baseline on the first complete scan, `stage` marker |
| libhmk adapter (`port/libhmk/analog.c`) | `analog_init`, `analog_task`, `analog_read`, `_Static_assert`s against the configuration |
| Observation | Historical scan instrumentation at `0x20007E00`; the former decoder is a disabled stub and no live read is approved. |
| Cost | 168 µs conversion + 111 µs settle per bank, ~837 µs per 36-key scan (computed), ~270 µs per `analog_task()` (measured) |
| USB session (`src/usb/`) | host-liveness watcher + bounded recovery ladder: re-attach (D+ pull-up), rebuild (`tud_deinit`+`tusb_init`), chip reset last; suspend-aware; counters in `usb[4]` (D-031) |
| Cold-start guardian (`he36_usb_boot_step`) | second ladder while **no** host has spoken: re-attach (pull-up down 2 s), rebuild, re-attach, rebuild, one chip reset, at most three per power-up (budget in `.noinit`), then a re-attach every 5 s forever; latches as soon as a host answers; re-probes the USB reference each cycle (D-041) |
| Watchdog | IWDG armed at 8 s on the first attempt after `LSION`/`LSIRDY` were actually handled (D-040), fed in the main loop, state published in `boot_actions` bit 24 |
| Live state, measured | `stage 13`, `scan seq 37339`, `banks 112017`, `adc errors 0`, `heartbeat` advancing, `mounts 1`, `desc device 3 / config 4 / strings 9`, `DEV_AD 32`, `SPEED_TYPE 1` (high speed), `MIS_ST 0x21` |

Computed scan cost is above the 500 µs Phase 3 exit criterion. That is recorded,
not hidden: the settle time is the OEM's number and has not been measured as a
minimum, and the synchronous design is deliberate for bring-up.

## 6. What is *not* proven

- ~~That a full 36-key scan completes in a running image~~: proven 2026-11-25 on a
  board left alone - `stage 13`, `scan seq 37339`, `banks 112017`,
  `adc errors 0`, `heartbeat` advancing (D-025's test, done).
- Quantitative sensor behavior for the latest `he36_hmk`: actuation travel,
  polarity/threshold margin, repeatability, settling time, and scan counters.
  The operator has confirmed the physical mapping and host registration for all
  36 keys, but has not measured actuation thresholds on this image.
- The shift-register and LED transports (no clock/latch pins known).
- Quantitative per-key actuation/rollover behavior on the latest `he36_hmk`.
  The operator confirms host input for all 36 correctly mapped keys and continued
  operation across multiple plug/unplug cycles. Exact HID report/counter evidence,
  simultaneous-key rollover behavior, and the cycle-by-cycle recovery counters
  were not captured. The image carries keyboard/NKRO, generic HID, and raw-HID
  descriptors; descriptor validation is not a substitute for rollover testing.
- Detailed cold-plug diagnostics for the latest `he36_hmk`: operator reports
  continued working operation across multiple unplug/replug cycles, but the exact
  cycle count, rail state, and per-cycle USB recovery counters were not recorded.
  This supports functional plug-cycle operation but is not a counter-instrumented
  recovery acceptance run.
- How often the hardware recovery ladder needed to act during those plug cycles.
  The operator reports that the keyboard continued working, but did not capture
  the `usb[4]` counters or distinguish rail-cycled from rail-held cycles. Timing
  decisions are host-tested (`tests/test_usb_watch.c`); their hardware usage rate
  remains unmeasured.
- Whether the RGB strips light: the LED frame counter advances and `PA9`/`PA10`
  are driven high (D-028), but no meter has been on the strip rail and no scope
  on the data line, so the light is an operator observation and the LED part,
  its colour order and its true bit timing are all still unknown.
- Flash page size and write timing under load (Phase 7).
- The fault handler has not recorded a real fault; it is only known not to fire.
- The ADC runs above its datasheet clock limit (D-022); accuracy at 18 MHz is
  plausible, not proven.

## 7. Open questions

| # | Question | Impact | How to answer | State |
| --- | --- | --- | --- | --- |
| Q1 | Is an 8 MHz crystal fitted? | clock accuracy, USB viability | inspect + measure | **answered: yes, 8 MHz, on PD0/PD1** |
| Q2 | Are the 3 bank enables binary or one-hot? | key mapping | operator + OEM drive sequence | **answered: one-hot, active low** |
| Q3 | Which pins are the shift-register clock/latch and the LED clock/latch? | phases 3, 6 | continuity + scope | open |
| Q4 | Is USB wired to PB6/PB7 (HS) or PA11/PA12 (FS)? | phase 4 transport | continuity | **answered: PB6/PB7 (HS)** |
| Q5 | Where does the `USBHS_IRQn` slot really sit — 85 (SDK) or 99 (an earlier analysis of the stock image)? | interrupt correctness | reference manual + observe whether the interrupt fires | **answered: 85** (SDK `IRQn` values are slot numbers); a single `mcause=0x80000055` trap proved delivery, then the PFIC stopped delivering — the controller is polled, see D-027 |
| Q6 | Sensor supply and ADC reference? | calibration range | measure | **answered: 3.82 V sensors, 3.03 V VDDA** |
| Q7 | Flash page size and write granularity on CH32V305? | phase 7 | datasheet + scratch-page test | open |
| Q8 | Does writing flash stall USB? | phase 7 architecture | measure with a write during enumeration | open |
| Q9 | Does the board wire a reset button/pad? | recovery ergonomics | inspect | open |
| Q10 | Top-level licence choice | distribution | owner decision | open |
| Q11 | Is 18 MHz ADC clock acceptable in practice? | sensor noise | compare readings at reduced HCLK | open (D-022) |
| Q12 | Is 111 µs enough settling after a bank switch? | scan rate, accuracy | [SENSORS.md](SENSORS.md) Q-S2 | open |
| Q13 | What domain does the OEM's 201-entry LUT cover? | Phase 6 model | static analysis of `0x1244C` | open |

## 8. Retired historical action list

The former action list is withdrawn: it included an SRAM flash-writer probe,
unscreened board probing, obsolete application work, and an unapproved recovery
drill. None of it is a current task list or procedure. Current software-only
work and hardware gates are tracked in [`ROADMAP.md`](ROADMAP.md) and
[`VALIDATION_REPORT.md`](VALIDATION_REPORT.md). Any debugger read, reset, flash,
erase, or power-cycle test requires exact-action authorization in the current
session and a separately reviewed plan.

## 9. Historical build and device log (forensic record only)

> The entries below describe past implementations, measurements, and operator
> reports. They are not current device-state evidence, test instructions, or
> authorization. In particular, D-018, D-033, and D-035 are retired; do not run
> their debugger, flash, reset, read, or replug sequences. `read_state.py` is no
> longer an approved live reader, `replug_check.ps1` is not an approved test,
> and a power cycle is not a generic recovery step. See `FLASHING.md` and
> `RECOVERY.md` for current restrictions.

| Date | Event |
| --- | --- |
| Phase 0 start | tree created, toolchain installed, first compile |
| first link | failed: `.vector` 450 bytes because an assembler `.align` emitted filler |
| fix | alignment moved to the linker script, reset jump pinned with `.option norvc` |
| link | OK, 4908 bytes, 33 checks pass |
| host tests | 86 checks, 0 failures |
| docs | this set written |
| first flash | image written through the WCH-LinkE; probe quirks documented (D-018) |
| bring-up bug 1 | timebase 8x too fast: `STCLK` selects HCLK/8 when 0, not 1 (D-017) |
| bring-up bug 2 (historical; procedure retired) | a former startup anomaly was reported; debugger details and workaround are withdrawn. |
| crystal | 8 MHz verified by PLL measurement; `HE36_CLOCK_USE_HSE` became the default (D-016) |
| phase 1 image | 4948 bytes, HSE 144 MHz, 7/7 self-tests, 10 Hz heartbeat, 0 faults |
| phase 2 code | ADC+DMA driver, sensor tables, bank scan, libhmk port layer; 2 614 host checks |
| phase 2 image | 7704 bytes, 35 validator checks, `scan.placement 0x20007e00` |
| probe correction (historical; reader retired) | old debugger observations were unreliable; the former `read_state.py` reader and all associated read/reset sequences are not approved for use (D-025) |
| verify tooling (historical; retired) | an earlier `tools/read_state.py` design attempted flash/mailbox/scan reads; it is not an approved reader and must not be used on a device |
| write verification (historical only) | a past probe session reported a byte comparison; the method and result do not authorize or describe a current device state |
| image boots (historical; inconclusive) | a past session reported mailbox values, but debugger observations did not establish sustained execution; this is not current device evidence. |
| image reaches the sensor path | `stage 4` means `he36_adc_init()` was entered and the first conversion was awaited; `seq 0` means no scan was ever published, so **scan completion is still unproven** |
| debugger limits (D-025; historical, procedure retired) | past debugger sessions produced ambiguous results and did not establish current execution. Detailed sequences and claims are withdrawn. |
| conclusion withdrawn | historical reset-looking values did not reliably distinguish a running target from an unavailable debugger session; no current inference follows. |
| tool status | historical live-reader implementation retired; `tools/read_state.py` now fails closed without device access. |
| USB phase 4a (USBHS) | `he36_usb` image with TinyUSB 0.20 + the WCH USBHS driver: LED strip driving PB5/PB15, mailbox telemetry. In flash and running, but the controller reported **no host traffic** in any reading (no bus reset, no SOF, `FRAME_NO` frozen) |
| USB phase 4b (USBFS) | the connector is on MCU pins 58/59 while the operator reports PB6/PB7 is not routed, and the stock image drives the USBFS block in vector slot 99: the image now builds `dcd_ch32_usbfs.c` + `platform/ch32v305/usb_fs.c`, full speed only (no device qualifier), 12 120 B, 2 614 validator checks pass. Superseded by 4c |
| USB phase 4c (USBHS, polled) | back on USBHS per the operator's re-trace. Root cause of every earlier failure found with the core halted: `mcause=0x80000055` (interrupt 85 delivered once), `mstatus.MIE=1`, PFIC `ISR` word 2 stuck at `0x00200000`, PFIC `IENR` reading 0 even after a write, `INT_FG=0x25` (bus reset + suspend + SETUP latched and never cleared). The host had already reset the port and sent a SETUP, but the DCD never saw the bus-reset event, so EP0 stayed at NAK — which Windows reports as "Device Descriptor Request Failed". Fixed by servicing `dcd_int_handler()` from the main loop (`he36_usbhs_poll()`), with the ISR kept as a second entry point |
| USB HID path | an empty (all-zero) 8-byte report is offered every 100 ms once mounted; the host collects it: `offered 77 / sent 76 / done 76` in `log[8..10]` (mailbox +0x80..0x88). `tud_hid_report_complete_cb` firing is host-side proof that EP1 is polled and acknowledged, not merely that the descriptors parsed |
| LED power enable | `PA9`/`PA10` driven high as push-pull outputs (donor-traced LED VCC enable, D-028); `GPIOA CFGHR = 0x48844334` (both nibbles `0x3`) and `OUTDR` bits 9/10 set, read back from the running image. The light itself still needs an operator's eyes |
| replug harness (D-035; retired) | Historical harness design and its offline tests only. Do not run the former flash/read/unplug-replug sequence; this proposal is not an approved acceptance procedure. |
| tool truth pass (historical) | old reader/parser behavior is retired and no longer describes a supported live workflow. |
| doc truth pass | `docs/TESTING.md` carried three stale facts: host-suite size (2 614 -> 114 015), validator path (`he36_firmware` -> `he36_kbd`) and a clock expectation that still named HSE as the shipping source, contradicting D-032. All three corrected, plus the replug run and the second failure mode |
| LED data rate | both chains moved from 4.5 MHz to 2.25 MHz (SPI1 APB2/64, SPI2 APB1/32) to match the donor firmware's tested `CTLR1 = 0x364`; the `{0x8, 0xE}` nibble pair was already identical |
| hot-replug (D-031) | the board is bus-powered, so a replug usually resets the chip - which is why the `Code 43` failure was intermittent. New `src/usb/usb_watch.c` (pure, host-tested) + `src/usb/usb_session.c` (pull-up detach, `tud_deinit`+`tusb_init` rebuild, chip reset last, all bounded by "a host was seen" + 5 attempts), `he36_usbhs_frame()`/`he36_usbhs_pullup()` in `usb_hs.c`, started after `tusb_init()` and polled every pass |
| mailbox layout fix (historical) | diagnostics were moved out of the fault log; the former debugger reader is retired. |
| hot-replug commit | `he36_kbd` 16 960 B fast / 2 208 B SRAM, 88 095 host checks, 0 failures |
| USB enumerated | host assigns an address (`DEV_AD=24`), bus-reset and transfer counters advance, and Windows binds `USB\VID_1209&PID_0001\HE36R-0001` ("USB Input Device") + `HID\VID_1209&PID_0001\6&20CDC9E6&0&0000` ("HID Keyboard Device"), both `OK`, no unknown device left on the port. `reserved[0]=1` (`tud_mounted()`), LED frames still advancing (`reserved[1]=57`) |
| LED bar (historical, non-operational) | past reports described working key LEDs, an initially dark bar, and later bar illumination in different tests. These do not qualify the wiring, waveform, or present state; see the non-operational summary below. |
| linker rework (D-029) | flash split into `.fast_text`/`.text` (120 KiB), an 8 KiB configuration window at `0x0801E000`, and `.slow_text`/`.slow_rodata` (352 KiB). New symbols `__fast_end`, `__config_start/end`, `__slow_flash_start/end`, `__fast_used`, `__slow_used`, `__stack_start`; `he36_memory.h` adds the region constants and placement macros; `_estack` is `0x20007E00`. All five images still validate (2 614 checks) and the `.bin` has no gap |
| flash measured | the 352 KiB above `0x08020000` is real and writable: zero-word programs at `0x0801E000`, `0x08020000`, `0x08030000`, `0x08040000`, `0x08060000`, `0x08070000` all read back as zeros, `rc 0` |
| slow-flash penalty | 25 600 half-word reads: 16 204 ticks (fast) vs 145 453 (slow) = **8.97x**; 200 calls of a 65-instruction loop: 1 828 vs 15 027 = **8.20x**. This is what justified keeping the whole keystroke path in fast flash |
| unprogrammed flash | reads a uniform `0xE339E339` on this die, not `0xFFFFFFFF` - a `0xFF` blank check is not a valid test here |
| `mcycle` unusable | CSR `0xB00` reads 0 on this core; every measurement uses `he36_ticks()` (the machine timer) instead |
| store selftest | slot A accepted a record (`43363348 00300001 00000001 638a38d9`) and loaded it back with a matching CRC-32 in the same session; the second save into slot B could not overwrite the slot; after a reset slot A reads `0xE339E339` again (D-030) |
| memory report | `tools/memory_report.py` runs from `he36_add_artifacts()` after the validator: per-region utilisation, per-section placement, largest symbols per region, stack headroom, written to `build/artifacts/<image>-memory.md` |
| `flash.ps1` hardening (historical) | an old wrapper attempted a post-write debugger reset; no such sequence is currently approved, and the wrapper is only an integrity guard |
| link lost after a write (historical; recovery claim withdrawn) | a past session reported link loss after a write. The former generic power-cycle/readback suggestion is withdrawn; follow no recovery sequence without a new reviewed plan and exact authorization |
| typing unproven | the scan block reports `seq` advancing at about 1 kHz with `errors 0`, and HID reports are collected by the host, but no physical keypress has yet been tied to a report on screen |
| enumeration root cause (D-036) | Windows sat on `USB\VID_0000&PID_0002` "Unknown USB Device (Device Descriptor Request Failed)" while the device reported `FRAME_NO` 49 480, `INT_FG=0`, `DEV_AD=27` - the address transfer had completed and the next control read timed out. `he36_led_show()` (~2 ms of SPI) and `he36_delay_us()` ran in the same loop that polls the DCD, so enumeration only worked when the descriptor exchange happened to fall between two LED frames; the stall-rebuild rule fired (`re-attaches 2, rebuilds 1`) and could not help. Fix: `he36_pump()`/`he36_pump_set()` in the platform layer, called from `he36_delay_us()` every 64 iterations and from `led_spi_send()` after every byte, installed as `he36_usbhs_poll` immediately after `tusb_init()`. Same cable and host afterwards: `USB\VID_1209&PID_0001\HE36R-0001` + the HID keyboard node, both `OK`, error node gone |
| LED keepalive (D-037) | the frame is re-sent when a key changes (40 ms rate limit) or when nothing has been sent for 2 s. The strips lose their frame when their own rail dips, and the chip can keep running through that (debug link, held VBUS, a slow pull), so the keyboard used to come back **dark until a key was pressed** - the operator's report after the first replug cycle. `led_frames` (mailbox word 23) counts the shows: 9 at 15.8 s uptime = 2 boot frames + the 2 s keepalive |
| bus telemetry (historical) | mailbox fields were added for controller observations; no generic live reader is currently approved. |
| halted-core hypothesis (D-038; historical and inconclusive) | a past debugger session appeared to stop the core, but associated resume/read sequences are retired and the observation is not a current device-state claim. Do not reconstruct the former procedure from this note. |
| historical read tooling (retired) | former reader/status/revive tools are disabled stubs and perform no live device operation. |
| LED level knob (D-039) | `HE36_LED_LEVEL` (`tools/build.ps1 -LedLevel 0..100`) scales every strip byte; the boot signature is now a 200 ms bar-only flash (5 LEDs, ~1/7 the current) instead of a full-white keyboard. Built at 0 % to separate "firmware wedged" from "supply sagged": the board ran 21.5 s with the strips dark and 26.5 s with them at 100 % |
| 25 s undisturbed, 100 % strips | `uptime 26.500 s`, `heartbeat 106`, `frames 58 546`, `mounts 1`, `re-attaches 0`, `rebuilds 0`, `chip resets 0`, `longest gap 3 ms`; Windows held `OK Keyboard HID\VID_1209&PID_0001\6&20CDC9E6&0&0000` and `OK HIDClass USB\VID_1209&PID_0001\HE36R-0001`. The firmware does not need the debug link; the reports that it did were reads |
| image | `he36_kbd.bin` 17 668 B fast flash / 2 280 B SRAM, 114 015 host checks, 37 validator checks, image ends `0x08004504` |
| vendor channel flashed (D-043) | `he36_kbd.bin` 21 664 B, 181 575 host checks, validator `OK - image is structurally valid`. `USB\VID_1209&PID_0001&MI_01` and its HID node are `OK` on the third report descriptor; `python tools/keycheck.py status` answers with 36 keys, 3 banks, `adc errors 0` |
| channel agrees with the probe | `Esc` 2810/2808, `Q` 2896/2891, `Space` 2776/2776 over USB match the SWD scan-block read of the same fields, so the second interface carries the same numbers as the window and can be read while the keyboard runs |
| every-key travel measured (D-044) | operator walked all 36 keys with `keycheck.py tour`: 35 reachable keys move 1172-1349 counts (median 1244), untouched keys 5-8 counts from reference, press polarity negative, no stuck key afterwards, `presses 117`, no fault recorded. F6 not measured (out of reach in the test position) |
| actuation thresholds set from that | `HE36_KBD_PRESS_COUNTS` 120 -> 400 and `HE36_KBD_RELEASE_COUNTS` 60 -> 250; the old pair was crossed by the first pre-actuation sample of every press (120-132 counts in the trace) |
| per-key rules extracted (D-044) | `src/app/he36_keylogic.c` owns press, release and Rapid Trigger as one pure function over one travel sample; `main_kbd.c` feeds it a sample per key per scan and acts on the events. 10 new host test groups (56 checks) cover hysteresis, a 385-count tap that must not actuate, and the Rapid Trigger reset/re-press pair. Suite 181 631 checks, 0 failures; `he36_kbd.bin` 21 892 B, `_ebss 0x20000b68`. Defaults unchanged (400/250, Rapid Trigger off) |
| not a crash | both "the keyboard disappeared" episodes were the operator moving the board, not firmware: the mailbox recorded `faults 0`, `resets spent 0/3`; an unplugged board answers neither USB nor SWD, which is what a `WCH-Link failed to connect with riscvchip` probe error means |

### Reset-alias correction (D-042; operator cold-boot success confirmed)

The previous cold-start explanation did not account for entry at the flash
alias. The actual reset JAL kept execution in that alias, making the startup
AUIPC-based RAM pointers wrong by 128 MiB. Added an absolute reset trampoline
and binary validation plus three host regression tests. Standard five-target
build, diagnostic-UART build, and 181266 C checks pass. The operator subsequently
authorised flashing `build/artifacts/he36_kbd.bin`; its hash was checked before
programming and the write succeeded. The operator then confirmed the keyboard
works after a power cycle (see current acceptance update above). Enumeration
after forced PC release alone remains insufficient evidence of cold-boot
success. Previous claims that USB retry timing or watchdog arming fixed the
power-cycle failure remain unproven.

### The 36-key measurement channel (D-043; flashed, answering on the host)

The gap this closes: the scan window at `0x20007E00` already holds every key's
raw, filtered and baseline value, but reading it through the probe halts the
core (D-038), so it cannot be read while the operator types, and the reading
destroys what it measured. A channel on the USB cable can.

What exists now, all host-tested and structurally validated:

- `src/usb/he36_hid_vendor.c` - transport only: 63-byte buffers, one stored
  2-byte request, GET/SET counters, no sensor knowledge.
- `src/app/he36_keydiag.c` - the payload: identity, per-key `KEYS` pages, `PEAK`
  pages, `HID` pages, `STATE`, with a documented byte layout and a status byte
  per answer.
- Second HID interface on usage page `0xFF00`, EP2 IN declared and unused, no
  report id. The keyboard interface is untouched: same 8-byte endpoint, same
  report, same interval.
- `tools/keycheck.py` - `status`, `keys`, `peaks`, `hid`, `dump`, `watch`,
  `tour`, plus `--json`; it opens every HID interface of `1209:0001` and keeps
  the one that answers.
- `tools/validate_elf.py` now parses both report descriptors out of the image:
  64 bits of input on the keyboard descriptor, no feature report there, 504
  bits of feature data on `0xFF00` here, no report ids anywhere.

Measured on the way: the keyboard interface cannot be read from Windows at all.
`CreateFileW` with read access returns `ERROR_ACCESS_DENIED` (the keyboard
driver holds it exclusively), a write-only handle opens but `HidD_GetFeature`
returns FALSE. That is why the diagnostic collection is a second interface
rather than a second collection on the keyboard's.

Numbers: `he36_kbd.bin` 21 664 B (was 19 080 B), static RAM 2 884 B (was
2 396 B), 181 575 host checks, validator `OK - image is structurally valid`.
Flashed after the 29-byte descriptor was accepted by the host.

Flashed and in use. The first read of a real keyboard answered with 36 keys, 3
banks, `adc errors 0`, and values that match the probe (`Esc` 2810/2808, `Q`
2896/2891, `Space` 2776/2776) - the transport works and the payload is what it
claims to be.

The interface did not start on the first two descriptors, and that cost two
flash cycles: `USB\VID_1209&PID_0001&MI_01` reported Code 10 with
`ProblemStatus` `0xC00000B9` = `STATUS_COULD_NOT_INTERPRET`, i.e. `hidparse`
refusing the report descriptor. A feature-only descriptor failed; adding one
inert input field failed; giving every main item its own `Usage` (29 bytes)
started. The rule and the history are in D-043.

Every-key travel was then measured through the channel and the actuation
threshold set from it (D-044): all 35 reachable keys move 1172-1349 counts,
which is where the `400` press and `250` release thresholds now come from.

### libhmk image (`he36_hmk`) — initial deployment notes

The paragraphs below preserve findings from the initial deployment investigation.
Their no-typing conclusion was superseded by the later operator-confirmed
power-cycle typing result in the Phase 5 deployment check at the top of this
file. The gaps that remain are per-key coverage and scan diagnostics.

`he36_hmk` is the second image: libhmk's own main, keymap, HID stack and
descriptors, with the HE36 platform underneath. It is built beside `he36_kbd`
and never replaces it.

The first two attempts produced no device on the host at all, and no fault
either - the mailbox stopped right after `board_init`. Breadcrumbs inside the
port's flash driver found the reason: libhmk's wear levelling consolidates on the
first boot, and programming that store needs 0 -> 1 bit transitions because
erase does not clear this array (D-030). Such a program never completes, the
controller holds `BSY`, and the core - fetching from the same array - stalls
inside the store with no trap and no reset. Second, `analog_init` waited for its
first sample by counting polls, but `he36_sensor_poll()` is non-blocking, so it
gave up in microseconds and parked in `board_error_handler`.

The earlier D-045 workaround is withdrawn: it skipped 0-to-1 flash writes but
reported success, and upstream wear levelling erased sectors 26..29 below the
allowed `0x0801E000` settings boundary. Its reported enumeration did not prove
key input: the recorded `hmk_typing.py` run failed with Windows error 6 and
received zero reports.

The replacement is D-046: `he36_hmk` now uses a volatile RAM-backed wear-leveling
API, while its flash API is read-only and rejects all erase/program calls. The
`analog_init` bounded wait remains in the port. The revised image builds and
passes ELF validation; the host suite passed 181,649 checks with zero failures,
including RAM-store tests. The optional diagnostic-UART build also passed. The
later user-authorized write, cold power-cycle enumeration, and typing
confirmation are recorded in the Phase 5 deployment check at the top; the image
still lacks per-key hardware coverage and diagnostic scan-counter evidence.
The `he36_kbd` recovery image remains preserved and hash-verified.

### Retired red-only LED diagnostic proposal (historical only)

This entry describes a superseded diagnostic candidate and historical operator
reports. The proposed SPI refresh experiment and associated recovery/revive
workflow are not current instructions or authorization. A past candidate failed
to enumerate, and its attempted visual test is inconclusive. Firmware execution,
USB behavior, and visible illumination remain distinct evidence; any new device
test requires a separately reviewed plan and exact current-session
authorization.

### Historical light-bar evidence (non-operational record)

This summary separates old operator observations from firmware/build evidence;
it is not a diagnostic or recovery procedure. The preserved image
`backup/he36_kbd-verified.bin` has SHA-256
`36e55113d21eefece97be83fad7c1e8aaf6c71239e00b48db46d185f62e699e4`. Its
identity does not make it an approved recovery choice.

Historical reports describe several lighting observations: red key LEDs with
an initially dark bar, an inconclusive refresh candidate that failed to
enumerate, a later image that enumerated but did not visibly light the bar, a
reported bright bar when the key-data and bar-data points were connected, and a
PB5 software-output image reported bright but flickering. These reports are not
independent electrical measurements and do not establish a root cause. The
reported interconnect joined independently driven outputs and is specifically
not a procedure to repeat; do not bridge PB5 and PB15 or manipulate board wiring
based on this history.

A subsequent software-timed image was intended to correct symbol timing and
inter-byte gaps. Its source/build status and historical programmer output are
not proof of waveform compliance or present device behavior. Its recorded
binary digest was
`e1c93b3d5b90c8933d4ed4f7826ce07b1f801ef608895072e97d9e563e5ce510`; programmer
write/start status is not independent boot, USB, or lighting evidence. Do not
use this paragraph as a flash or recovery instruction.

Build success, ELF validation, host tests, programmer output, USB enumeration,
and visible LED behavior are distinct evidence and must not be conflated.

### Foundation RGB browser-update candidate

The offline build passes linker and ELF checks for a staged `.rgb_effects`
section executing at `0x08030000`. The host suite sends the built application
through recovery's actual INFO/BEGIN/WRITE/FINISH implementation with fake
flash for the write phases. It verifies the application CRC and committed
bytes. Separate host tests cover interrupted RGB installation, a watchdog
fallback, a subsequent retry, existing settings migration, channel bounds,
zone brightness, and Fn palette switching. A production hmkconf build in
Edge selected and applied presets for both zones, batch-edited the Fn1
lightbar, and uploaded the 49,468-byte BIN in 967 reports to a simulated HID
device. Physical USB transfer, slow-flash programming, and scan timing with
animation active are hardware test items. See [Foundation RGB](../foundation/README.md#rgb-browser-update-build).

### Five-profile RGB build

Host tests exercise migration of a four-profile record, both new save slots,
an interrupted save, readback from the committed fifth profile, RAM fallback
after edits, UTF-8 names and the suppression command. The built BIN passes
the recovery host transfer test with the original recovery protocol. Edge
with a simulated keyboard verified the Settings recovery action and persistent
logo choice, conditional LED editors, Rainbow, renaming and activating Profile 5,
and the Calibration suppression controls. Physical report suppression and the
timing difference between RAM and slow flash await testing on the board.

### Scan, lighting FX, and recovery restart

The application ELF validator places the ADC scanner in fast flash and the
RGB and FX routines in slow flash at `0x08030000`. The previous five-profile
binary routes all four palette commands to the profile-name handler. The
rebuilt binary routes them to the palette handler. Host tests pass for LED
replies, ADC pass acceptance, FX rendering, migration of the previous
five-profile journal, and recovery restart after a verified installation.
The browser used a simulated HID device to read both LED palettes, save FX
independently per preset, and upload the 53,564-byte application with both
recovery revisions. Physical scan rate, ADC stability, and restart remain
hardware test items.

The LinkE programmed recovery revision `0x0102` at `0x08020000` with sector
erase and matching readback for all 13,892 bytes. The command used no
post-write reset and covered only the resident recovery partition. After a
separately authorized LinkE reset, Windows again reported the normal
`1209:0001` application and its HID keyboard and configurator interfaces with
status OK. The browser restart command still needs a physical upload test.

### Profile Cycle on a held switch

The HE36 USB trace captured profile jumps while tapping Fn+F1. Profiles 0,
1 and 2 used F1 actuation points of 10, 89 and 128 on the normalized travel
scale. Applying a higher threshold mid-stroke could report a release and a
second press as the switch kept moving down. The layout now keeps the
Profile Cycle binding until that switch reports release within eight travel
counts of rest. The host test exercises the threshold changes, a full
five-profile loop, and a new profile with a different F1 binding.

USB Recovery installed and verified the 53,592-byte application in
`build-profile-cycle-fix`. Recovery acknowledged its restart command, Windows
enumerated the normal HID keyboard at `1209:0001`, and the configurator
reported active profile 4 after reboot.

### Scan throughput experiment

The running no-delay keyboard reported about 5.05 kHz and zero scanner
errors. The last observed active settings were sample code 1 and 5 us at
12 MHz ADC and 18 MHz SysTick. See PERFORMANCE.md section 8 for the counter
window and limits of the measurement. The rollback application, Foundation
artifacts and matching source archive are in backup/he36-no-delay.

Built a polling-only interleave candidate and continuous, timer-polled and
one-shot DMA interrupt candidates. The scanbench images use the same 1/5 us
tuning, preserve watchdog servicing and omit the product workload. All images
passed layout validation. The IRQ candidate used 18,568 bytes of static SRAM,
including a 264-byte queue. Its Foundation IRQ27 vector points to the strong
machine handler, whose disassembly ends in mret. The recovery and reset-stub
payloads match the archived baseline byte-for-byte.

The host suite passes 68 Python tests, 244,486 core checks, 79 continuous,
80 timer-polled and 138 IRQ sensor checks, plus the recovery, RGB, settings,
profile-cycle and 59 flash-controller checks. IRQ tests exercise all bank and
rank positions, incomplete transfers, dropped records, timeout recovery and
settings quiesce/restart. The tests do not generate real peripheral IRQs.

The keyboard remains on the running baseline. Candidate USB startup, physical
key mapping, sensor stability, concurrent RGB, settings reload, IRQ delivery,
ISR timing, throughput and queue backlog are pending an authorized physical
test. No result yet establishes 8,000 complete acquired and processed matrices
per second.

### DMA IRQ input regression

The failure was repeatable near 15.46k banks. A targeted debugger read
captured a completed 12-sample DMA transaction with TC pending in DMA,
followed by no new acquired or processed banks. See PERFORMANCE.md section
9. Three versioned build directories keep the tests isolated.

- build-he36-regression-control uses the timer-polled backend and leaves
  DMA IRQ and interleaving off. The archived no-delay application is the
  previously board-tested control.
- build-he36-irq-usb-return-only changes the application USBHS interrupt
  return and keeps the failed build's scan configuration. Its acquisition
  benchmark is byte-identical to the original.
- build-he36-irq-recovery also adjusts initial IRQ arming and bounds IRQ
  snapshot verification. The host suite passes 68 Python tests and 174 IRQ
  scanner checks. Both vector slots point to strong machine handlers that
  end in MRET. Foundation recovery and reset-stub binaries match the archive.

The corrected images were built and validated offline. Sustained IRQ delivery,
36 physical key mappings including Space and F5, changing ADC values and
USB configurator communication remain physical acceptance checks. Scan-rate
optimization stays paused.

### Phase 1 input ownership

Archived the working heavy-optimization build in
backup/he36-heavy-optimization-baseline.zip with source dependencies, ELF,
application, map, CMake configuration and matching Foundation package.
The build-input-ownership-p0 candidate keeps identical HE36 build options.
The acquisition code, scanbench, recovery, reset stub, settings metadata
and HID report descriptors match the baseline.

The P0 host suite runs libhmk's layout, HID, XInput, matrix and advanced-key
paths with simulated endpoints. It covers duplicate owners, both release
orders, modifier and mouse button mappings, consumer/system priority,
shared macro and physical inputs, delayed actions, Rapid Trigger,
press-time layer bindings, profile changes, disconnect/reconnect and
neutral reports after a fault. Image validation and the full suite passed.
Physical key operation, calibration stability under load and end-to-end
latency remain hardware acceptance items. No candidate was installed.

### Adaptive Per-Key Calibration V1

Archived the P0 application and matching Foundation package before implementation.
LinkE read back the P0 application and the erased calibration window. It updated
the older resident recovery only. Independent post-update readback matched all
15,424 bytes of the packaged recovery and the full pre-update fast array.
The experimental firmware remains an offline build. Host and target verification
and the remaining physical qualification are described in
[Adaptive Per-Key Calibration](CALIBRATION.md).

### USB-P1 completion-aware keyboard transport

Archived the installed Adaptive V1 application and the flash-audit control.
Foundation recovery entry and read-only INFO passed. The feature-off build
reproduced the control, and the feature-enabled build passed host and ELF
checks. P1 awaits operator acceptance before any further transport stage.
[USB-P1 report](USB-P1.md)
