# Flashing and device observation

> **No device action is authorized by this document.** In this project, any
> debugger read, reset, flash, erase, or physical power-cycle test requires
> explicit authorization for the exact action and target in the current session.
> Earlier authorization does not carry forward. There is currently no approved
> generic deployment or recovery procedure; see [RECOVERY.md](RECOVERY.md).

## Current restrictions

The default HE36 firmware is RAM-backed. The opt-in `he36_hmk` persistence
candidate uses a separate slow-flash journal. It passes host and image-layout
checks. Controller behavior, USB and scan activity during save, and cold
retention still require physical acceptance. See [candidate details](#he36-settings-candidate).

- Do not touch option bytes, read protection, the SRAM-code split, or the WCH
  system bootloader. Do not perform mass erase.
- The legacy `he36_flashprobe` remains quarantined.
- `tools/flash.ps1` is an integrity guard, not an authorization or security
  boundary. It requires the exact expected SHA-256, hashes the bytes it reads,
  gives OpenOCD a temporary copy of those bytes, and rejects probe-named images
  plus two audited legacy probe digests. Direct loaders can bypass it.
- `tools/restore_kbd.ps1` is disabled and exits nonzero without reading the
  backup or invoking a device tool. Preserved images are evidence, not approved
  restore choices.
- `tools/read_state.py`, `tools/status.ps1`, and `tools/revive.ps1` are retired
  fail-closed stubs; they perform no device reads or recovery actions. Do not
  treat historical mentions as current workflows.
- `tools/replug_check.ps1` is a historical hardware workflow and is not an
  approved acceptance procedure. Its former sequence has been retired; any new
  USB acceptance needs a new reviewed plan and exact current-session
  authorization.

## HE36 settings candidate

This is the first commissioning procedure for the CH32V305RBT6 HE36 Reloaded
keyboard. It covers one application-only firmware write and a cold-start check.
The target is the HE36 board whose application USB VID/PID is `1209:0001`,
connected through its WCH-LinkE in RISC-V mode. Identify the physical PCB and
trace the probe cable before selecting the probe. The VID/PID alone is shared
by project images.

### ADC timing test candidate (offline only)

`build-adc-testing/artifacts/he36_hmk.bin` is an experimental Foundation/RGB-effects image with the configurator-gated ADC sample-time and bank-settle controls. It is 54,320 bytes; SHA-256 `b69f44910e7032385ecac3fe5e285b8d9d64846a854a9f1ccf84626ea9923067`. The image is structurally validated, fits below the reserved `0x0801E000` configuration window, and has not been installed or measured on hardware. Its ADC test bounds (sample code 0–7, settle 1–500 µs) are experimental, not qualified calibration values. Do not flash or save settings without separate authorization under this document's device-operation rules.

Updated configurator source is in `C:\GitHub\hmkconf`; its `npm run check`, `npm run build`, and changed-file Prettier check passed. Changes add the ADC timing controls and a configurator-only pause for live ADC snapshots. The UI requires an explicit Save and manual restart; it does not reboot the keyboard.

### Images and erase bounds

All end addresses below are exclusive. This procedure erases only the
256-byte pages that the selected image covers.

| Purpose | File | Bytes | SHA-256 | Image end | Erase end |
| --- | --- | ---: | --- | --- | --- |
| Profile switcher and keyboard-priority settings candidate | `build-keyboard-priority/artifacts/he36_hmk.bin` | 44,448 | `5d7a46fccdca24d7452b464379d5b88b74179821a06fa2479c068ced47874aa8` | `0x0800ADA0` | `0x0800AE00` |
| Commission fast scan and adjustable USB polling | `build-fast-polling/artifacts/he36_hmk.bin` | 44,136 | `15a5e24162e219994eb04929f690b2abf14c7f0e9f11e3d50fd5b14dafd3ae8f` | `0x0800AC68` | `0x0800AD00` |
| Commission layer RGB and mouse movement | `build-layer-rgb/artifacts/he36_hmk.bin` | 43,480 | `fe46ba7dc3f76bbb4b76e6f8e52e02829c8bb25338d49a5e0a546b21d069fb3d` | `0x0800A9D8` | `0x0800AA00` |
| Earlier settings candidate | `build-persistent/artifacts/he36_hmk.bin` | 42,140 | `dcf2f66f41e71246d73c9b05cc7044dba0d06fb474dfcc34b745edf7b0dd9062` | `0x0800A49C` | `0x0800A500` |
| Recover basic keyboard operation | `backup/he36_kbd-flashed-lighting-fix.bin` | 21,956 | `e1c93b3d5b90c8933d4ed4f7826ce07b1f801ef608895072e97d9e563e5ce510` | `0x080055C4` | `0x08005600` |

All start at `0x08000000`. The new candidate passed ELF validation and matches its
manifest. The rollback hash matches the preserved image associated with
operator-observed keyboard and LED operation. Timing and cold boot through this
new programmer path are untested. The rollback restores basic keyboard operation
and has no libhmk configurator. See [recovery](RECOVERY.md) for how to select it.

Preserve the old reserved window at `0x0801E000` through `0x0801FFFF` and the A/B
journal at `0x08074000` through `0x08077FFF`. Leave option bytes, read protection,
the SRAM-code split, and the ROM bootloader alone. Export any important profiles
from the currently working configurator before attaching the probe.

### Programmer review

Use the locally built `ch32rv 0.35.7` executable below, based on upstream
`a450751097020cdffe6b4326b738655efc2e98e7`. Its only source change makes the
automatic protection handling fail unless the probe reports status `0x02`
(unprotected). An offline protocol replay verified protected and unknown
responses are refused without sending an unprotect command. The patch is in
`build-persistent/tools/ch32rv-source/crates/wchlink/src/probe.rs` and is visible
with `git diff` inside that checkout.

The pinned CLI's `--erase sector` branch for WCH-LinkE family `0x06` sends the
page-aligned image span to the CH32V30x stub. The stub erases the request's
256-byte pages. The upstream driver documents measurements for this path on
CH32V307 and uses the same stub for CH32V305. The command resets and halts the
target before running the stub. `--reset none` skips the separate post-write
reset, so verify boot by removing the probe and cold-plugging the keyboard.
[Sector policy](https://github.com/ch32-riscv-ug/ch32rv/blob/v0.35.7/cli/src/cmd_flash.rs)
[CH32V30x stub evidence](https://github.com/ch32-riscv-ug/ch32rv/blob/v0.35.7/crates/flash/src/erase_plan.rs)

The installed WCH OpenOCD `wch-riscv.cfg` selects `wch_riscv`. Its exact
executable (SHA-256
`1692f409daf68181bb50a0a6f45da5a7301f3614ce6be08e01e45fe32a9fae2b`) binds
`_ch32vx_erase` at `0x43C5E5`, which ignores the sector bounds and calls
`_wlink_erase` at `0x42E34E` with the whole-chip erase frame. Keep
`tools/flash.ps1`, which requests that erase path, out of this procedure.
[WCH-Link erase frame](https://github.com/ch32-riscv-ug/ch32rv/blob/v0.35.7/crates/wchlink/wch-protocols/wchlink-commands.csv)

### Preflight and write

From `C:\GitHub\he36_reloaded`, run this preflight first. It reads local files
only. For a separately selected fast-scan test or rollback, use the file,
length, and hash from its row in place of the defaults below.

```powershell
$programmer = './build-persistent/tools/ch32rv-source/target/release/ch32rv.exe'
$image = './build-layer-rgb/artifacts/he36_hmk.bin'
if ((Get-FileHash -LiteralPath $programmer -Algorithm SHA256 -ErrorAction Stop).Hash -ne
    '080df0d19703928b74c8d729a59640bd015b69cd98457b2e0e0fd5d44f7a97f1') { throw 'Programmer digest mismatch' }
if ((Get-Item -LiteralPath $image -ErrorAction Stop).Length -ne 43480 -or
    (Get-FileHash -LiteralPath $image -Algorithm SHA256 -ErrorAction Stop).Hash -ne
    'fe46ba7dc3f76bbb4b76e6f8e52e02829c8bb25338d49a5e0a546b21d069fb3d') {
    throw 'Image identity mismatch'
}
```

Use `& $programmer target list` to find the WCH-LinkE selector. Set `$probe` to
that exact selector after checking the physical connection. Then run the write
from the same PowerShell session.

```powershell
$probe = Read-Host 'Enter the exact WCH-LinkE probe selector'
if ($probe -notmatch '^wchlink://[^/]+$|^1a86:8010:[^:]+$') {
    throw 'Select the identified WCH-LinkE in RISC-V mode'
}
& $programmer flash $image --probe $probe --chip CH32V305RBT6 --format bin --at 0x08000000 --erase sector --verify readback --reset none
if ($LASTEXITCODE -ne 0) { throw "Programming or readback failed ($LASTEXITCODE)" }
```

Save the output. Proceed to cold boot only after successful readback. Stop on
a target mismatch, protection refusal, link loss, timeout, or readback mismatch.
Record the error and follow [recovery](RECOVERY.md) before attempting another
write. The upstream CLI rejects `flash --dry-run`. The pinned programmer has
reported sector erase and matching readback for the earlier settings and
layer-RGB candidates. The fast-scan candidate has not been programmed.

### Commissioning checks

1. After matching readback, detach the probe and remove all keyboard power.
   Reconnect USB, confirm enumeration, and check typing and both LED zones
   before issuing Save. If this fails, stop and use the recovery decision below.
2. Start local hmkconf with `npm run dev` in `C:/GitHub/hmkconf` and open
   [localhost:5173](http://localhost:5173/) in desktop Edge or Chrome. Set distinctive
   values in two profiles, including a remap or advanced key, a sensitivity
   setting, calibration if captured, and both RGB zones. Click **Save to
   keyboard** once and record the result and latency. Require confirmation
   within the configurator's eight-second wait and no disconnect, reset, stuck
   key, or loss of typing after confirmation. Temporary report latency during
   the flash operation must be measured before release.
3. Fully remove keyboard power again, reconnect, and compare the saved settings
   and current profile. If testing XInput, enable it, save, then restart and
   verify gamepad input separately. Stop at the first unexplained mismatch or
   Save error. Intentional interrupted writes and the 1,000 true power-off
   cycles are later qualification tests.
4. In **Lighting**, set different colors on the same key in Fn1 and Fn2.
   Verify hold, release, and simultaneous Fn priority per profile. In **Remap**
   assign the four Mouse Move bindings and test hold, release, and both speed
   limits. In **Calibration**, capture the full scan rate at idle and with RGB
   and input active and check that filtered ADC readings fall during a press.
5. For the fast-scan candidate, verify at least 4,000 full scans per second
   and compare stable rest and travel readings on all 36 keys. Change the
   polling rate in Settings, save and restart. Confirm the active interval
   and measure host polling at the supported link speed. See
   [fast-scan timing](SENSORS.md#fast-scan-candidate).

### Settings design review

The two 8 KiB slots use a dedicated 256-byte header page, a 32-byte header
(format, lengths, modular sequence, commit marker, metadata and payload CRCs),
and up to 7,936 payload bytes. The inactive slot is erased one page at a time.
Payload is verified before the header is committed and read back. A changed
setting cancels an in-progress save. Boot uses the newest valid record, or
defaults when no compatible record is present, with no boot-time erase.
The new image accepts both its expanded settings record and the earlier
base-only record with the same configuration size. The first explicit Save
writes the expanded record. Old firmware only recognizes the old record;
later saves may overwrite that older slot. Unknown lengths and formats still
require reconfiguration. Booting the basic-keyboard rollback
leaves the journal in place. Factory changes require an explicit Save to write
them to the journal, and the existing libhmk factory reset does not reset the
separate RGB palettes.

WCH documents 256-byte fast pages, separate WRBSY/BSY flags, and a 60 MHz
maximum flash operation clock. The candidate lowers HCLK to at most 36 MHz,
executes the writer from SRAM, and checks controller completion and readback.
USB and scan loops run between operations, with at least 2 ms between page
operations, and the writer waits for LED transmission to finish. A stuck busy
state relies on the watchdog. Real silicon timing, longest input/USB gap and
recovery still need commissioning evidence. Host tests covered torn pages,
CRC rejection, reload, and cancellation at the journal layer. The older
fake-register tests exercise the separate legacy controller implementation.
[WCH flash specifications](https://ch32-riscv-ug.github.io/CH32V307/datasheet_en/CH32V20x_30xDS0.PDF)
[WCH reference manual, chapter 32](https://static.chipdip.ru/lib/820/DOC059820997.pdf)

## Interpreting old evidence

Historical records in `docs/PROGRESS.md` and `docs/DECISIONS.md` preserve
previous observations and programmer output. They are not current authorization
or a generic runbook. `HE36_WRITE rc=0` means only that the programmer reported
write success; `HE36_RUN rc=0` means only that resume was accepted. Neither
proves the image booted, enumerated, scanned, typed, or operated LEDs correctly.

An earlier RAM-only `he36_hmk` artifact is 38,308 bytes with SHA-256
`4c48ad2cb673a95da010b6fba151f49d110ecf8fedd500a8e63864059cdf1228`. The prior
programmer write/start were accepted, but independent confirmation of cold boot,
USB enumeration, rapid key behavior, watchdog recovery, and lighting remains
outstanding. Do not infer the device's current state from that artifact or the
programmer return code.

## Safe work available without hardware

Host tests and clean builds do not access the keyboard. Use `tools/test.ps1` and
`tools/build.ps1` only for host/build verification. Static ELF validation,
source guards, test results, and image hashes are software evidence only; they
do not substitute for independently authorized hardware acceptance.

## Foundation first install and USB recovery

The [Foundation package](../foundation/README.md) is a separate build with
a reset stub, a relocated application and recovery in slow flash.
Use its separate, manifest-checked LinkE installer. The existing programmer
rejects slow flash and the WCH stub's contiguous span would erase the gaps
in the sparse HEX. The recovery README lists the ranges and commissioning
gates for initial installation.
