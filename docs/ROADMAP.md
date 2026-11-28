# Roadmap

> **Status record, not authorization.** Phase status and acceptance reports may
> describe historical operator observations. They do not establish current
> device state or authorize a read, reset, flash, erase, unplug/replug, or
> power-cycle. Those actions require exact current-session authorization and a
> separately reviewed plan. The default build keeps settings in RAM. The
> opt-in Phase 7 candidate is in commissioning.

Nine phases. Each one ends with something that either runs or is documented as
unproven — never with "should work".

| Phase | Goal | Exit criteria | State |
| --- | --- | --- | --- |
| 0 | Foundation | build, validator, docs, memory map, libhmk audit | **done** (see PROGRESS) |
| 1 | Bring-up on hardware | image runs, mailbox readable, self-test 0x7F | **done** — 4948-byte image boots at 144 MHz from the crystal, 7/7 self-tests, 0 faults |
| 2 | Board verification | pin map promoted from probable to verified (or corrected) | **in progress**: 12 Hall channels, the 3x12 bank/slot matrix and the key map are verified on hardware; the LED and sensor pins still rest on probe evidence, not a full bench pass |
| 3 | Sensors | 36 keys read, calibrated, stable | **in progress**: all 36 keys register and map correctly on the latest `he36_hmk` per operator; earlier travel measurement covered 35/36 keys on `he36_kbd` (F6 unmeasured); actuation behavior on current image, repeatability, cold drift and scan-time target remain open |
| 4 | USB HID (HS) | enumerated at 480 Mbit/s, keys reported | **done** in `he36_kbd`: enumerates at high speed as `1209:0001` and is the operator's daily driver |
| 5 | Application layer | libhmk integrated, keymaps, profiles | **done**: operator-confirmed `he36_hmk` types; all 36 keys are mapped and register, and operation continued through multiple unplug/replug cycles. Generated keymap/metadata and linked HID descriptors are checked offline; default and diagnostic-UART builds pass. Rollover and current-image actuation measurements remain Phase 3 acceptance items. Settings are RAM-only (D-046) |
| 6 | Lighting | RGB matrix + bar driven by a preset engine | **partial**: custom image's white bar/red keys are operator-confirmed; libhmk 0.2 sets five bar pixels solid red over the PB5 GPIO sender with 2 s refresh, flashed but pending operator visual verification; effects and libhmk lighting controls remain open |
| 7 | Persistence | config/calibration in flash, wear-levelled, power-cycle safe | **commissioning**: the opt-in A/B journal passed host tests. The candidate was flashed with matching readback, then enumerated and typed after replug per the operator. Save, cold retention, and endurance still need hardware evidence. See [FLASHING.md](FLASHING.md#he36-settings-candidate). |
| 8 | Hardening | soak tests, performance budgets met, recovery drill | not started |

## Phase 0 — Foundation (this repository)

Delivered:

- CMake + Ninja + xpack GCC build producing `.elf/.bin/.hex/.map/.json`.
- Hand-written startup, 104-entry vector table, correct QingKe reset sequence.
- 144 MHz clock with HSE probe and degraded fallback.
- 64-bit SysTick timebase, CRC-32, fault capture, RAM mailbox, self-test.
- Optional USART1 console, compiled out by default.
- 35-check ELF validator wired into the build; 2 614 host unit checks.
- Full documentation set, including evidence grades for every hardware claim.

Not delivered, deliberately: any keyboard function, any flashed image.

## Phase 1 — Bring-up

1. Operator authorises one flash of the Phase 0 image (with a stock dump taken
   first). **Done.**
2. Read the mailbox: magic, self-test, clock, heartbeat, faults. **Done:**
   `0x484D4231`, `0x7F`, 144 MHz from HSE, 10 Hz, 0 faults.
3. Measure tick drift to characterise the clock. **Done:** 17.993 MHz against an
   assumed 18.000 MHz over 10.013 s (-0.04 %), i.e. the crystal path is already
   better than USB needs. The HSI path was measured at +0.4 % and is only the
   fallback.
4. Prove the fault path: force a trap, confirm the record survives a reset.
   **Not done** — this is the one Phase 1 item still open, and it needs a
   deliberate trap build.
5. Exit: a board that boots, self-tests and reports, plus a documented clock
   measurement. **Met** except for the fault-path proof.

## Phase 2 — Board verification

Promote or correct every "probable" pin: sensor channels, bank enables, shift-
register clock/latch, LED transport, USB pins. Uses the checklist in
[PCB_REVERSING.md](PCB_REVERSING.md). Exit: `docs/PINOUT.md` has no unverified
entry that firmware depends on.

Done:

- the twelve sensor channels and their pins, the three bank enables (one-hot,
  active low) and the key map, from the OEM image plus the operator's
  measurements — see [SENSORS.md](SENSORS.md);
- the ADC/DMA configuration and the scan state machine, in the image;
- the debug-channel limits, documented instead of worked around (D-025).

Open: bench confirmation that the raw counts move where the tables say (SENSORS
§10), the shift-register clock/latch, the LED transport and its driver part, the
reset button, and the USBHS PHY's external components.

## Phase 3 — Sensors

ADC + DMA + 3 enables. Calibrate rest/bottom-out values per key, filter, map to
36 key indices. Exit: every key detected, no ghosting, scan under 500 us,
measured.

Done: ADC1 + DMA1 at 18 MHz, 239.5-cycle sampling, 12 conversions per bank, the
one-hot bank interlock, the 1/8 accumulator, per-key baselines, the 36-index map
and the `.noinit` scan block with stage markers. Measured on the board: the image
boots, passes all seven self-tests and reaches scan `stage 4` (ADC configured,
waiting for the first conversion); a published scan (`stage 5`, `seq > 0`) has not
yet been observed, because the debugger halts the core at attach (D-025). Computed
cost 837 µs per scan
([PERFORMANCE.md](PERFORMANCE.md) §4), which is above the 500 µs exit criterion and
is the first thing to fix: the 111 µs settle is inherited from the OEM, not
measured, and the scan is synchronous by design (D-021, and §4 of PERFORMANCE).

Operator confirms all 36 physical keys map correctly and register as input on the
latest `he36_hmk` candidate. Open: quantitative actuation-threshold measurement,
per-key repeatability, cold drift, and the scan-time exit criterion (computed
scan cost is ~837 µs versus the 500 µs target).

## Phase 4 — USB

TinyUSB device with the CH32V305 USBHS controller, high speed, HID keyboard
(plus a vendor/diagnostic interface). Exit: enumeration at 480 Mbit/s on a real
host, reports accepted, no missed releases under load.

## Phase 5 — Application — done

libhmk is integrated through the four hardware interfaces. The generated HE36
keymap maps the 36 sensor-table entries to their matching HID usages; the
configurator metadata describes four profiles, four layers, 36 keys and 32
advanced-key slots. libhmk owns profile, layer and advanced-key runtime behavior;
the default profiles start with the same keymap, while the FN layer deliberately
repeats the base map until secondary functions are assigned. Settings remain
RAM-backed, independently of this phase's typing exit criterion.

The operator confirmed that `he36_hmk` types, with all 36 keys mapped and
registered and operation continuing through multiple unplug/replug cycles.
The default build and optional diagnostic-UART build both compile and pass image
validation; offline checks cover generated metadata/keymaps and the linked
keyboard, generic-HID and raw-HID descriptors. This completes the Phase 5 exit
criterion. It does not close Phase 3's rollover, repeatability, drift or scan-time
acceptance, nor Phase 6's unresolved lightbar color behavior or Phase 7
persistence.

## Phase 6 — Lighting

Key RGB and the bar, DMA-paced off the scan path, presets in slow flash. Exit:
stable animation with no scan-rate regression.

Implemented candidate: independent PB15/TIM1 and PB5/TIM3 PWM/DMA zones,
800 kbit/s profiles, configurable RGB/GRB, conservative brightness caps and an
opt-in RGB/individual/chase diagnostic. Normal and diagnostic candidates pass
offline builds/tests; no PWM candidate has been flashed. Stable visible colors,
wire timings/current and concurrent scan/8 kHz USB acceptance remain open; see
[TESTING.md](TESTING.md#rgb-timerdma-candidate) and D-048.

## Phase 7 — Persistence (release qualification pending)

Goal: configuration/calibration in flash, with bounded wear and recovery across
power cycles. **Do not enable flash persistence** until the design, production
store/driver, host tests, approved target measurements, and recovery path pass.
The legacy probe is inert; `tools/peek.py` does no live reads, the persistence
wrapper fails closed, and `tools/flash.ps1` refuses probe-named images and both
audited legacy probe hashes. ELF validation also rejects known flash/store
writer entry points in newly built `he36_flashprobe` images; this is a guardrail,
not a security boundary against direct loaders or renamed/custom writer code.

The opt-in HE36 settings candidate has a pinned
[commissioning and recovery procedure](FLASHING.md#he36-settings-candidate).
That procedure records the host evidence for this particular candidate and
allows the first hardware test to gather evidence. The qualification cycles
below are a release requirement and begin after commissioning.

Ordered slices and gates:

1. **Containment + requirements — host only.** Preserve the fail-closed probe
   controls. Agree supported payload sizes/alignment (including odd, empty and
   maximum cases), schema/versioning, concurrency, capacity/endurance, migration,
   rollback, corruption handling, and exact recovery behavior. Exit: reviewed
   contract with unresolved decisions explicit.
2. **Partition and map guard — host only.** Select a bounded persistence extent;
   prove it is disjoint from the image, reserved settings window, all scratch
   sectors and future-linkable sections. Add linker/map/ELF assertions. Exit:
   reproducible artifacts show a non-overlapping layout.
3. **Production flash/store hostification — host only.** Initial tests now run
   production `store.c` against a fake NOR backend and production `flash.c`
   against a fake register/flash backend. The latter validates software control
   flow only, not silicon register semantics or timing. Requirements and the
   transactional format remain incomplete: specify metadata+payload integrity,
   wrap-safe sequence ordering, a final commit marker, and preserve the last
   valid copy. Expand the fault matrix to every erase/program/verify/commit
   boundary. Exit: reviewed design and deterministic passing host fault matrix;
   device persistence still disabled.
4. **Service and recovery design — host first, target gate later.** Define the
   acceptable USB/sensor interruption and prove save scheduling/quiescence. If
   erase/program stalls the polled service path and cannot meet the budget without
   changing the prohibited SRAM-code split, stop and redesign. Specify update,
   migration, rollback, factory reset and corrupt-record behavior. Exit: reviewed
   recovery and timing plan with no automatic destructive retry on missing or
   invalid data.
5. **Commissioning — hardware gated.** Only after slices 1–4 pass, separately
   authorize the exact target, image digest, address range and
   read/reset/erase/program action in the current session. Pass the authorized
   digest to the flash tool; its integrity check does not grant authorization.
   Measure clock transitions, access-clock and controller status, real operation
   extents/timing, USB/sensor behavior, and
   recovery. Keep records of exact image hash, raw output, range and results.
   Earlier authorization does not carry forward. No option bytes, read
   protection, SRAM-code split, or ROM bootloader access.
6. **Qualification — host + hardware gated.** Complete host fault injection,
   then separately authorize any power-cut/cold-retention tests. Qualification
   requires 1,000 true power-off cycles (not debugger resets), each with the
   exact build/device identity and expected/observed configuration recorded.
   No failed cycle may be retried away or omitted.
7. **Release — explicit review gate.** Enable persistence only after all above
   evidence, recovery/rollback drill, zero unexplained mismatches, and the full
   1,000-cycle criterion are reviewed and signed off. Any mismatch returns the
   project to blocked status.

Remaining sprint work is host-only: finalize the storage/API and failure
contracts, specify metadata integrity and a final commit marker, expand the
fake-backend fault matrix, review the partition policy, and specify evidence
fields and exact approval points. Sprint exit is reviewed decisions and
automated containment checks—no device read, reset, flash, erase, power-cut, or
persistence enablement. Detailed findings, assumptions and evidence
requirements are in [`docs/VALIDATION_REPORT.md`](VALIDATION_REPORT.md).

## Phase 8 — Hardening

Soak test, ESD/power-cycle robustness, performance budgets verified, recovery
drill executed on purpose, final documentation.
