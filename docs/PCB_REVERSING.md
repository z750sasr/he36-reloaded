# PCB reverse-engineering notes — retired checklist

> **Do not execute this document.** This file formerly contained instructions for
> continuity checks, powered probing, debugger use, read-protection inspection,
> and board measurements. Those procedural instructions are withdrawn. This
> document does not authorize powering, probing, reading, resetting, flashing,
> erasing, unplugging, or modifying the keyboard. Exact-action authorization in
> the current session and a separately reviewed plan are required for any
> hardware operation. Option bytes, read protection, the SRAM-code split, and the
> WCH system bootloader must not be touched.
>
> The checklist is not a current requirements list. Outstanding acceptance gaps
> and any future evidence plan belong in [`ROADMAP.md`](ROADMAP.md) and
> [`VALIDATION_REPORT.md`](VALIDATION_REPORT.md). Historical pin assignments and
> evidence grades are summarized in [`PINOUT.md`](PINOUT.md),
> [`SENSORS.md`](SENSORS.md), and [`HARDWARE.md`](HARDWARE.md).

The retired checklist covered these topics; this summary is informational only
and contains no measurement method or procedure:

- Sensor and bank-enable routing, analogue behavior, and key mapping.
- USB and crystal routing.
- LED transport, fitted components, electrical limits, and power behavior.
- Debug-access and recovery-path assumptions.
- Historical board-rail and current observations.

Prior notes in this file were not uniformly completed or independently
verified. Do not infer that a listed signal, pin, device state, or recovery path
is currently confirmed. New work must start from a reviewed, image-specific
plan and the current-session authorization rules, not from the retired checklist.
