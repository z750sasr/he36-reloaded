# HE36 Adaptive Per-Key Calibration V1

## Firmware and configurator

The rollback build is `build-input-ownership-p0`. The archive at
`backup/he36-input-ownership-p0-baseline.zip` contains its source, ELF, binary,
linker map, build options and matching Foundation package. SHA-256 for the
rollback application is
`d2478f2106f5cd5b681269afad31b5f560524d614c8276df8187439a483aac3b`.

`build-adaptive-calibration-v1/artifacts/he36_hmk.bin` is the experimental
Foundation application for RAM-backed calibration trials. Both experimental
configurations keep the P0 speed, raw scanner and USB keyboard priority flags.
The independent `build-calibration-flash-audit` package enables the write path
for offline audit. Its device-side writes still need qualification.

The Calibration tab probes for the new command. A compatible connection
shows the 36 sensor positions, guided progress, manual controls and live
selected-key readings. The tab uses hmkconf's HE36 reference layout and sensor
indices. The native ADC falls as a key travels down. The logical ADC is
`4095 - raw` and rises as it travels down. The distance and actuation plot uses
the existing libhmk curve units. Mechanical distance in millimeters has
yet to be established for these switches.

## Runtime model

Each key has a released endpoint, a bottom endpoint, confidence flags and a
manual lock. The foreground observes fresh bank generations and runs the
statistics at up to 500 Hz per key. The existing EMA and Rapid Trigger path
still receives every accepted bank. The normalization path is integer-only:
precompute a Q20 reciprocal per span, multiply per sample, correct the
reciprocal rounding and clamp to 0`1023, then use the existing distance LUT.
Record spans default to 120`3500 counts. These are provisional qualification
limits, configurable at compile time through `HE36_CAL_MIN_SPAN` and
`HE36_CAL_MAX_SPAN`.

- Startup uses a saved compatible record when available. Legacy saved spans
  and manual flags are provisional inputs until each released endpoint is
  qualified. Each key independently waits for 300 ms of plausible and stable
  observations. A held key outside the released envelope stays unarmed.
  A stationary positive offset inside the envelope cannot acquire input before
  motion. USB initialization continues during per-key qualification.
- In normal use, an inactive key close to its released reference must stay
  stable before both endpoints can shift by a fractional budget of at most
  2 counts/s. Translation preserves span and stays within 48 counts of the
  initial anchor. Active physical or virtual owners suspend rest learning.
  Noise width drives the acceptance band and the displayed movement floor.
- Automatic bottom-out learning requires three agreeing deep plateaus and
  stable releases. It can confirm or extend an endpoint. Shallower observed
  peaks leave a trusted span intact. Sustained clipped readings disarm the
  affected sensor and require renewed qualification. Explicit guided operation
  can replace either endpoint, including after a switch change.
- Guided mode uses an independent candidate snapshot. It neutralizes keyboard,
  mouse and gamepad input through libhmk ownership and presents temporary RGB
  progress at up to 20 Hz. Yellow waits for rest, blue for a full press, purple
  for confirmation, green for completion and red for invalid readings. Each selected key needs three
  full press-and-release cycles and must be released when applying. Cancel or
  the three-minute timeout discards the candidates and restores normal input
  after release qualification. Host suppression retains its own state.
- A DMA acquisition failure clears qualification. Duplicate or reversed
  generations are rejected. Forward gaps are counted and a gap longer than
  20 ms between fresh samples resets the affected key's observation window.

## Persistent journal

The fast-flash window spans `0x0801E000`0x0801FFFF` inclusive. It contains 16
slots of 512 bytes. Each slot contains a 256-byte data page followed by a
256-byte commit page. The reset stub remains at `0x08000000`, the application
commit page at `0x0801DF00`, and recovery starts at `0x08020000`. Recovery's
application writer stops at the commit page. The linker, ELF validator and
sparse package check exclude the calibration window from application load
segments and programming spans. The application CRC covers only the application
payload. Ordinary settings keep their existing slow-flash layout.

Fields below are unsigned little-endian. Both page CRCs use the project CRC-32
over bytes 0`251 with the resulting four bytes at offset 252.

