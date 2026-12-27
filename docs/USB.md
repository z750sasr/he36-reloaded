# USB

> **Hardware procedures in this document are historical design/evidence notes,
> not an approved current runbook.** Debugger reads can halt the target. Any read,
> reset, flash, erase, unplug/replug, or physical power-cycle test requires exact
> current-session authorization and an image-specific reviewed plan. See
> [`FLASHING.md`](FLASHING.md) and [`RECOVERY.md`](RECOVERY.md).

The keyboard's only interface with the outside world, and the one part of the
design that has to survive the operator doing the obvious thing: pulling the
cable out and putting it back in.

This document records what the device presents, what the controller does and
does not report, how the firmware recovers from a replug, and how to tell - by
measurement, not by impression - whether a recovery worked.

## 1. What the host sees

| Property | Value | Source |
| --- | --- | --- |
| VID:PID | `1209:0001` (pid.codes, provisional) | `src/usb/usb_descriptors.c` |
| Product string | `HE36R-0001` | same |
| Class | HID boot keyboard, 1 interface, 1 IN endpoint | same |
| Endpoint | `0x81`, 8-byte reports, interval 1 ms (high speed) | same |
| Controller | USBHS on PB6/PB7, polled (D-027) | `platform/ch32v305/usb_hs.c` |
| Device stack | TinyUSB 0.20.0, HID class driver | `deps.lock` |
| 48 MHz clock | from the PHY, not from the PLL | `HE36_USB48M_FROM_PHY` |

The device enumerates as a high-speed device and also answers
`GET_DESCRIPTOR(OTHER_SPEED_CONFIGURATION)`, so a full-speed host (a BIOS, a
KVM, an old hub) is served a valid configuration rather than a stall.

`1209:0001` is a community id and not registered to this project. It is fine
for development and must be replaced before anything is sold.

## 2. What the controller reports, and what it does not

`USBHSD->INT_FG` can raise: bus reset, transfer complete, suspend, host SOF,
FIFO overflow, setup packet, isochronous act. There is no "cable pulled" bit,
because an unplug is not an event on the device side - the PHY simply stops
seeing traffic.

Two consequences drive the design:

1. **Host liveness has to be inferred.** `FRAME_NO` (11 bits) advances with every
   host frame - 8000 per second at high speed - and stands still when nobody is
   sending. That counter, read once per main-loop pass, is the only signal that
   distinguishes "attached and idle" from "gone".
2. **A detach has to be manufactured.** TinyUSB's WCH USBHS DCD implements
   neither `dcd_connect()` nor `dcd_disconnect()`, so `tud_connect()` and
   `tud_disconnect()` compile, link, and do nothing at all. The real detach is
   `USBHSD->CONTROL` bit 4 (`USBHS_DEV_PU_EN`): dropping the D+ pull-up for
   60 ms is what makes a host give up its port state and enumerate from scratch.

A host that lost a device mid-transfer keeps the port in a failed state
(`Code 43` in Windows) until it observes a detach. That is why the recovery
ladder starts with the pull-up and not with a software re-init.

### 2a. The service deadline: a polled controller cannot be left waiting

The controller is polled (D-027) from the main loop, and that loop also runs two
multi-millisecond blocking sections: the LED transport (~2 ms of SPI per frame)
and the sensor settle delay. At high speed the host does not retry an
*unanswered* control transfer for milliseconds — it times out and marks the port
failed. The result was intermittent enumeration that depended on where the LED
frame landed:

```
Windows:  USB\VID_0000&PID_0002\...  "Device Descriptor Request Failed"
device:   FRAME_NO advancing, INT_FG=0, DEV_AD set (the address transfer worked,
          the next control read did not)
```

The fix is a pump hook (D-036): `he36_pump_set(he36_usbhs_poll)` in
`main_kbd.c` right after `tusb_init()`, and every blocking wait calls
`he36_pump()` — `he36_delay_us()` every few microseconds, `led_spi_send()`
after every byte. Anything new that blocks in the hot path must do the same, or
this failure returns intermittently.

Two numbers make the current bus state visible over SWD instead of guessed:
`usbhs[0]` (frame counter, suspend flag) and `usbhs[1]` (speed, `MIS_ST`,
`INT_FG`, `INT_ST`). `read_state.py` prints them as the `bus` line, next to
`led` (frames pushed) and `usb` (the recovery counters).

## 3. The recovery ladder

Implemented in `src/usb/usb_watch.c` (decisions, pure, host-tested) and
`src/usb/usb_session.c` (actions, hardware). There are two independent rules:
one for **silence** (below) and one for **a stalled enumeration** (section 3a).

| Silent for | Action | What it costs |
| --- | --- | --- |
| 400 ms | **re-attach**: pull-up down 60 ms, then up | the host re-enumerates; device state is preserved |
| +800 ms | **rebuild**: `tud_deinit(0)`, PHY soft reset, clock re-enable, `tusb_init()` | every endpoint is re-created; the host sees a new device |
| +800 ms | re-attach | |
| +800 ms | rebuild | |
| +800 ms | **system reset** | the whole chip restarts; bounded to once per boot sequence |

Rules that keep the ladder from becoming a hazard:

* **No action before the first host frame has been seen.** A keyboard on a
  charger, or on a port that has not finished enumerating, has nothing to
  recover. Without this rule a board on a charger would reset itself every
  2.8 seconds, forever.
* **A system reset restarts the counter**, so the ladder cannot re-arm itself.
  `he36_usb_watch_t.gave_up` additionally stops the ladder after the budget of
  five attempts is spent.
* **Suspend suppresses it.** A host that selectively suspends an idle keyboard
  stops sending frames, which by `FRAME_NO` alone is indistinguishable from a
  cable pull. The controller raises `SUSPEND`, `tud_suspend_cb` sets the flag,
  and the next frame clears it - this DCD never emits a resume event, so the
  frame counter is also the resume detector.
