# HE36 USB-P1 completion-aware keyboard transport

## Rollback and comparison baseline

The installed application matched `build-adaptive-calibration-v1` before the
upgrade work. LinkE readback validated the application commit and application
CRC. The separate requested comparison build, `build-calibration-flash-audit`,
was used for the completion-aware and feature-disabled builds. Both comparative
applications enable `HE36_CALIBRATION_FLASH_WRITES`, as requested.

All values below are SHA-256 fingerprints.

| Artifact | Size | SHA-256 |
| --- | ---: | --- |
| Installed Adaptive V1 application | 78,468 B | `3c44a4323dedaaee737df24da040ae1ed92b455f75787aecda9e0646aad0ed2e` |
| Installed application commit | 256 B | `5a34fb3000a0454a04225df39ffb24ca55f4dc0033e33da891a0e310ecde16d3` |
| Flash-audit application and rebuilt disabled application | 80,644 B | `1991a08729792847a493c224e8d64c9d21148a07aaafa266d77421516923a9f0` |
| Feature-disabled application commit | 256 B | `4dce42f68f9f843ad61718ea34bf013532af4cac94afcaa9d1137dd1937862b7` |
| USB-P1 application | 81,628 B | `1c65b3de4f8d2dbef013a50347d01aa8cc42c672b7c3317afab2b944d24bd45f` |
| USB-P1 application commit | 256 B | `4acd2b001f89bf91259999d81c1177e47db36ba302aee5814b2a3c9aa4efbb9f` |
| Resident and rebuilt Foundation recovery | 15,424 B | `d97e245da6f3020e3de6b5a3abb02a9855eb542985719b9d1122764eca34377a` |
| Installed and rebuilt reset stub | 8 B | `6ce2de1e7e7c238901ae1afb284db964cf2fa5cf37824bc96d7d1762aed356db` |
| Rebuilt scanbench | 11,088 B | `6ea431e053b907810943850f27c92201586f71d8871e9f3e8b89850482e1780b` |

The local rollback archive is `backup/he36-usb-p0-baseline.zip`, SHA-256
`f8f0c77ee1817d55689459500a9e8c37299ac119b6ffdce66f963b5cc6b84acf`.
It contains both baseline packages with BINs, ELFs, maps, commits, CMake
caches, original Ninja files and command lines, source across the three
checkouts, and individual SHA-256 hashes in `sha256.json`. Recorded base Git
revisions were HE36 `fb105b9bd187d0cc96bf9ae0001a0e79dc418cca`, libhmk
`1d2b2e2101fa4509700a24152d33335ddfda8240` and TinyUSB
`3af1bec1a9161ee8dec29487831f7ac7ade9e189`. The archive includes actual
working files and Git status so the base revisions are reproducibility
anchors even for modified files.

The flash backup covers `0x08000000`0x08077FFF` and contains separate
snapshots of the calibration, RGB and persistent settings regions. All 2,048
calibration words were erased (`0xE339E339`). Four settings journal records
passed their header and payload CRC checks. The programmer warned its
generic map stops at 128 KiB. The resident recovery matched the known BIN
byte for byte, and the settings CRCs independently checked the slow-array
settings readback. The LinkE was detected in RISC-V mode and performed
readback successfully. Independent LinkE restoration was reviewed against
the archived image and was not exercised with a write.

## Source changes and session rules

- `libhmk/src/hid.c` adds `keyboard_retire_transfer()`,
  `hid_keyboard_transport_reset()` and the strong
  `tud_hid_report_failed_cb()`. The feature branches in
  `hid_send_keyboard_report()`, `hid_init()`, `hid_reset_reports()` and
  `tud_hid_report_complete_cb()` implement the state machine. The shared
  completion callback checks length before reading the report ID.
- `libhmk/include/hid.h` declares the transport-reset hook, mirrored with
  the source changes in `external/libhmk.patch`.
- `src/usb/usb_session.c` calls the bookkeeping hook in
  `session_rebuild()` and `tud_umount_cb()`. Existing mount calls
  `hid_reset_reports()`. The recovery ladder and main loop retain the
  previous scheduling and decisions.
- `CMakeLists.txt` adds `HE36_USB_RELIABLE_KEYBOARD`, default OFF.
  `tools/build.ps1` exposes `-ReliableKeyboard`. The application alone
  gets the definition. `tests/test_usb_keyboard_transport.c` is built
  from `tools/test.ps1` against the actual libhmk HID sender.

The logical state remains `kb_report`. Foreground submission copies the
effective desired state to an immutable in-flight report. A rejected
submission leaves the current desired state eligible for another attempt.
A successful HID callback verifies its instance, mount status, report
size and payload before advancing the completed cache. Malformed,
unexpected or failed keyboard callbacks invalidate that cache. The
next foreground attempt uses current ownership. No callback submits the
next keyboard report or starts recovery.

Keyboard HID completion runs in `tud_task_ext()` through the class
dispatcher. The bundled HID class copies IN data and has no ISR transfer
callback. The USBHS IRQ/poll handler queues events. TinyUSB clears
endpoint busy in foreground dispatch immediately before the class
callback. A still-busy endpoint remains owned by TinyUSB regardless of
elapsed time. If it is ready while the application still has a snapshot
and the event queue is empty, a later service pass retries from the
current desired state. The application does not clear endpoint state or
change controller registers. This stage records failures, unexpected
completions, bad lengths, ready-without-completion and maximum retired
transfer age in debugger-visible static counters. The age counter uses
unsigned millisecond subtraction.

On bus reset, TinyUSB clears the configured state and its endpoint
mappings. Reconfiguration opens the IN endpoint at NAK. Existing DCD
service checks transfer status before reset/setup, and the foreground queue
is serviced before layout. Mount invalidates the old snapshot and gates the
first new report on an empty TinyUSB event queue. Unmount and rebuild
likewise discard the snapshot. During suspend the original TinyUSB
readiness gate remains authoritative. An outstanding report stays intact
until the stack releases it. P1 adds no dependency on an application resume
callback and does not change the DCD's existing resume behavior. Completion
events carry no session tag. Hardware enumeration and repeated reconnect
tests remain necessary to validate ordering on this controller.

Host input suppression forces a neutral report and keeps the neutral
barrier until a confirmed completion, even if suppression is lifted in
the meantime. An already-armed transfer may finish first. Guided
calibration, acquisition-fault and profile release/rearm logic retain
ownership. No stale desired press is queued for transport. P1 keeps
latest-state behavior, so a complete tap between report opportunities
may still be missed.

## Offline verification

- The full host run passed 68 Python tests, 244,486 core checks, 333 scanner
  checks, 59 flash-controller checks and the input ownership, RGB,
  calibration, recovery and dedicated transport tests. The fake TinyUSB
  test covers queued stale completion before new submission, reconnect
  with logical holds, busy and suspended transfers, retry after failure
  and rejection, malformed completions, suppression, modifiers, duplicate
  owners, RAW HID and shared HID continuations.
- The control application and its commit are byte-for-byte identical to
  the requested flash-audit baseline. The reset stub, recovery and scanbench
  are byte-identical across those builds and P1. Fourteen frozen target
  objects matched with debug sections removed, including USB descriptors,
  controller and TinyUSB sources, clock, startup, main loop, watcher and
  flash writer. The report descriptor format and endpoints are unchanged.
- `nm` shows one strong completion and one strong failure callback in
  P1. The disabled failure callback resolves to the TinyUSB weak default.
  Direct disassembly stack frames are 32 B in `hid_send_reports()` and
  16 B in each new keyboard callback and reset hook. The control sender
  frame was 16 B. Stack bounds remain `0x20006000`0x20007E00`
  (7,680 B), with static SRAM use increasing from 23,292 to 23,352 B
  (+60 B). The static region has 1,224 B free. Application size grew by
  984 B. Runtime stack watermark has not been measured.