| Page | Byte offsets | Content |
| --- | --- | --- |
| Data | 0`3, 4`5, 6, 7 | Magic `0x31433648`, schema 1, 6 bytes/record, 36 records |
| Data | 8`11, 12`15, 16`19, 20`21 | Generation, sensor-map CRC, ADC tuning CRC, curve ID 1 |
| Data | 22, 23, 24`239, 240`251 | Automatic toggle, reserved zero, ordered key records, reserved zero |
| Data | 252`255 | Data-page CRC |
| Record | 0`1, 2`3, 4`5 | Logical rest, logical bottom, flags |
| Commit | 0`3, 4`5, 6`7, 8`11, 12`15 | Magic `0x314B3648`, schema 1, physical slot, generation, data-page CRC |
| Commit | 16`251, 252`255 | Reserved zero, commit-page CRC |

Record flags are rest qualified (bit 0), bottom qualified (1), manual lock (2)
and provisional endpoint (3). Sensor warning (4) is live status. Map, ADC
tuning and curve identity are independent of the firmware build. Incompatible
records remain on flash while the firmware shows a revalidation requirement.
The old store implementation used this range. Recognizable legacy data or
any unrecognized non-erased page protects the entire window against writes.
The scanner recognizes both `0xE339E339` and `0xFFFFFFFF` erased words.

The journal verifies both CRCs, slot and generation agreement, and all
endpoints. It selects the newest fully committed slot with wrap-safe comparison.
A new save rotates to a different slot and erases that slot's commit page,
erases its data page, writes and verifies data, then writes and verifies the
commit page. The previous committed slot is retained through all four
operations. An exact match skips physical writes. A torn unrecognizable
header can leave read access to the previous generation while the writer
protects the window.

The scheduler shares the existing slow-settings flash gate, pauses
acquisition around one page operation, waits for RGB DMA to be safe, and
restarts on a new observation window. A normal automatic save requires ten
minutes between checks, at least ten seconds of input inactivity and an
eight-count change or changed flags. Explicit saves wait for 250 ms of released
observations and report success after readback. A coalesced save snapshots
all keys when work starts. Each slot sees one erase of each page per reuse.
At the automatic-save ceiling, this is approximately 3,285 erases per page
per year. Expected service life still needs actual save-frequency and qualified
endurance measurements.

## Raw HID v1

Report size is 64 bytes. Request byte 0 is `0xA5`, byte 1 is version 1,
byte 2 is the operation, bytes 3`6 are a nonzero little-endian request ID,
and byte 7 is the key or page index when required. Set endpoints takes
`rest:u16` at byte 8 and `bottom:u16` at byte 10. Lock and Automatic take a
Boolean at byte 8; Automatic requires byte 7 to be zero. All unused
request bytes must be zero.

