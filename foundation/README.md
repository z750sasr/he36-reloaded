# HE36 Foundation

Build offline with `./tools/build.ps1 -Foundation -BuildDir build-foundation`.
The build compiles the relocated application, a reset stub and the independent
recovery program. It checks the application and recovery ELF addresses and
emits a sparse LinkE package and a SHA-256 manifest in `build-foundation/artifacts`.

| First-install component | Address range, end exclusive | Artifact |
| --- | --- | --- |
| Permanent reset page | `0x08000000..0x08000100` | `he36_reset_stub.bin` |
| Replaceable application | `0x08000100..0x0801DF00` | `he36_hmk.bin` |
| Application commit page | `0x0801DF00..0x0801E000` | `he36_app_commit.bin` |
| Slow-flash recovery | `0x08020000..0x08030000` | `he36_recovery.bin` |

The 120 KiB fast-flash window contains the reset and commit pages. It leaves
119.5 KiB for the application. The configuration window at `0x0801E000` and
settings journal at `0x08074000` stay outside the erase ranges.
`he36_foundation.hex` holds these four spans and no bytes in the gaps.
A programmer must preserve the gaps during erase as well as programming.

## Initial LinkE deployment

The original ch32rv build reports a 128 KiB programming window. It rejects
addresses in slow flash. Run `python foundation/prepare_linke.py` to build a
separate tool from the pinned local source. It admits a single recovery BIN
at `0x08020000` with sector erase and readback, keeping the fail-closed
protection check. The original programmer remains available for the previous
firmware. See [the programmer review](../docs/FLASHING.md#programmer-review).

The WCH stub treats sparse HEX as one contiguous erase span. Use the split
BINs through `foundation/install.ps1 -Probe wchlink://SERIAL` to verify the
install plan and hashes offline. For a reviewed package in another build
folder, use `-BuildDir build-name` (the LinkE helper remains the reviewed
`build-foundation` tool). With an explicitly authorized target and
after reviewing the plan, adding `-Program` uses the LinkE to program and
read back the four spans in order. The installer stops on the first failure.
It writes recovery before the reset page and the commit page last. The
LinkE reported sector-only programming and matching readback for all four
Foundation spans on this board, including 13,636 bytes at 0x08020000.
That commissioning run left post-write reset disabled. Cold boot and
USB recovery behavior still need hardware testing.
Keep the LinkE available until cold boot, USB entry, power-cycle exit,
an interrupted update and an end-to-end replacement have passed.

## USB updates after commissioning

Choose **Settings > Enter USB recovery** in hmkconf. Recovery enumerates
as a separate vendor HID device, `1209:0002` (private test PID). Open
the recovery page, select that device and install the Foundation
application BIN linked at `0x08000100`. The updater rejects legacy
BINs and writes the application pages and commit page only.

Recovery erases and verifies the commit page before changing application
data. It accepts strictly sequential chunks, checks page writes and
verifies the whole application CRC and Foundation header before committing.
Reset enters recovery when the application is invalid or incomplete.
Power removal exits a requested recovery session if a valid application
is available. An invalid application keeps the recovery device available
for retry. The CRC detects corruption. Use build artifacts you trust.

Recovery USB revision `0x0101` waits before attaching the USB controller
and uses advancing USB frames to clear stale suspend state. On the HE36,
Windows accepted the original INFO write but received no response.
After programming 13,664 bytes at `0x08020000` with sector erase and
matching readback, the new revision returned the expected HE36 INFO
signature, protocol version and application capacity. This test sends
only INFO. It does not exercise a WebHID application write.

The custom updater uses the controller's SRAM-resident page writer.
The protocol, bounds, retry after interruption and CRC rejection are
covered by host tests. Slow-flash startup, page writes on this board and
re-enumeration still require hardware qualification.

### RGB browser-update build

Build with `./tools/build.ps1 -Foundation -RgbEffects -BuildDir build-scan-fx-restart`.
In [hmkconf recovery](http://127.0.0.1:5173/recovery), select **HE36 Recovery**
and upload `build-scan-fx-restart/artifacts/he36_hmk.bin`. Wait for **Firmware
verified**. Recovery revision `0x0102` offers **Restart keyboard**. Recovery
revision `0x0101` requires a USB replug. Reconnect in hmkconf and open **Lighting**.
The new application fixes the dispatch of key and lightbar palette reads and
writes, which the five-profile release sent to the profile-name handler.

The restart command lives in `he36_recovery.bin` at `0x08020000`. An existing
recovery installation needs the revised resident recovery image provisioned
once via LinkE. The browser application upload writes the application only.

Recovery writes the fast application and its commit page using the existing
protocol. On the first application boot, the firmware compares its bundled
effect code with the copy at `0x08030000` and replaces and verifies any
different pages before enabling effects. Matching pages skip erase and
programming. A subsequent cold boot repairs an interrupted installation.
A programming failure or watchdog reset during installation leaves custom
palettes available. The browser displays effect availability after connecting
to the normal keyboard. The reset page, USB recovery program, and settings
journal are outside both update spans.

An existing settings record loads with the saved base and Fn key colors,
lightbar colors, mappings, and calibration. The new fields start with
Custom colors and 100% brightness. The new build uses the larger journal
record the next time you select **Save to keyboard**. The five-profile build
commits in two new slots at `0x0806C000..0x08074000`. The previous firmware
can use the earlier journal at `0x08074000..0x08078000`. The new firmware
prefers its own valid record and uses the legacy slots for first migration.

### Comparing Profile 5

**Profiles** allows renaming and activating any of the five profiles.
**Save to keyboard** keeps the name and config on the device. Once
Profile 5 is saved and active, the firmware reads its keymap, actuation,
and advanced settings directly from the committed slow-flash copy. Editing
those settings uses the RAM draft until the next successful Save. Profiles
1–4 use RAM for those reads. **Calibration → Active key configuration**
shows the current source. The firmware continues to use RAM for live key
states, lighting palettes, and the frame buffer.

Enable **Suppress host input** on **Calibration** before trying a low
actuation setting. The firmware sends the neutral reports needed to release
held host inputs and suppresses subsequent keyboard, mouse, media, system,
and XInput activity. Hall scanning and configurator commands continue.
Toggle the switch again to resume. A reboot clears the switch.

See [Writing RGB effects in C](RGB_EFFECTS.md) for the renderer, preset
mapping, and a worked example.

[WCH flash SDK example](https://github.com/openwch/ch32v307/blob/main/EVT/EXAM/USB/USBHS/DEVICE/MSC_U-Disk/User/Internal_Flash.c)
[Recovery test PID](https://pid.codes/1209/0002/)

## Scan and calibration

The RGB Foundation build uses the HE30 v0.28 fast path's ADC timing of
12 MHz and 7.5 sample clocks per conversion. A 12-channel pass takes 20 us.
The HE36 keeps continuous circular DMA and rejects a pass when any of its
samples might have landed inside the 12 us mux settle window. Filtering
and actuation run once per fresh bank, with a 1/8 filter weight per sample.
Two passes per bank would yield about 8,333 full scans/s before firmware
overhead. Actual timing varies with DMA phase and loop work. Confirm sustained
rate and stable travel across the 36 keys on hardware. hmkconf reads live ADC
at up to 2 Hz and requests full-scan statistics once every two seconds.

Calibration accepts a fixed rest-to-bottom-out span per key in physical ADC
counts. Zero enables automatic calibration for the selected key. Apply
updates a key immediately and Save to keyboard commits the journal.
The Foundation app recognizes older thresholds and preserves manual ones
during recalibration and Save Current Threshold. Manual spans use a marker
bit in the existing field. Clear and save manual spans before going back
to a legacy build that does not understand that marker.
