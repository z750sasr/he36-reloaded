# Independent Validation Report

For the newer opt-in HE36 journal, see the [image-specific commissioning review](FLASHING.md#he36-settings-candidate). The legacy driver and probe audit below is historical. The release qualification requirement still applies.

## Scope and status

**Current status: Phase 7 persistence is not safe to enable.** This report records read-only Codex reviews, source verification, host tests and containment work. It is not hardware acceptance. The roadmap's Phase 7 exit is 1,000 true power cycles with configuration intact; no such evidence exists.

The current keyboard configuration remains RAM-backed. No hardware tool, debugger read, reset, flash, erase, device probe, or deployment operation was performed during this audit. No credentials were sent to Codex.

## Requirements and baseline

- `AGENTS.md` controls device operations: no debugger read/reset/flash without explicit authorization for that exact action in the current session; prior authorizations do not transfer. Persistence stays disabled until reviewed and recovered safely.
- `docs/ROADMAP.md` defines Phase 7 as settings persistence with a documented write-blocking strategy and **1,000 power cycles**.
- Codex connectivity: `codex --version` -> `codex-cli 0.172.0`; `codex login status` -> `Logged in using ChatGPT`.
- One initial Codex invocation failed because the workspace has no `.git`; the actual audit succeeded with `--skip-git-repo-check` and `--sandbox read-only` from the project root.
- Baseline command: `tools/build.ps1 -Clean -BuildDir build-codex-audit-baseline`.
  - All built image ELF validators passed; `he36_hmk` passed its image checks.
  - Host suite: **34 Python tests; 196,398 C checks; zero failures**.
  - The build said “Nothing was flashed.”
- Codex independently audited source; a separate read-only planning review proposed a dependency-ordered, host-first Phase 7 roadmap. Neither agent edited files or accessed hardware. Findings and plans are engineering advice, not hardware evidence.

## Findings, severity, evidence, and disposition

| Severity | Finding | Evidence / root cause | Proposed resolution | Status |
|---|---|---|---|---|
| Historical blocker | Legacy probe save rejected odd payload | The removed legacy `main_flashprobe.c` used 49 bytes; the experimental production store still rejects odd-length writes. | Specify alignment/serialization in the future store contract. | Host-test finding; not hardware evidence. |
| Blocker | Legacy probe could repeat destructive work | The removed implementation selected read-only mode only by reading the persistence record; a missing/corrupt marker fell into A–E writes again. | Keep inert; design any replacement from explicit one-shot authorization and read-only defaults. | Confirmed in archived source/artifact; current source is inert. |
| Blocker | Legacy readout could report false success | The removed reader printed verdict text but returned success for decoded blocks without validating required evidence. | Keep live read blocked; design a new capture schema and parser only after review. | Confirmed in archived source; current `peek.py` always blocks. |
| High | Recovery workflow can report success after failed restore | `tools/persist_check.ps1` previously treated decoded reads as success and printed restore failure without making the final process status fail. | Keep workflow blocked until it propagates each failure and validates recovery independently. | Confirmed by source; entire legacy wrapper now fails closed without device operations. |
| High | Clock assumptions are unsafe/unverified | Probe ignores clock transition return values; no flash writer access-clock guard. WCH example cited in project says <=60 MHz; 144 MHz HCLK / 2 is 72 MHz. Existing transition routine and clock source/status need reference-backed review. | Establish supported SCKMOD/HCLK operation and checked clock switching before any hardware write. | Source concern confirmed; part behavior still requires authoritative reference/evidence. |
| High | Scratch/write extents overlap future linkable slow flash | `flash.c` allows writes through all of the slow array; linker allocates `.slow_text`/`.slow_rodata` from `0x08020000`, the probe's sector C. | Single reviewed partition map, linker/ELF constraints, exact-range guards for entire erase spans. | Confirmed structurally; currently linked slow sections were not shown to overlap in the baseline ELF. |
| High | Probe tests overwrite controls / weak checks | A/B/C share pattern; D checks one word; store slot can coincide with one tested sector. Probe may program after failed erase. | Disjoint sectors, unique patterns, dirty starting state, complete comparisons, operation dependency gates. | Confirmed by source; no hardware run. |
| High | Flash controller driver success/status reporting needs review | `platform/ch32v305/flash.c` requires observing BSY start, has a separate start wait counter, and clears flags before reporting; fast-page API does not match documented fast-mode unlock path. | Reference-backed operation-specific state machine; preserve raw status and error details; test against fake registers. | Codex finding verified in source at a high level; hardware semantics/timing unverified. |
| High | Experimental store is not fully transactional | CRC covers payload only; no independent final commit marker. Sequence selection is now modular/wrap-aware and covered in fake-NOR tests. | Define new versioned record, CRC critical metadata, commit unit last, preserve old record. | Source-confirmed; hardware power-cut behavior unknown. |
| Medium | Payload contracts need specification | Store requires even-length payloads; odd-length serialized data needs an explicit format/padding contract. Empty-payload load is now host-tested and supported. | Define alignment, serialization, capacity, and empty-value behavior. | Source/host-test finding. |
| High | Production flash/register driver lacks host tests | Production `store.c` is now host-tested against a fake NOR backend with partial erase/program prefix and read/verify fault injection. `flash.c` controller-register logic is still not host-tested. | Add a fake register backend and check controller state/status/range cleanup. | Store host simulation passed; controller coverage remains open. |
| High | USB service during flash operation unproven | Probe masks interrupts and waits synchronously; keyboard USBHS is polled. Executing from the same flash array while it is busy may stall instruction fetch. | Define safe execution context and measure worst-case USB/scan gap before production persistence. | Architectural risk confirmed; actual stall and timing require hardware. |
| High | Capacity/endurance/schema/update requirements incomplete | Store has two 4 KiB slots with 2 KiB record cap; libhmk virtual cache is 8 KiB. No qualified endurance/write-rate or firmware-update compatibility evidence. | Bound serialized state, wear budget, migrations, rollback preservation and factory reset policy. | Requirement gap confirmed; needs owner decisions and measurements. |
| Release blocker | Phase 7 acceptance evidence absent | Roadmap requires 1,000 power cycles. No independent cold retention, brownout/power-cut, concurrent USB, or 1,000-cycle record exists. | Gate release on captured, hash-bound hardware evidence and recovery acceptance. | Outstanding and hardware-gated. |

Codex additionally observed that old diagnostic artifacts under historical build directories are stale and must not be treated as release candidates. A later post-change review found a concrete 4,136-byte destructive legacy probe binary in ten historical build directories, SHA-256 `7a2bed4bffdf5ca74366097903466082b97e98c75ff9cb5a530af4e39e2f295d`, with linked erase/program/store-save routines. The current flash wrapper now rejects this and the previously documented legacy digest, including renamed copies; the archival artifacts are retained, not deleted. Codex also noted dependency path coupling to local `C:/GitHub` directories; the local paths are present in this environment, but relocation/reproducibility remains an improvement item.

## Implemented containment / tests in this pass

- `tools/peek.py`: now unconditionally blocks and performs no device reads. Legacy captures are not accepted as evidence; a replacement capture format must be designed and reviewed.
- `tools/persist_check.ps1`: legacy destructive workflow is quarantined. Normal invocation exits nonzero without invoking flash/read/restore tools. `-DryRun` reports blocked and performs no device action.
- `tools/restore_kbd.ps1`: disabled fail-closed stub; exits nonzero without reading a backup or invoking a device tool. The historical recovery recipes were removed from `docs/RECOVERY.md`.
- `tools/validate_elf.py`: optional `--flashprobe-inert` check rejects known production flash erase/program and store-save symbols; CMake enables it for every new `he36_flashprobe` build. This is a named-symbol guardrail only, not a security boundary.
- `src/app/main_flashprobe.c`: source is an unconditional inert loop; the unsafe implementation and compile-time enable switch were removed. New builds are structurally valid inert probe images, not persistence tests.
- `tests/test_peek_probe.py`: host regression checks now cover inert source, blocked normal wrapper, no-read legacy reader, filename denial, and rejection of renamed archived writer hashes. The exact-artifact check runs only when one of the identified historical binaries is present.

These are containment, host-only store simulation, and report-integrity changes. They do **not** qualify `flash.c`, provide a complete transactional format, prove retention, authorize device operations, or enable Phase 7. Historical build directories still contain unsafe artifacts; controls in this repository do not prevent a user from bypassing the wrapper and loading them directly. Preserve them for forensic reference and never use them.

## Roadmap / implementation sequence

1. **Contain probe and make evidence honest (host only):** keep the target inert, legacy reader blocked, and common flash wrapper denying known probe names/hashes. Do not revive the old writer. Any replacement diagnostic workflow requires a new design, independent review, strict per-run evidence, and separate exact-action operator authorization. Add fake-tool and malformed-output tests.
2. **Define flash/clock primitives (host only):** confirm the part's documented flash clock/access rules, correct clock transition state machine, build a testable flash backend, make ranges partition-aware and operation status reliable. Keep fast-page operations unavailable unless specifically required.
3. **Transactional store and fault injection (host-only implementation):** specify schema/capacity, metadata CRC, wrap-safe sequences, final commit unit, behavior on blank/corrupt/unknown versions, and interrupted save/reset. Inject failure at every erase/program/verify/commit point.
4. **Authorized diagnostic measurements (hardware gated):** only after host gates, independent review, and separate authorization for the exact device, image, address range, action, recovery image, debugger steps and power-cut method in the current session. Measure clock, status, erase/program extent, service interruption, cold retention and neighboring sectors without auto-repeat or implicit destructive fallback.
5. **Integrate user settings and prove USB behavior (hardware gated):** preserve RAM-backed runtime state; require explicit/coalesced saves; no boot/per-keystroke writes. Confirm USB polling, scan timing, watchdog, recovery, save latency, migrations and update/rollback safety.
6. **Phase 7 qualification:** freeze image/dependencies/layout and recovery path. Record every true cold cycle, expected sequence and complete payload digest; pass all 1,000 cycles. Track power-loss cut tests separately.

Keep persistence disabled, the existing probe quarantined, broad slow-flash writes blocked, and the production keyboard on its RAM backend until every gate passes.

## Remaining issues / next action

- Repair/replace the flash driver and store; no persistence implementation should be enabled.
- Redesign the probe and recovery system; current tool is intentionally blocked.
- Verify clock/flash-controller rules and USB service behavior on hardware only after source-level safeguards and exact per-operation authorization.
- Independently confirm the recently flashed `he36_hmk` boots, enumerates and handles rapid press/release input; this audit did not inspect the device.
- Complete the Phase 3 sensor/actuation and Phase 6 lighting requirements separately; Phase 7 completion does not imply those are accepted.

## Post-change review and validation (2026-11-26)

> Historical build records elsewhere in this report predate the latest fake
> register-backend addition. The final host/build results are listed below.

A read-only Codex post-change review identified the second archived writer digest
and stale documentation. The review independently matched its BIN to ELF load
segments and confirmed erase/program/store-save symbols. That finding was checked
locally; the current build artifacts are separately confirmed to have no linked
platform erase/program or production-store-write symbols. Historical artifacts
remain on disk, so the wrapper is a guardrail, not protection from direct loaders.

Fresh checks, all host-only:

- `tools/test.ps1 -BuildDir build-host-audit-final`: **45 Python tests,
  219,164 store/logic C checks, and 59 fake-controller checks; zero failures**.
  Regression coverage includes disabled legacy read/status/revive/replug entry
  points. Production `store.c` runs against a fake NOR backend; tests cover
  empty/max payloads, CRC, capacity, sequence wrap/tie ordering, corrupt-newest
  fallback, every partial-sector-erase and partial-program halfword prefix, and
  verify/read failures. Production `flash.c` runs against a fake register/flash
  backend for range guards, unlock/lock, erase/program control flow, status,
  timeouts, and cleanup. Both backends are host simulation only and do not
  qualify physical controller semantics, real flash behavior, power loss, USB
  interruption, or persistence.
- Focused `tests.test_validate_elf`: **13 tests passed**, including inert probe
  writer-symbol validation and existing descriptor/RGB guards.
- Focused persistence quarantine tests (before the final disabled-tool checks):
  **8 tests passed**, including wrong-digest rejection, renamed archived-writer
  rejection, fail-closed persistence wrappers, and the disabled restore wrapper.
- `tools/build.ps1 -Clean -SkipTests -BuildDir build-phase7-final-normal`:
  all six images built and passed ELF validation; `he36_hmk` is 38,308 bytes,
  SHA-256 `4c48ad2cb673a95da010b6fba151f49d110ecf8fedd500a8e63864059cdf1228`.
  The generated `he36_flashprobe.json` passed `flashprobe.no_writer_symbols`.
- `tools/build.ps1 -Clean -SkipTests -DiagUart -BuildDir build-phase7-final-uart`:
  all six images built and passed ELF validation; diagnostic-UART `he36_hmk` is
  38,396 bytes, SHA-256
  `3ca62a71fbdb1113f9e2cff958e4c687b389860f63fe5ee6e44e6d992f3b57cf`. Its
  generated `he36_flashprobe.json` also passed `flashprobe.no_writer_symbols`.
- No hardware tool, debugger, reset, flash, erase, device read, or power-cycle
  operation was performed. No firmware was flashed.

Persistence remains disabled throughout host work. The record/API, partition,
endurance, migration, rollback, and service-interruption contracts need review.
Production `store.c` has initial fault-injection coverage against a fake NOR
backend; production `flash.c` has initial fake-register software-state coverage.
Reference-backed CH32V305 register/timing review, silicon validation, and
requirements review remain open. Only after all design and host gates should
separately authorized hardware commissioning and power-cut/cold-retention work
be considered. The final gate remains 1,000 true power-off cycles with complete
per-cycle identity and configuration evidence.

**Status: containment and host-only store coverage improved; not a release or
security boundary. Phase 7 remains blocked. Production flash-controller defects
and hardware unknowns remain; all 1,000 true power cycles are outstanding; and
legacy binaries remain in historical build directories. The restore wrapper is
disabled and recovery documentation has no approved procedure. This does not
establish hardware safety.

Historical-instruction audit: actionable debugger sequences were removed from
D-018, D-025, D-033, D-035, and D-038; these records retain concise historical
dispositions only. `tools/read_state.py`, `tools/boot_probe.py`,
`tools/status.ps1`, `tools/revive.ps1`, and `tools/replug_check.ps1` are disabled
fail-closed stubs. Related sensor, USB, testing, and progress documentation no
longer presents those tools as approved workflows. `docs/PCB_REVERSING.md` is a
non-operational summary; its former powered-probing, debugger, read-protection,
and measurement recipes are removed. `docs/PERFORMANCE.md` labels probe-derived
measurements historical and non-authorizing. Remaining mentions of debugger
commands are contextual evidence, not instructions. Continue to follow
`AGENTS.md`, `FLASHING.md`, and `RECOVERY.md`; none authorizes a device operation
by itself.