Response bytes 0`2 match the command, version and operation. Byte 3 is
status (0 OK, 1 malformed, 2 unsafe or unavailable in current state,
3 writes disabled or protected). Bytes 4`7 echo the request ID, bytes 8`11
report the latest committed generation and the payload begins at byte 12.

| Operation | Name | Response payload |
| --- | --- | --- |
| 0 | Capabilities | Key count, writable, minimum span u16, curve ID u16, maximum span u16 |
| 1 | Status | Guided, timeout, automatic, dirty, needs revalidation, discontinuities u32 |
| 2 | Key | Sensor index, then nine u16 fields: raw, logical, filtered, rest, bottom, span, noise, normalized travel, flags. Six u8 fields follow: curve distance, guided progress, dirty, armed, noise-derived distance floor, configured actuation. |
| 3 | Page | Start index, count, then up to six eight-byte records (`rest:u16, bottom:u16, flags:u16, progress:u8, dirty:u8`) |
| 4`8 | Start all, Start key, Cancel, Apply, Set endpoints | Status only |
| 9`12 | Lock, Reset key, Automatic, Save | Status only |
| 13 | Save status | State (0 idle, 1 waiting, 2 writing, 3 saved, 4 error, 5 protected), explicit save request ID u32 or 0 |

Guided progress values are 0 idle, 1 waiting for rest, 2 waiting for press,
3 candidate, 4 complete, 5 timed out and 6 invalid.

## Development backup and restore

When an authorized development flash session is planned, save the normal
Foundation application package and a separate 8,192-byte LinkE read of
`0x0801E000+0x2000`, along with each SHA-256. Record the installed mapping,
tuning and curve identity. The standard Foundation USB application update
keeps this range intact. External programmer plans must specify sector
erase, define independent BIN spans, and exclude the calibration window from
every ordinary application write. Sparse HEX alone cannot protect against
a programmer that erases a contiguous span or the whole chip.

Restore a calibration backup only in a reviewed, authorized operation with
a matched target and compatible format. Verify length and digest, program
only the aligned 8 KiB range beginning at `0x0801E000` with sector erase and
immediate readback comparison, and verify the adjoining application commit
and recovery spans. Never replace unverified factory, legacy or unknown
contents with an unrelated backup. Prefer the normal Foundation USB update
when restoring the P0 application. Its separately archived recovery image
can be programmed in the recovery span if necessary.

## Implementation scope

| Location | Changes |
| --- | --- |
| `port/libhmk/calibration.c`, `port/libhmk/include/he36_calibration.h` | New calibration state, fixed-point normalization, bank freshness, guided lifecycle, save coordination and HID dispatcher |
| `platform/ch32v305/calibration_journal.c` and `include/he36_calibration_journal.h` in the same platform | New journal decoder, serializer, rotation logic and fake-flash interfaces |
| `port/libhmk/analog.c`, `bsp/he36/sensor.c` and sensor header | Initialize calibration with physical mapping and tuning signatures, expose consumed generation, read each accepted bank |
| `libhmk src/matrix.c`, `src/layout.c`, `src/commands.c` and headers via `external/libhmk.patch` | Use calibrated matrix distance, replace the blocking calibration path in this variant, preserve shutdown/rearm and dispatch commands |
| `port/libhmk/settings.c`, `port/libhmk/led_config.c`, `platform/ch32v305/flash_settings.c` | Share the settings writer scheduler, add the temporary RGB overlay and bound the optional RAM-resident flash writer entry |
| `CMakeLists.txt`, `tools/build.ps1`, `linker/ch32v305rb.ld`, `tools/validate_elf.py`, `foundation/package.py` | Build switches and partition guards |
| `tests/test_calibration.c`, `tools/test.ps1` | Native behavior, arithmetic, protocol and fault-injection tests |
| `hmkconf src/lib/configurator/calibration`, `src/lib/libhmk/commands`, `src/lib/keyboard` | Adaptive Calibration panel, typed HID client and older firmware fallback |

The relevant firmware entry points are `he36_cal_init`, `he36_cal_bank`,
`he36_cal_sample`, `he36_cal_distance`, `he36_cal_command`, the guided lifecycle
and shared page service APIs, and `he36_cal_journal_*`. The specialized
variants of `matrix_recalibrate`, `matrix_scan_range`, `layout_task` and
`he36_settings_task` use these entry points. ADC ranks, bank ordering, sampling
time, clock, one-shot timer, interrupt ownership, USB descriptors, settings
layout and RGB peripherals retain their P0 definitions.

## Evidence and qualification

The supplied Foundation package and occupied spans were checked independently.
An authorized MCU read found the P0 application intact and all 2,048 words of
the calibration range erased (`0xE339E339`). The installed recovery matched an
older build. LinkE updated only the 15,424-byte resident recovery span and
verified it. A separate post-update read matched the latest recovery binary
and every byte of the original 128 KiB fast array. The LinkE tool's generic
128 KiB map warning was resolved for this span by the byte-for-byte check against
the packaged slow-flash recovery image. The pre- and post-update evidence is
in `.git/he36-foundation-calibration-readback.bin` and
`.git/he36-foundation-calibration-verified.bin`. No experimental application
was loaded.

The host suite covers clock and ADC control, scanner recovery, input ownership,
and the new calibration math, startup, drift, partial and full presses,
guidance, protocol, flash bounds, write interruption, corruption and rollover.
Both application variants produce separately validated Foundation images.
The reset, recovery and scanbench binaries match the P0 checksums. Both
CMake caches match the P0 feature options plus the two calibration switches.
The ELF and linker map place the writer core at `0x20000000` in `.ram_text`.
The assembled writer core has no calls outside SRAM. Only the audit ELF
exports the calibration writer. The Foundation manifest hashes matched and
both sparse HEX files omit the complete journal range.

| Application | Binary bytes | Change from P0 | Static SRAM | Static SRAM remaining |
| --- | ---: | ---: | ---: | ---: |
| P0 baseline | 70,044 | ` | 19,752 B | 4,824 B |
| Adaptive V1 | 78,468 | +8,424 B | 22,792 B | 1,784 B |
| Flash audit | 80,644 | +10,600 B | 23,292 B | 1,284 B |

The full firmware host run passed 68 Python tests and all C checks, including
244,486 shared checks, 333 scanner checks, and the adaptive calibration and
Foundation suites. The hmkconf Svelte checker reported zero errors and warnings.
The production build and the static site build both completed.

On-device qualification remains open for all 36 key positions including Fn,
Space and F5, switches held at cold boot, thermal/magnetic drift, multiple
held inputs, Rapid Trigger, RGB, suspend/resume, recovery entry and independent
displacement measurements. With a separately authorized writer trial, verify
fast-flash timing and readback, power loss during each journal phase, persistence
after full unplug, preservation during a USB update and contention with a
slow-flash save. Measure acquired and processed matrices per second, queue
occupancy and losses, ISR and foreground latency, and flash-induced pauses
against the P0 baseline. No V1 scan rate or mechanical accuracy is established
by source or build evidence.

## Design references

- Magnetic offsets and interference. [Wooting](https://wooting.io/post/when-magnets-mess-with-your-wooting)
- Sensor and calibration considerations. [Acheron MAGDA architecture](https://acheronproject.com/magda/architecture/) ` [Calibration](https://acheronproject.com/magda/calibration/) ` [Hardware design](https://acheronproject.com/magda/hardware_design/)
- Existing distance model and matrix behavior. [libhmk](https://github.com/peppapighs/libhmk)
- Data-before-metadata and wear rotation. [Zephyr NVS](https://docs.zephyrproject.org/latest/services/storage/nvs/nvs.html)
