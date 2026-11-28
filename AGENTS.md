# Rules for automated contributors

This repository is a firmware project for a keyboard whose **OEM firmware is
gone**: the stock image was overwritten and is not recoverable, so this tree is
the firmware. Historical project notes report that the board booted, scanned its Hall sensors,
lit both LED chains, and later accepted keyboard input. Current state is not
established by those records. A wrong guess does not fail a test; it can destroy
hardware or cost another thermal cycle on the bench. Read this before editing.

## 1. Facts have grades

Every hardware claim in the docs carries one of these:

- **verified** — read from a datasheet, a chip-ID/ESIG read, or measured on this
  board by the operator.
- **probable** — derived from the HE30 v0.28 sources or earlier tracing of the
  related HE30 PCB. Treat as a hypothesis with a citation.
- **unknown** — documented role, no trustworthy assignment.

Never promote a claim to "verified" without an artefact (a measurement, a log, a
datasheet page) referenced next to it. Never invent a pin, a part number, a
timing or a measurement result.

## 2. Hardware operations require exact current-session authorization

- **Do not read, reset, flash, erase, or power-cycle the keyboard** unless the
  operator explicitly authorized that exact action in the current session. A
  prior authorization does not carry forward. No device operations are authorized
  by this repository's documentation or tool wrappers.
- Do not touch option bytes, read protection, the SRAM-code split, or the WCH
  system bootloader.
- New firmware must not drive a pin whose function is unverified. Reset state
  (input floating) is the safe default; keep it.
- Anything that writes to flash (config records, calibration) needs its own
  review and a documented recovery path, and it may only ever write at or above
  `0x0801E000` (the reserved settings window). The current `he36_flash_*` API
  rejects addresses below that boundary; this software guard is not authorization
  or a security boundary.
- Flash *persistence* is not yet trusted on this board. Prior write/readback
  observations are historical only; production-store host testing and hardware
  qualification remain open. Shipping settings stay RAM-backed and no shipping
  image calls the store.

## 2a. Historical debug-link observations — not an operating procedure

The following were measured on this board on 2026-11-25. They are historical
observations only, not current authorization or instructions. Debugger access
requires exact current-session approval and a separately reviewed plan.

- Historical debugger notes reported that a halted core or failed start can
  leave USB unavailable; these observations are not current device-state
  evidence.
- `reset halt`, PC writes, `resume`, and `tools/revive.ps1` appeared in retired
  notes. Do not execute those sequences from project documentation; no generic
  read/revive procedure is currently approved.
- Historical observations found debugger reads could stop the core and that a
  subsequent start request might be ignored. These are not permission or
  instructions to reproduce the behavior. The old `tools/status.ps1`,
  `tools/read_state.py`, and `tools/revive.ps1` workflows are retired; do not
  invoke them based on historical notes. No generic read/revive sequence is
  approved.
- Historical operator reports said the keyboard was bus-powered, enumerated,
  and typed without the debugger attached. The link may also supply 3V3. These
  reports do not establish the current board state.
- A debugger-touched start is not evidence of cold-start behavior. Do not perform
  a power cycle or debugger sequence without exact current-session approval.

Historical clock finding: an `HE36_CLOCK_USE_HSE=ON` image was reported to come
up dark and not enumerate. The documented default remains HSI; no HSE hardware
experiment is authorized by this note.

## 2b. Historical USB recovery design notes — not an acceptance procedure

The following design notes describe earlier requirements and implementation
choices. They do not authorize unplug/replug tests or other device operations.
See [docs/USB.md](docs/USB.md) for the current historical-evidence warning.

- **Never assume unplugging resets the chip.** On this bench the board is
  bus-powered, so a replug usually does reset it - which is exactly why the
  defect that started this work was intermittent: when the rail does not sag
  (a very short unplug, a hub that holds VBUS, the debug link attached) the
  firmware keeps running with a USB stack the host has already forgotten.
- **`tud_disconnect()`/`tud_connect()` do nothing on this port.** The WCH USBHS
  DCD has no `dcd_disconnect`/`dcd_connect`. A real detach is
  `he36_usbhs_pullup(0)` - `USBHSD->CONTROL` bit 4, the D+ pull-up.
