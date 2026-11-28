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