* **All of it runs in the main loop**, never in the USB interrupt. A re-attach
  blocks for 60 ms and a rebuild for longer; doing that inside a handler would
  stall the scan.

Rebuild masks `USBHS_IRQn` for its duration so a latched event cannot be
dispatched into a device stack that is halfway torn down.

### 3a. The other failure: frames that never become a device

Silence is not the only way USB goes wrong. This board was measured with the
host *sending frames and the device never answering a SETUP*, because the DCD
had missed a bus reset and EP0 kept replying NAK - Windows reports that as
"Device Descriptor Request Failed", and the device sits there "attached" in the
browser of world+dog drivers without ever being a keyboard.

So the watcher has a second rule with a different diagnosis and a different
answer:

| Condition | Action | Cost |
| --- | --- | --- |
| frames arriving, device not configured, for 3 s | **rebuild** | endpoints re-created; the host gets a fresh device to enumerate |
| the same again | rebuild, up to 3 per configuration | bounded |
| configuration succeeds | the rebuild budget is refunded | |

Why rebuild rather than detach: the host is demonstrably there (it is sending
frames) and its port is fine; what is broken is our half of the conversation. A
rebuild re-programs the PHY, the interrupt mask and the endpoints, which is
exactly the state that was found stuck. Detaching first would make a slow BIOS
or a virtual machine retry from scratch for no reason.

Why 3 s: a host that is going to configure a HID keyboard has done it long
before that in every case measured here, while a BIOS or a VM can be slow enough
that a shorter timeout would interrupt a successfully-completing enumeration.
The cap of three exists for the same reason as the five-attempt cap on the
ladder: a host that never configures us (a hub port held by another driver, a
charger that happens to drive D+) must not be able to keep the device rebuilding
forever.


### 3b. Before any host has spoken: the bring-up ladder

Both ladders above share one gate: *a host must have spoken to this power-up*.
That gate is what makes them safe mid-session, and it is exactly what makes a
power-up that no host ever answers unrecoverable - the watcher has nothing to
work with, so every recovery it owns stays disabled (D-041).

`he36_usb_boot_step()` covers the other direction. It runs while no frame and no
mount has arrived since power-up:

| Time since power-up | Action | Cost |
| --- | --- | --- |
| 1.2 s silent | **re-attach**, pull-up down **2 s** | a cable-removal-shaped event, for a hub that already failed the port |
| +2.5 s | **rebuild** | endpoints re-created |
| +2.5 s | re-attach | |
| +2.5 s | rebuild | |
| +2.5 s | **chip reset** | repeats the analogue start-up; at most 3 per power-up |
| then every 5 s | re-attach, forever | a keyboard on a charger never resets |

Three details matter more than the schedule:

* **The 2 s hold is not belt-and-braces.** Measured: 60 ms dips and a rebuild left
  a host-disabled port dead for 67 s (SPEED_TYPE 0, MIS_ST 0x05, five bus
  resets, zero descriptor requests). The line state proves the long hold reaches
  the wire - USB_SUSPEND[5:4] reads SE0 with the pull-up down, J after it is
  restored - and the first boot after that change enumerated at high speed.
* **The ladder latches.** One host frame or a mount and it answers NONE for the
  rest of the power-up, so a caller that keeps polling cannot detach a working
  keyboard.
* **The reset budget lives in .noinit** (boot_reboots, word 61). A reset that
  forgot how many resets it had already spent would be a reset loop.

It also re-probes the USB reference on every cycle: when clock_flags bit 3 says
the clock stage fell back to HSI (a cold crystal that missed the clock stage's
budget), a USBHS link cannot complete a high-speed handshake, so the session
rebuilds the stack the moment he36_usbhs_clock_enable() succeeds and clears the
bit.
The USB recovery state machine and its bounds are covered by host tests. The
following telemetry is historical design documentation; reading it on-device is
not authorized and can halt the target.

## 4. Historical measurement format

`tools/read_state.py` formerly printed counters from the debug mailbox:

```
usb       re-attaches 3, rebuilds 1, chip resets 0, longest gap 812 ms
```

| Counter | Means |
| --- | --- |
| `usb[0]` re-attaches | D+ pull-up cycles |
| `usb[1]` rebuilds | device stack torn down and re-created |
| `usb[2]` chip resets | system resets requested by the watcher; should stay 0 |
| `usb[3]` longest gap | longest host silence survived, ms |
| `usbhs[0..3]` bus | raw controller view: `FRAME_NO`/`SUSPEND`, speed/`MIS_ST`/`INT_FG`/`INT_ST`, bus resets/IRQs, `DEV_AD` |
| `reserved[1]` led | LED frames pushed; a keepalive re-show every 2 s drives this up even when no key is pressed (D-037) |
| `boot_actions` bits 0..23 | re-attaches and rebuilds spent *before* a host spoke, and all chip resets |
| `boot_actions` bit 24 | the independent watchdog is armed (D-040) |
| `boot_actions` bits 26..29 | line state with the pull-up down and after its return: 0 SE0, 1 J, 2 K |

These counters are ordinary SRAM, so a chip reset clears them: a sample
describes the current power-up only. This is historical instrumentation guidance,
not authorization to read the device.

**Historical debugger warning (D-038).** Past notes reported that debugger
reads could affect execution and USB availability, but those results are not
current device evidence and do not define a safe procedure. The former
`tools/status.ps1` read/revive workflow is retired; no debugger access or generic
live reader is approved.

### Historical replug acceptance notes (not an approved procedure)

The former `tools/replug_check.ps1` acceptance workflow is retired and the
script is a disabled stub. No flash, debugger read, reset, or physical
unplug/replug procedure is approved by this document. Any future hardware
acceptance needs a newly reviewed image-specific plan and exact current-session
authorization.

The legacy output format was one row per cycle:

```
Cycle Present Valid Live UptimeS Boot Reattach Rebuild Resets GapMs Rail   Verdict
    1     yes   yes  yes     4.3    1        1       0      0   812 held   PASS
    2     yes   yes  yes     3.8   12        1       0      0   655 held   PASS
```

The following is historical output interpretation, not an approved test
procedure. `cycled` meant the replug appeared to cut power; `held` meant the chip
appeared to retain state across the replug. Neither label alone proves USB
recovery or device behavior.

The former pass condition required every row present, valid and live, `Resets`
0, and typing after every cycle. This criterion is historical, not a current
acceptance gate.

The historical `tools/read_state.py` and replug-check live workflow are retired.
No generic device reader or recovery procedure is approved. Any retained
host-only verdict tests do not qualify hardware or authorize a device operation.

## 5. Known limits

* **No remote wake-up is available.** `dcd_remote_wakeup()` in the WCH USBHS
  DCD is an empty function - the controller port simply does not implement it -
  and `tud_remote_wakeup()` gates on the host having enabled the feature. So a
  suspended host is woken by the first keypress only on hosts that poll a
  suspended port; otherwise the first keypress after a long idle may be lost.
  This is also why suspend must suppress the ladder completely: there is no way
  to ask a suspended host whether it is alive, and detaching would break
  "press a key to wake the machine".
* **`Code 43` cannot be cleared from the device side.** It is a host-side port
  state; the detach in the ladder is what lets the host clear it, but only if
  the host chooses to re-enumerate.
* **The cable itself is not measurable.** A marginal connector shows up as
  random disconnects with `re-attaches` climbing on its own. That is a hardware
  finding, and the counters are what distinguish it from a firmware fault.
* **High-speed only on a high-speed port.** The product runs from the PHY clock
  and enumerates at high speed; the full-speed twin descriptor exists for hosts
  that ask for it, but that path has not been exercised on hardware.

## 6. Where the code is

| File | Role |
| --- | --- |
| `src/usb/he36_usb_watch.h`, `src/usb/usb_watch.c` | the ladder: pure decisions, no hardware, host-tested |
| `src/usb/he36_usb_session.h`, `src/usb/usb_session.c` | the actions: pull-up, rebuild, reset; TinyUSB hooks |
| `platform/ch32v305/usb_hs.c` | `he36_usbhs_frame()`, `he36_usbhs_pullup()`, poll, status |
| `include/he36_usb_hs.h` | the platform contract |
| `src/app/main_kbd.c` | calls `he36_usb_session_begin()` after `tusb_init()` and `he36_usb_session_poll()` every pass |
| `tests/test_usb_watch.c` | ladder, timing, suspend, stalled enumeration, wrap-around, reboot-loop tests |
## Layer RGB and mouse movement candidate

The new HE36 image retains the existing keyboard, generic mouse, configurator
and optional XInput interfaces. Mouse movement uses the existing relative
X/Y fields. The vendor interface adds per-profile mouse speed (0x95) and
full-scan statistics (0x96). The key RGB commands (0x90 and 0x91) encode the
layer in the high nibble of the existing profile byte. Layer zero preserves the
prior wire format. hmkconf checks the feature flags in device metadata before
offering the new controls.

The five-profile release incorrectly routed `0x90` through `0x93` to the
profile-name handler, which returned opcode `0x9B`. hmkconf waits for the
requested command ID, so the valid USB transfer appeared as a timeout. The
scan/FX build routes all four requests to the palette handler and echoes the
requested range and opcode.

USB recovery revision `0x0102` adds restart command `0xA4`. INFO advertises
support at absolute byte 11 and a verified upload at byte 12. After the
accepted restart reply completes, recovery disconnects USB and resets to
the application. Revision `0x0101` still installs application images and
requires reconnecting the cable. See [Foundation recovery](../foundation/README.md).

## Adjustable input polling

Vendor command 0x97 reads or sets the requested rate in the existing global
options word. The firmware latches the interval at startup and reports the
requested and active rates to hmkconf. After changing it, save and restart.
The keyboard, mouse and enabled XInput endpoints use that interval. The
configurator keeps its own interval so lower input rates do not slow each
configuration round trip.

High Speed advertises intervals 1 through 7 for 8,000 through 125 Hz. Full
Speed advertises 1, 2, 4 or 8 ms and caps the rate at 1,000 Hz. The host's
actual input scheduling is a separate hardware acceptance measurement.
[Microsoft USB endpoint descriptor reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/usbspec/ns-usbspec-_usb_endpoint_descriptor)

## 8 kHz keyboard timing investigation

On 2026-11-26 the Windows root hub reported `UsbHighSpeed` (2), active
configuration 1 and four open interrupt pipes for the attached composite
HE36R-0001 (`1209:0001`). The keyboard pipe `0x81` had `bInterval=1`
and a 64-byte maximum packet. The generic IN `0x82` and configurator
OUT/IN `0x01`/`0x83` also had interval 1. This used
`IOCTL_USB_GET_NODE_CONNECTION_INFORMATION_EX` on the Windows hub to read
existing pipe information. It establishes the configured 125 µs interval
for this connection. Transaction timing and the exact flashed image were
unmeasured. [Windows hub connection information](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/usbioctl/ns-usbioctl-_usb_node_connection_information_ex)