- ELF program headers place all file-backed application segments, including
  initialized data and the SRAM writer load copy, between `0x08000100`
  and `0x0801DEFF`. The generated 256-byte commit independently matches its
  application's length, CRC and length complement. The app-only updater
  generates its own matching commit. The reset, calibration, recovery and
  persistent settings boundaries are unchanged.
- RGB rendering code and data are source-identical. The new transport
  state moves `key_matrix` by 60 B in SRAM, updating two instruction
  immediates in one slow-flash RGB page. The existing RGB installer may
  provision that page on first P1 boot or rollback. No calibration or
  settings regions are part of that installer.

## Hardware evidence and operator test

The installed Adaptive V1 replied to RAW HID. One approximately five-second
scan-telemetry observation measured 10,441 acquired and 9,152 processed
matrices/s, with about 1,500 acquisition-queue overflows/s and no recorded
DMA or synchronization errors in that window. These measurements belong to
the installed RAM-calibration build. Use the flash-audit control and P1 for
a matched performance comparison. Live P1 latency and reliability have yet
to be measured.

During USB-P0 the existing application entered Foundation Recovery and its
read-only INFO call returned `HE36`, protocol 1 and capacity 122,368 bytes.
No update was initiated.

1. Keep the rollback archive and LinkE available. Verify normal typing and
   hmkconf connection on the installed application. Run the existing
   `python tools/hmk_analog.py scan-telemetry --seconds 5` in matching
   conditions on the flash-audit control and candidate for the 2% limit.
2. In hmkconf, use **Settings ` Enter USB recovery**. On the recovery page
   choose the **HE36 Recovery** device and upload only the desired
   `he36_hmk.bin`. Start with the feature-disabled control for matched
   measurements and repeat with `build-usb-p1-completion-aware`. Wait for
   verified firmware before using **Restart keyboard**. Starting from an
   entry-only recovery session without an update requires a true power cycle
   to return to the installed application. Do not use a sparse Foundation
   HEX, a forced external erase, a standalone commit or a full install for this test.
3. Log at least 20 cold boots and 20 unplug/replug cycles, multiple warm
   resets, direct and hub connections, high-speed operation, and full speed
   if supported. Include Windows sleep and wake, recovery entry and return,
   and confirm normal enumeration and no unexpected resets.
4. Test all 36 keys, typing, NKRO, modifier combinations, rapid trigger,
   advanced keys, profile changes, guided calibration, configurator traffic,
   RGB and settings saving. During sustained typing or gaming, check for
   missed releases and stale presses after suppression or reconnection.
   Verify a calibration save completes and survives unplugging, and that
   it remains present after an application-only update. Measure alongside
   animated RGB/configurator load with flash-save intervals recorded separately.
5. On enumeration, stuck-key, reset or recovery regression, stop and restore
   the archived installed Adaptive V1 BIN through Foundation Recovery.
   Keep calibration and slow settings intact. If Recovery fails to enumerate,
   stop and use the archived layout to review a LinkE application-only repair
   before writing. Report the observations before starting P2.