- **Recovery must stay bounded.** No action before the first host frame has been
  seen; a fixed five-attempt budget; a chip reset restarts the budget. A keyboard
  on a charger must sit there doing nothing forever, not reset itself in a loop.
- **Suspend is not a replug.** A host that suspends an idle keyboard stops
  sending frames. `tud_suspend_cb` must keep the recovery path quiet, and frame
  progress must clear the suspend state (this DCD never reports a resume). This
  port has no remote wake-up (`dcd_remote_wakeup()` is empty), so there is no
  way to probe a suspended host - which is why the veto has to be total, even
  though it means a host that silently drops the port is not recovered while it
  is suspended.
- **Frames without a device is a separate failure.** When the host keeps sending
  frames but never configures us, the answer is a rebuild after 3 s, capped at
  three (D-034); a detach would be wrong there, because the host is present and
  only our half of the conversation is broken. `mounted` must never veto the
  silence ladder: TinyUSB keeps the configured flag until the next bus reset.
- **Keep the decisions pure.** `src/usb/usb_watch.c` takes a millisecond count,
  a frame number and a suspend flag and returns one action; it has no hardware
  and no TinyUSB in it, so every timing rule is host-tested. Change the ladder
  there, in `tests/test_usb_watch.c`, and only then in `usb_session.c`.
- **A polled controller has a service deadline.** Every blocking wait in the
  main loop is a hole in USB service, and at high speed an unanswered control
  transfer is a host timeout, not a retry: Windows reports "Unknown USB Device
  (Device Descriptor Request Failed)" and the keyboard is simply not there, with
  `FRAME_NO` still advancing and `DEV_AD` set. That was the real cause of the
  intermittent "dead keyboard" (D-036). `he36_pump()` exists for exactly this:
  `he36_delay_us()` and `led_spi_send()` call it, and any new blocking loop in
  the hot path must too. Two milliseconds is far too long; a few microseconds is
  fine. Never call `he36_usbhs_poll()` before `tusb_init()` — the pump pointer
  is deliberately null until then.
- **Historical LED-rail hypothesis only.** Past notes proposed that the strip
  supply could dip independently and used `led_frames` mailbox reads to
  investigate. Those reads are not approved and can affect execution. The 2 s
  unchanged-frame resend is a software design choice; it does not establish the
  present device state or prove an electrical cause.
- **Historical measurement notes only.** Mailbox `usb[4]` and `usbhs[4]` were
  used for replug diagnostics. The former `tools/replug_check.ps1` script could
  flash, read debugger telemetry, and require repeated physical unplug/replug
  actions. It is not an approved current acceptance procedure. Do not run it
  unless every action has current-session exact authorization and a reviewed
  image-specific plan.

## 2c. Historical cold-start findings — not an acceptance procedure

**Historical startup correction (D-042):** the former reset JAL stayed in the
low flash alias, breaking PC-relative gp/sp/data setup before C. A later absolute
reset trampoline was reported to fix that defect; one operator power-cycle
confirmation is recorded in PROGRESS. This does not authorize repeating the
test or establish current device state. Repeated power-cycle and full-key
validation remain open.
Do not treat the USB/watchdog explanations below as a proven root cause of
power-cycle failure. A low PC alone does not prove execution of the ROM loader.

Historical startup notes describe cold-plug behavior and a recovery ladder.
These implementation notes are not instructions to access or power-cycle the
device.

- **A debugger reset is not a power cycle.** Historical notes distinguish
  debugger resets from true power removal, but do not specify a procedure.
  Startup claims must identify the evidence type; do not infer cold-start
  behavior from build or programmer results.
- **Never let a one-shot analogue probe decide a power-up.** The crystal, the LSI
  and the USB PHY PLL are physical parts with start-up times, and a cold one is
  slower than a warm one. Every probe has a bounded wait, a recorded fallback
  (bit in `clock_flags`) and a retry from the main loop; a latched failure is a
  brick.
- **A pull-up dip has to look like a cable removal.** Measured: 60 ms dips and a
  full device-stack rebuild left a host-disabled port dead for 67 s, while a 2 s
  hold - the same state - came back. Use
  `HE36_USB_SESSION_COLD_DETACH_MS` before a host has spoken.