The operator's Inspector 1.0.2 screenshots show 708 HE36 events binned at
16 kHz and 190 AE64 Pro events binned at 32 kHz. The 8 kHz component is at
the HE36 chart's Nyquist limit and inside the AE64 chart. Compare at 32 kHz
with the same USB port, ordinary keyboard keys and capture settings. The
Inspector uses Windows Raw Input timestamps, so the all-event spectrum
reflects the timing of delivered transitions. A strong 8 kHz peak indicates
alignment to a 125 µs grid across many event pairs. Physical key events can
still be arbitrarily many microframes apart. The 1.0.2 release records on a
high-priority background thread, with Windows delivery latency still in
scope. [Inspector documentation](https://github.com/mat1jaczyyy/Keyboard-Inspector/blob/master/DOCUMENTATION.md),
[Inspector 1.0.2 release](https://github.com/mat1jaczyyy/Keyboard-Inspector/releases/tag/1.0.2)

libhmk queues a changed keyboard report when TinyUSB marks its endpoint
ready. The USBHS port also relies on main-loop polling to service pending
controller events. The local WCH DCD enables `USBHS_INT_BUSY_EN`, so a pending
transfer can cause other endpoints to return NAK even with a report queued.
TinyUSB measured this with several 125 µs endpoints on another CH32V305 and
Windows. This is a candidate for delayed HE36 reports during multi-endpoint
traffic. Skipped polls alone can still leave successful transfers on the
125 µs grid, so the screenshot cannot diagnose this mechanism. Bus timing
for keyboard endpoint `0x81`, including IN/NAK/DATA, would distinguish it
from timestamp jitter after USB delivery. Compare an idle configurator with
active WebHID traffic to test the contention hypothesis.
[TinyUSB USBHS interrupt starvation notes](https://docs.tinyusb.org/en/latest/reference/device_issues.html#wch-ch32f20x-ch32v20x-ch32v30x)

The operator re-binned the same 708-event HE36 recording at 32 kHz. It
still lacked the AE64 Pro's distinct 8 kHz peak, so the original axis
limit was insufficient to explain the difference.

The opt-in `-KeyboardPriority` build polls for controller events before
`tud_task()` so pending completions can free the keyboard endpoint before
the same pass scans the matrix and queues a report. It processes
configurator commands after input reporting. The existing poll inside
`analog_task()` remains in place to handle events arriving mid-pass. The
USB descriptors, USBHS busy protection, and scan settings match the
fast-polling baseline. Build it with
`tools/build.ps1 -PersistentSettings -FastScan -KeyboardPriority -BuildDir build-keyboard-priority`.

The candidate passed host and image checks. The operator reported that
Inspector still scattered after flashing it. This did not qualify the
candidate as an 8 kHz timing fix.

A supervised 20 s Windows USB trace on 2026-11-26 used ETW
`HeadersBusTrace` (no report payloads). xHCI alone yielded rundown events
only. A second capture with the UCX provider recorded 36 successful
interrupt/bulk completion events for the HE36, matched to root hub port 3.
Two pipes each recorded 10 completions, paired at about two-second
intervals. The third recorded 16. The header events identified Windows
pipe handles. The trace lacked endpoint addresses for those handles,
per-poll IN/NAK, and hardware packet timestamps. Treat it as Windows
completion evidence only. It does not establish whether an armed
keyboard report missed a microframe or whether Windows batched delivery.
[Microsoft USB ETW capture](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/how-to-capture-a-usb-event-trace)

An inline High Speed USB analyzer can timestamp SOF and endpoint `0x81`
IN/NAK/DATA directly. If a bus capture is unavailable, firmware
instrumentation can compare keyboard report queueing and transfer
completion in controller microframes. A firmware-side capture would still
rely on how quickly the controller's completion flag is serviced.

### Application USBHS interrupt return

The stalled DMA IRQ application's disassembly showed the USBHS vector
entering the ordinary C service path, which ends in RET. The application
declares IRQ85 as a GNU RISC-V machine interrupt and so returns with MRET.
Foreground USB polling still calls the ordinary service routine. The
resident Foundation recovery build is excluded from this application change.
The incorrect return is a plausible cause of the lost DMA delivery.
A hardware comparison of the isolated USB fix is still needed to establish
causation. See PERFORMANCE.md section 9 for the observed failure.

### Input ownership across USB sessions

On a new USB mount the application resends its current HID state, including
neutral state. XInput invalidates its transmitted snapshot on bus reset and
reopen, and its in-flight transfer buffer is separate from mutable input
state. The local ownership state continues to follow physical releases
while disconnected. This phase retains asynchronous latest-state reporting,
so a short press and release can still coalesce if the endpoint stays busy.

## Completion-aware keyboard delivery

USB-P1 adds an opt-in keyboard report cache acknowledged by TinyUSB
completion, with foreground retry and a confirmed neutral report after
suppression. The existing USB transport and recovery ladder still service
the controller. [USB-P1 build, verification and operator procedure](USB-P1.md)

## Short keyboard transitions

USB-P2 is selected with `-ReliableKeyboard -KeyboardTransitionQueue`. The
queue flag defaults off. It requires the Foundation application and USB-P1
completion-aware transport. The application queues up to eight 28-byte
keyboard states with millisecond timestamps. Normal layout changes commit
after the scan and advanced-key tick, before USB submission. Adjacent
deferred actions for a single physical source and acquisition/release phase
commit together so an adjacent chord is atomic. A macro tap about to expire
has a checkpoint immediately before release, including a tap acquired and
released within one layout pass. Identical consecutive logical states are
coalesced. P2 cannot reconstruct a transition the logical input layer never
observed.

The queue retains accepted reports until validated successful completion. A
rejected or failed submission leaves the head available for foreground retry.
An overflow or an expired head discards the backlog. A hardware transfer
already armed may finish. The transport then requires a completed neutral
report before recovering to current input ownership. The initial stale bound
is four configured polling periods with a four-millisecond minimum, or
4`32 ms across supported settings. This is an engineering default awaiting
hardware measurements. Suspend, suppression, profile and advanced-key resets,
acquisition faults, guided calibration, recovery entry and USB session changes
discard old transitions. Transitions produced while suspended or off-session
are never queued. The debugger-visible `keyboard_queue_stats` records queued
records discarded, overflow, expiry, high-water mark and dirty commit attempts
coalesced during resynchronization.

The queue-enabled application is `82,636` bytes and uses `23,636` bytes of
static SRAM, with `940` bytes free in the static region. Relative to USB-P1,
that is `1,008` bytes in the application and `284` bytes in static SRAM.
The stack bounds remain `0x20006000`0x20007E00`. Independent ELF checks
confirmed all file-backed loads are within the application partition and the
commit matches its binary. The queue-disabled application and commit reproduce
USB-P1 byte for byte. Recovery, reset stub and scanbench match USB-P1 in
both builds. Calibration writes remain enabled. The P2 application SHA-256 is
`db873ce57ae7c9b0ac3fe6725a16b321c198dbc660e9654ef0d4703801f899cc`.

Use the application-only Foundation path for a manual trial. Compare against
accepted USB-P1 at each supported polling rate with short rapid-trigger,
macro and deferred taps, held modifiers, duplicate bindings, suppression,
sleep/wake, profile changes, recovery entry and reconnect. Check for missed
or stale presses and stuck releases. Measure the 2% scan throughput budget
and queue latency before adjusting capacity or age, including with animated
RGB and configurator traffic. Host tests and build validation do not establish
hardware throughput or latency. Roll back to the verified USB-P1 application
if enumeration, input or recovery regress. Leave P3 pending hardware results.

## HE36 compatibility and lighting stages

The rollback reference is [USB-P2](../build-usb-p2-transition-queue/artifacts/he36_hmk.bin).
The comparative build starts from [persistent RGB and diagnostics](../build-rgb-persistent-diagnostics/artifacts/he36_hmk.bin)
so it carries forward the saved brightness limits, RGB renderer and read-only ADC/RGB pages.
Both baseline BINs and their matching commit pages were verified on disk. The
installed MCU image was not read during this development cycle.

Each build directory has an artifacts subdirectory containing the application
BIN, ELF, map, memory report, application commit page and Foundation manifest.
The firmware and hmkconf commits are on their respective local
`he36-compat-stages` branches. The build caches record the exact CMake flags.

| Stage | Build directory | Firmware commit | Application bytes | Application SHA-256 |
| --- | --- | --- | ---: | --- |
| USB-P2 rollback reference | build-usb-p2-transition-queue | existing | 82636 | `db873ce57ae7c9b0ac3fe6725a16b321c198dbc660e9654ef0d4703801f899cc` |
| Comparative RGB baseline | build-rgb-persistent-diagnostics | ba9fdfd source snapshot | 86952 | `585114596a34136b601236ce796da2c1abf901fe0addb52f6e3f3df0e3d03703` |
| A | build-compat-a-usb-diagnostics | 1b0f7a1 | 87684 | `826dc48208fe77c6294d03e589e295b20599d03234ef612bef1e94b5cdaa3483` |
| B | build-compat-b-boot-protocol | a3e9657 | 87988 | `b70b1e94e064812fc2a611d36e9d3247cbcdf54d08b481cda71de4b38e556002` |
| C | build-compat-c-control-reports | 5b41a60 | 88464 | `d51b694530ea36a5e2a7a63e6ebb4e56e0246071ae125f5e45a7f5eef272311e` |
| D | build-compat-d-caps-indicator | 143d819 | 88892 | `57a1ad6f846657c576039faefd5e6d9dc9237fe28161fcb626cc688c82bf9cc0` |
| E | build-compat-e-lighting-timeout | 910f167 | 89600 | `e0dac0f037d1d382d7530f1dbb6f977bcd5b2d27ea6840ab7d9e3e64c2204962` |
| F | build-compat-f-persistent-lighting | ffe6177 | 89860 | `f8f5a3636c0f985bed8c047eedc4bcfe42d2c1f83afc2f0b2e169353c6a0b147` |
| 60 FPS lightbar only | build-rgb-lightbar-60fps | 3e7c2a8 | 87652 | `cb17e002b051e9db1d6c2d607e7cddebb74bdc9670f0c1ec3a764a541f94deb0` |
| F with 60 FPS lightbar | build-compat-f-lightbar-60fps | ffe6177 with the 60 FPS flag | 89924 | `2b53baa520bf138cb2533e92f150626ce7c7d2d45bffb8c53d9c22439fa1506f` |

### Code and wire format

- **A** adds `HE36_USB_STATUS_PAGES`. `libhmk/src/hid.c` exports
  `hid_keyboard_status_page()` and counts submissions, completions and
  queue wait at the existing transport boundaries. `libhmk/src/commands.c`
  dispatches read-only command `0xA8`. The request bytes 0?3 are command,
  operation 0, page and version 1. The reply has command, status, version,
  page and page count 3 at bytes 0?4. Its 14 little-endian words start at
  byte 8. Page 0 reports speed, requested and latched interval, descriptor
  interval, mount, suspend, protocol, length and idle. Page 1 reports attempts,
  accepted, rejected, completed, failed, unexpected, wrong length, missing
  completion, in-flight and max age. Page 2 reports depth, high-water, capacity,
  overflow, expired, discarded, commits during resync, neutral completions,
  max wait and age limit. Unused words are zero. hmkconf's Settings tab reads
  the pages and samples actual successful report throughput.
- **B** sets `HE36_COMPAT_STAGE=1`. `keyboard_encode_boot()` converts the
  canonical NKRO state to an 8-byte boot report with modifiers and standard
  rollover. `tud_hid_set_protocol_cb()` invalidates prior queued snapshots
  and waits for the old submission to retire. Normal protocol uses the
  original 28-byte report. Host protocol state resets per USB session.
- **C** sets stage 2. `tud_hid_get_report_cb()` returns effective keyboard
  state in the active format and returns validated host LED state for an
  output query. `tud_hid_set_idle_cb()` handles 4 ms units. Explicit zero
  returns to change-only delivery. Due idle reports wait behind queued
  transitions and never accumulate. This build uses a 500 ms firmware
  default for boot protocol until an explicit SET_IDLE. The bundled stack's
  GET_IDLE still reports zero until the first explicit host setting.
- **D** sets stage 3. `tud_hid_set_report_cb()` accepts the keyboard
  interface's one-byte output report. `he36_led_config_task()` gates Caps
  from that host state, and `he36_led_finalize()` composites fixed white
  on chain index 25, verified as physical sensor 13. The overlay respects the
  original duty budget. It leaves the lightbar and stored palette alone.
- **E** sets stage 4. `matrix_scan_range()` notifies
  `he36_lighting_physical_edge()` about valid press/release and significant
  calibrated travel. Travel wake/release uses 16 and 8 units on the 0?255
  scale. `lighting_task()` holds lighting on through a held key, and
  `he36_led_set_zone_allowed()` blanks a chain through its current DMA path.
  USB power gating and guided-calibration precedence remain in effect.
- **F** sets stage 5. `he36_led_config_init()` validates an eight-byte
  extension after the ADC tuning prefix. `he36_settings_journal_load()`
  explicitly accepts that preceding size. The extension stores version,
  preference flags, zone, zero reserved byte and timeout seconds as a LE
  uint32. The live host Caps state and timer never enter the journal.
  hmkconf reads device values at connection and applies preferences from
  Lighting on confirmation. The existing Save to keyboard action commits
  the preferences. The metadata field `he36LightingPolicy` gates the UI.
- **60 FPS** enables `HE36_RGB_LIGHTBAR_60FPS`. `schedule_frame()`,
  `he36_rgb_clock_poll()` and `begin_render()` schedule each zone on
  its own clock from a common starting timestamp. Keyboard intervals repeat
  33/33/34 ms and lightbar intervals repeat 16/17/17 ms. Both preserve effect
  speed and skip overdue frames. The diagnostics UI now samples scheduled,
  rendered and completed DMA rates via counter differences. Identical
  output colors still skip DMA, so completed transfer rate varies with
  effect, brightness and color. The previous single-interval 14.95 FPS
  reading describes a gap of about 67 ms between two completions.

Command `0xA9` is the lighting-policy read/write entry point.
Request bytes 0?4 are command, operation (0 read or 1 apply), version 1,
flags (bit 0 enables Caps indicator) and zone (0 keys, 1 both). Bytes 5?8
contain timeout seconds in little-endian order (0?86400, where 0 disables).
Reply bytes 0?8 repeat command, status, version, flags, zone and timeout.
Byte 9 returns host LED bits. Byte 10 flags contain host LED validity,
timeout active, key-zone allowed and bar-zone allowed in bits 0?3. Other
bytes are reserved. Status 0 indicates success, 1 bad request, 2 out of range,
and 3 unavailable. Stage D accepts timeout zero only. D and E apply in RAM.
F persists changed preferences through the existing explicit save request.

The Caps Lock color revision adds operation 2 to command `0xA9`. It applies
the same preferences as operation 1 plus RGB at request bytes 9?11, with
each channel in the existing 0?32 palette range. Reply byte 10 bit 4
advertises color support and bytes 11?13 return the configured RGB. Operation
1 still applies the original preferences and preserves the color. The new
four-byte settings suffix contains version 1 and RGB. Older payloads and
invalid color suffixes use white while retaining the existing lighting
preferences. Previous firmware can still read a retained older record.
The selected color draws from the existing Caps Lock LED and chain duty limits.

### Verification and manual test

The target builds and host regressions passed. The host tests cover USB
completion and queue handling, boot rollover and protocol changes, GET_REPORT,
idle repeats, host Caps validity, Caps overlay restoration, immutable DMA
buffers, keys-only and dual-zone timeout, timer rollover, guided calibration,
legacy settings load, explicit save, reboot and fallback for an invalid
extension. They also exercise 30 and 60 scheduled frames per second for a
minute and run the incremental renderer with both zones active. hmkconf's
type check, production build and local HTTP checks passed.

Every application load segment was checked against its BIN and lies in
`0x08000100..0x0801DEFF`. All application commit pages match the respective
length and CRC. Recovery, reset stub, scanbench BINs and seven linked
descriptor byte arrays match the baseline. The combined app uses 24,028
bytes of static SRAM (96 bytes more than the comparative RGB baseline),
leaving 548 bytes below the reserved stack floor. Its app BIN has 32,444
bytes of partition capacity remaining. The reserved stack remains
`0x20006000..0x20007DFF`. Runtime stack high-water and timing were not
measured. The bundled TinyUSB revision is `3af1bec1a9161ee8dec29487831f7ac7ade9e189`
and the libhmk source revision before the local patch is
`1d2b2e2101fa4509700a24152d33335ddfda8240`.

For an isolated lightbar trial, use the **60 FPS lightbar only** application
via [Foundation USB recovery](../foundation/README.md#usb-updates-after-commissioning)
and compare the two RGB rate rows in Settings on an animated effect. Confirm
the lightbar schedules about 60 FPS and the keyboard about 30 FPS. Compare
the **Completed DMA rate (sampled)** before and after with the same scene.
Check RGB, ADC throughput, typing, rapid trigger and re-enumeration.

Test the staged compatibility builds through application-only recovery. Test
cold boots, unplug/replug, sleep/wake, BIOS boot protocol, operating-system
NKRO, all 36 keys, modifiers, rapid-trigger transitions, calibration, RGB,
recovery entry and return. For F, test Caps Lock from another keyboard and
both inactivity modes. Back up the existing settings records before the first
new-format save. The simulated old reader can use a retained previous record.
It cannot read the enlarged record, so restoring the backup is necessary if
subsequent saves replace the compatible record. Verify settings after a power
cycle and verify the application-only rollback on the device before relying
on the new layout. Hardware tests remain pending. No firmware was flashed.

## USB suspend, wake and resume

### Verified cause and hardware sequence

The pinned TinyUSB driver accepted suspend interrupts as suspend entry
regardless of the underlying state. Its remote-wake hook did nothing. The
application ignored host authorization, and its frame watcher cleared only
the application flag on returning traffic. TinyUSB could therefore continue
to suppress reports and keep the RGB power gate off even while the host was
sending frames.

WCH's reference manual v2.2, ??16.3?16.4 and 22.2.1.4?22.2.1.8, describes
the basic timer, the frame number, the read-only host-wake status in
`SUSPEND` bit 2, the live suspend indication in `MIS_ST` bit 2, and the
shared suspend/wake interrupt flag. The manual requires toggling
`RB_UH_REMOTE_WKUP`. The WCH CompositeKM USBHS device example writes
`HOST_CTRL` bit 3 high and low and samples the live suspend status after
10 ?s. Its stop-mode path restores the PHY and clock before pulsing. The
HE36 stays clocked throughout USB suspend and keeps its existing PHY setup.
The same register sequence is used on the USBHS peripheral regardless of
negotiated speed. Physical testing of both speeds remains pending.
[WCH reference manual](https://static.chipdip.ru/lib/820/DOC059820997.pdf#page=372),
[CompositeKM device code](https://github.com/openwch/ch32v307/blob/main/EVT/EXAM/USB/USBHS/DEVICE/CompositeKM/User/ch32v30x_usbhs_device.c#L815),
[WCH USBHS definitions](https://github.com/openwch/ch32v307/blob/main/EVT/EXAM/SRC/Peripheral/inc/ch32v30x_usb.h#L231).

The firmware waits at least 5 ms from the observed suspend epoch or last
observed frame (6 ms on the truncated millisecond clock). TIM6 uses a
clock-derived 1 MHz count and an update after 5,000 counts. IRQ70 releases
the signal independently of the main loop. Polling the update flag provides
a backup if the IRQ is missed. Reset, deinit and controlled detach cancel
the pulse. Assertion requires the peripheral to report a suspended bus and
checks again for host wake and bus reset. Verify the physical pulse against
the USB 2.0 1?15 ms window. [USB 2.0 specifications and ECNs](https://www.usb.org/documents?search=usb+2.0).

### Input and resume policy

- A configured suspend epoch captures host authorization and blocks keys
  that are already down or outside the rest band. A fresh, armed,
  non-railed calibrated press can latch a request independently of its
  key assignment. The matrix runs this check in foreground. Suppression,
  guided calibration and release-to-rearm prevent invalid wake requests.
- TinyUSB checks its own authorization again at dispatch. The foreground
  issues at most one attempt per 250 ms. A timeout drops the attempt and a
  later physical edge is required. A request acceptance and a finished MCU
  pulse are counted separately from resumed traffic.
- The native flag is qualified against the peripheral's suspend status.
  A delivered TinyUSB SOF can resume the stack directly. Otherwise two
  successive advancing observations of the actual host frame counter
  confirm traffic, and the application posts a single TinyUSB resume
  event. A lone frame change expires. Recovery continues to avoid detach,
  rebuild or reset while the configured device is legitimately suspended.
- The keyboard queue discards stale transitions and retires any previously
  submitted buffer under its original generation. The next neutral report
  reestablishes synchronization, then current held keys are sent. A tap
  entirely during suspend is treated as wake-only. A packet the controller
  already owns may complete before neutral synchronization.
- RGB resumes through the existing TinyUSB mount/suspend gate and LED
  refresh path. Profiles, independent zones, brightness steps, inactivity
  and host Caps Lock still apply. Settings and calibration writes start
  only outside suspend and after the 10 ms resume grace. An existing page
  operation is allowed to finish.

### Diagnostic fields

The `0xA8` command keeps version 1, the existing three pages and its
64-byte report. The following zero-based words previously held zero.
Counters reset when the application restarts.

- Page 0 words 9?13 hold state, suspend epochs, resumes, authorized epochs,
  and denied epochs. State bits 0?5 represent TinyUSB suspended, session
  suspended, wake allowed, request pending, pulse active, and waiting for
  host traffic. Mount remains at word 4.
- Page 1 words 10?13 count eligible physical edges, TinyUSB API attempts,
  accepted requests, and completed TIM6 pulses.
- Page 2 words 10?13 count elapsed wake waits, resumes after a completed
  pulse, frame-confirmed resumes with a native exit indication, and
  frame-confirmed fallback resumes without one. A resume after a completed
  pulse does not establish that the pulse caused the host to resume.
- The session stats also track duplicate requests and lifecycle cancellations
  in `s_wake_stats` for debugger inspection.

### Changed files

- Build and dependency wiring ? `CMakeLists.txt`, `tools/build.ps1`,
  `external/tinyusb-usbhs-wake.patch`, `external/libhmk.patch`.
- USBHS pulse and status handling ? `platform/ch32v305/usb_hs.c`,
  `platform/ch32v305/include/he36_usb_hs.h`, `platform/ch32v305/include/he36_regs.h`.
- Power policy and flash gating ? `src/usb/he36_usb_power.h`,
  `src/usb/he36_usb_session.h`, `src/usb/usb_session.c`,
  `port/libhmk/analog.c`, `port/libhmk/settings.c`.
- The pinned libhmk patch touches `src/matrix.c`, `src/layout.c`,
  `include/layout.h`, `src/hid.c`, `include/hid.h` and `src/commands.c`
  for calibrated input, HID generation barriers and diagnostics.
- Tests and operator notes ? `tests/test_usb_power.c`,
  `tests/test_usb_keyboard_transport.c`, `tools/test.ps1` and `docs/USB.md`.

### Build and validation

`build-usb-remote-wake/artifacts` is the Stage 5 caps-color build with
`-UsbRemoteWakeup` as the only added HE36 CMake option. The target uses
the original libhmk and TinyUSB pins. CMake applies the checked-in DCD patch
to an application-only build copy. Recovery continues to use the stock DCD.
A rebuild from archived committed source and the two pinned dependency
checkouts produced the same application SHA-256 with the same embedded
Git revision and dirty flag. A build from a source archive without Git
metadata also passed validation and had a different build ID and hash.

The application grew from 90,516 to 93,700 bytes, leaving 28,668 bytes in its
122,368-byte partition. Static SRAM grew from 24,044 to 24,156 bytes. It
leaves 420 bytes below the reserved 7,680-byte stack at
`0x20006000..0x20007DFF`. The measured runtime stack high-water remains
unverified. ELF checks confirmed that all application loads fit, vector 70
points to the strong machine-mode TIM6 handler with `mret`, and the
commit page matches the application length and CRC. Recovery, reset stub,
scanbench and seven immutable descriptor arrays matched the preceding build.

The host suite passed 68 Python tests, 244,486 core C checks and all
scanner, RGB, calibration, recovery, flash and USB transport suites.
New tests exercise authorization, the idle window and wraparound, duplicate
edges, held keys, suppression, calibration, frame confirmation, reset and
unmount cancellation, long suspend, late completions, wake-only taps and
held-key reconciliation. Session tests mock hardware register effects and
do not measure electrical USB behavior.

| Artifact | SHA-256 |
| --- | --- |
| he36_hmk.bin | `f60a4c68b275e42f2e9b0c718358473ba184468c5224562835d71612777ef305` |
| he36_hmk.elf | `820ccf9e00ef7f19b8fed8ab97aa395d160a64ced01ca8a96e6b5172e328e569` |
| he36_hmk.map | `32bdb885d335bb8e5388de91331846f5c707a1994f08deaeadb3af198334f107` |
| he36_app_commit.bin | `93e529dfd887177312687c74cdbd60d6f7511b6ec20b43b9a137ac7576f0506f` |
| he36_foundation.hex | `f5e80b8334d736b6d82bf8d56ae04b3a127a5dcf03f7cde3b67ef6eb86473f3c` |
| he36_recovery.bin | `d97e245da6f3020e3de6b5a3abb02a9855eb542985719b9d1122764eca34377a` |
| he36_reset_stub.bin | `6ce2de1e7e7c238901ae1afb284db964cf2fa5cf37824bc96d7d1762aed356db` |
| he36_scanbench.bin | `6ea431e053b907810943850f27c92201586f71d8871e9f3e8b89850482e1780b` |

### Hardware acceptance

Use the normal [Foundation application-only update](../foundation/README.md#usb-updates-after-commissioning).
Keep `build-caps-lock-color` available for rollback. No device was
flashed for this verification.

1. Enable USB keyboard wake in BIOS/UEFI and the OS. Sleep the computer,
   confirm both zones blank, then press one HE36 key. Check wake, typing and
   RGB without unplugging. Repeat with a released tap and a held wake key.
2. Wake externally through the power button or a second device. Verify
   input and RGB. Disable HE36 wake permission and repeat. HE36 keys should
   leave the host asleep while external resume should still restore it.
3. Run at least 50 short and long cycles, including selective suspend,
   held modifiers, key bursts, bright animated zones, Caps Lock, separate
   zone policies, a direct port and a hub. Compare supported polling rates
   and test High Speed and Full Speed where available. The pinned DCD
   still reports High Speed at bus reset, so verify negotiated speed
   independently when testing Full Speed.
4. Compare active scan, queue, transport, watchdog and animation counters
   with the caps-color baseline under the same load. Test unplug/replug,
   and verify settings and calibration persistence and recovery entry.
5. Measure the actual resume waveform and suspend current. The MCU and
   USB PHY remain clocked, and ADC, DMA and the Hall sensor banks remain
   active for physical wake detection. LED outputs are blanked while
   shared power rails remain on. USB-IF's suspend-current limit is 2.5 mA.
   A separate low-power Hall-scanning design may be needed if this build
   exceeds it. [USB-IF suspend-current ECN summary](https://compliance.usb.org/index.asp?Format=Standard&UpdateFile=Electrical).

The HE36 has no independent VBUS-disconnect observation in this path. A
powered bus that looks legitimately suspended stays connected until host
traffic or reset appears. Pulse timing, suspend current, OS wake behavior,
active throughput and repeated physical cycling remain hardware acceptance
items.

## One-shot macro transitions

A starting PRESS survives the launch pass so the host can see the down edge
even at a millisecond boundary. One-tick keyboard and modifier taps commit
their down state before the transition queue sees the release. Unqueued
outputs stay down through the launch pass. Consecutive taps advance on
separate passes. Existing queue expiry, resync and profile barriers still
apply. The host tests cover busy-endpoint ordering within the queue lifetime.

## Bedside lamp

In **Lighting → Lighting settings**, enable **Bedside lamp**, set the inactivity
timeout in seconds, select the zones to turn off, apply and save to keyboard.
Zero disables timeout. To use the timer for the lightbar as well, select
**Turn off keyboard LEDs and lightbar**. The timer runs from the last physical
activity, not from PC shutdown. A physical key can relight the board and may
also wake a sleeping host if it authorized USB wake. Power must remain present.

On firmware supporting this option, lighting command 0xA9 sets bit 0x20
in response byte 10 and reports the preference in byte 14. Operation 3
extends operation 2 with a 0/1 byte at request offset 12. Legacy operations
preserve the preference. The timeout and Caps color fields keep their offsets.

While enabled, silence with a healthy USB clock leaves the device attached
and polling. The cold recovery pauses and reboots would interrupt animation
and reset the inactivity timer. Clock failure and traffic without successful
configuration retain their recovery paths. A silent link can also be a
failed host. Disable lamp mode to restore normal silent-link recovery.
Standby LED current has not been measured. This option assumes an adequate
5 V supply and can exceed a sleeping USB port's current budget.

The normal off command sends black without removing LED power. The bar now
repeats the black frame once after 20 ms if still gated. A successful DMA
transfer alone does not establish what the LEDs latched. For a controlled
check, compare a complete timeout while the PC is on with shutdown on standby
power, then with a separate powered supply. A persistent glow after confirmed
black data would warrant checking PB5 and the strip rail. The power switch
polarity and the source of the reported faint blue light remain unverified.
