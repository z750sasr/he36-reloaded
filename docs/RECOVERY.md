# Recovery

> **Recovery is specific to the device and image.** This document does
> not authorize a debugger read, reset, flash, erase, bootloader operation, or
> power cycle. Earlier recovery notes contained unsafe and prohibited recipes;
> those have been removed. Do not use a historical command, backup, or tool as a
> substitute for an image-specific plan and explicit authorization for the exact
> operation in the current session.
>
> Never touch option bytes, read protection, the SRAM-code split, or the WCH
> system bootloader. Persistence is opt-in for the qualification candidate. The legacy
> `he36_flashprobe` is quarantined; historical binaries remain in build folders
> and must not be loaded.

## Before any future recovery action

A recovery action is blocked until an operator-approved plan has been reviewed
for the current device and session. At minimum it must identify:

- the exact target and failure state, plus the precise action to be taken;
- the image filename, byte length, and independently verified SHA-256 digest;
- the allowed address range and confirmation that settings/reserved regions,
  option bytes, read protection, and prohibited boot facilities are untouched;
- the recovery image and its independent integrity evidence;
- how the result will be verified without conflating programmer status with boot,
  enumeration, or functional evidence; and
- the stop conditions and safe response to a failed or ambiguous result.

No generic recovery ladder is approved. Do not infer approval from the existence
of `tools/flash.ps1`, `tools/restore_kbd.ps1`, a backup file, a past operation, or
a successful programmer return code. `tools/restore_kbd.ps1` is intentionally
disabled; `tools/flash.ps1` is an integrity guard only, not a safety boundary or
authorization mechanism.

## Rollback for the pinned HE36 settings candidate

If candidate readback matches but cold USB enumeration, basic typing, or
onboard save fails, stop the experiment and record the exact symptom. The
selected recovery image is `backup/he36_kbd-flashed-lighting-fix.bin`, 21,956
bytes, SHA-256
`e1c93b3d5b90c8933d4ed4f7826ce07b1f801ef608895072e97d9e563e5ce510`.
The historical operator LED confirmation is tied to those exact bytes in
[PROGRESS.md](PROGRESS.md#persistence-erased-pattern-correction-store-host-simulation-hardware-unqualified).
The ROM and the settings journal are outside the rollback write.

For a separately authorized rollback on the same physically identified target,
substitute the rollback image identity in the [commissioning preflight](FLASHING.md#preflight-and-write).
Use the same pinned programmer, selected probe, readback, and sector-only
write, with erase span `[0x08000000, 0x08005600)`. Require matching readback and
then detach the probe, remove all target power, and verify USB enumeration,
typing and LEDs. A failure to attach, an unexpected identity or protection
status, or ambiguous readback is a stop condition. If the failed candidate
operation left the link state unknown, stop and diagnose before deciding
whether to attempt rollback. There is no automatic recovery retry.

## Preserved images and evidence

Recovery backups are retained for forensic reference, not as automatically
approved restore images:

- `backup/he36_kbd-flashed-lighting-fix.bin` — SHA-256
  `e1c93b3d5b90c8933d4ed4f7826ce07b1f801ef608895072e97d9e563e5ce510`.
- `backup/he36_kbd-verified.bin` — SHA-256
  `36e55113d21eefece97be83fad7c1e8aaf6c71239e00b48db46d185f62e699e4`.

The latest recorded `he36_hmk` write was accepted by the programmer, but boot,
USB enumeration, rapid key-input behavior, watchdog recovery, and lighting still
need independent operator confirmation. Do not treat that write result as proof
of device state. See [PROGRESS.md](PROGRESS.md) and
[VALIDATION_REPORT.md](VALIDATION_REPORT.md) for evidence grades and outstanding
gates.