- **Prove the wire, not the register.** `USB_SUSPEND[5:4]` is the D+/D- line
  state: SE0 with the pull-up down is a real detach, J means the host never saw
  one. The samples are in `boot_actions` bits 26..29, so "the host ignored us"
  and "we never detached" are distinguishable without a scope.
- **A recovery budget that a reset can reset is a reset loop.** Counters that
  bound retries live in `.noinit` (`boot_reboots`), never in `.bss`.
- Watchdog behavior and cable recovery remain device-level acceptance items;
  source and host tests do not prove hardware operation. No debug read, reset,
  flash, erase, or physical power-cycle procedure is currently approved.
## 3. Memory architecture

The CH32V305RBT6 has two flash arrays behind one address space, and they are not
equally fast. Measured on this board (tick counter at 18 MHz, probe
`he36_flashprobe`): data reads from the array at `0x08020000` are **8.97x** slower
than from the array at `0x08000000`, and instruction fetch is **8.20x** slower.

Therefore:

- `0x08000000`-`0x0801DFFF` (120 KiB) is **fast flash** and holds the entire
  latency-critical path: scan ISR, ADC pass, filtering, Rapid Trigger, HID report
  assembly, USB polling, and every constant they read.
- `0x0801E000`-`0x0801FFFF` (8 KiB) is the **settings window**. Reserved, empty,
  and off limits to the code image (linker assert + validator + driver check).
- `0x08020000`-`0x08077FFF` (352 KiB) is **slow flash**, for settings records,
  user profiles, bulk assets and genuinely cold code. Nothing is moved there to
  save space while fast flash has room: `tools/memory_report.py` reports the
  remaining room on every build.
- Hot configuration and calibration are cached in SRAM; the slow array is read
  when a setting changes, never per keystroke.
- Each build writes `build/artifacts/<image>-memory.md` and keeps the linker map
  next to it. A change that moves code between the arrays must show up there.

Do not re-tune this by feel. The numbers above are measurements; the policy is
recorded in [docs/DECISIONS.md](docs/DECISIONS.md) and the layout in
[docs/MEMORY_MAP.md](docs/MEMORY_MAP.md).

## 4. Build and test gates

Before claiming a source change works, use only the offline build and host-test
gates:

```powershell
./tools/build.ps1 -Clean     # configure + compile + link + validate + host tests
./tools/build.ps1 -DiagUart  # compile/validation gate only
./tools/test.ps1             # host tests only
```

These commands do not authorize device work. There is no approved generic
deployment, readback, or recovery procedure. Any debugger read, reset, flash,
erase, or physical power-cycle test requires exact-action authorization in the
current session and a separately reviewed, image-specific plan. See
[docs/FLASHING.md](docs/FLASHING.md) and [docs/RECOVERY.md](docs/RECOVERY.md).

The ELF validator (`tools/validate_elf.py`) is part of the build. If it fails,
the layout is wrong; fix the code or the linker script, never the checks.

## 5. Style

- C11, freestanding, no RTOS, no dynamic allocation, no recursion in ISRs.
- Every module gets a header in `<module>/include/`, prototypes only there.
- Static allocation only; all buffers have a compile-time size.
- Prefer explicit widths (`uint32_t`) and `volatile` register access through
  the definitions in `platform/ch32v305/include/he36_regs.h`.
- Comments explain *why*, especially when a hardware constraint forced a
  choice. The register names and bit meanings must be traceable to a document.

## 6. Documentation is part of the change

- New hardware fact -> `docs/HARDWARE.md` and/or `docs/PINOUT.md` with its
  evidence grade.
- New decision with trade-offs -> an entry in `docs/DECISIONS.md`.
- Phase progress or a newly proven/refuted assumption -> `docs/PROGRESS.md`.
- Changed linker layout -> `docs/MEMORY_MAP.md` and the validator constants.
- USB behaviour, descriptors or the recovery ladder -> [docs/USB.md](docs/USB.md)
  and, if the trade-off is new, `docs/DECISIONS.md`.
- Sensor facts (pins, banks, conversion order, timing) -> `docs/SENSORS.md`, with
  the grade. A table change must be matched in `bsp/he36/sensor_map.c` and in the
  host suite, which checks the tables against each other.

## 7. Honesty

If something is unbuilt, untested or unknown, write that down. "Compiles" is
not "works". A green host test does not prove the ADC wiring. State exactly
which evidence exists.