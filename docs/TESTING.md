# Testing

> **Hardware procedures below are historical test descriptions, not current
> authorization or an approved recovery/acceptance plan.** Read
> [`FLASHING.md`](FLASHING.md) and [`RECOVERY.md`](RECOVERY.md) first. Any
> debugger read, reset, flash, erase, or physical power cycle needs explicit
> authorization for that exact action in the current session. Host-only commands
> and static validation do not access the keyboard.

The host suite covers firmware logic (latest run: 45 Python tests, 219,164 C
checks, and 59 fake-controller checks; zero failures) including production
`store.c` against a fake NOR backend and production `flash.c` against a fake
register backend. The fake
flash-controller tests validate the production driver's software state flow
only: they do not validate physical register semantics, silicon timing, erase
behavior, brownouts, flash contents, USB/sensor interruption, or persistence.
Python regressions cover
reset-entry, linked HID descriptors, generated libhmk keymap and metadata,
analog-reader formats, HID retry/watchdog guards, and quarantine wrappers. A static ELF validator runs in every build; check counts vary by image.
Hardware procedures are not part of this current test workflow. Older acceptance
notes reference `tools/replug_check.ps1` and `tools/read_state.py`; neither is an
approved current hardware workflow.

## 1. Host unit tests (latest run: 45 Python tests, 219,164 store/logic C checks, and 59 fake-controller checks; passing)

```powershell
./tools/test.ps1
```

The C testable modules are plain C with no register access at their core, so
they compile for the host with the Zig C compiler from the `ziglang` wheel. The
Python regression suite exercises reset-entry decoding, HID descriptor
parser/contract checks, the libhmk keymap generator's legend-to-HID mapping, profile/keymap metadata
contents and generated-header freshness, and `tools/hmk_analog.py` request/response
packing, bank boundaries, single and repeated measurement summaries, and
rejection of empty or mismatched captures. The analog reader tests are
offline only; they do not establish Windows raw-HID behavior or sensor
acceptance on the keyboard. Neither suite needs an emulator or hardware.

| Suite | What it proves |
| --- | --- |
| `test_clock_plan` | PLL arithmetic: 144/96/72/48/12 MHz, multiplier codes (180->0, 65->13, 160->15), rejection of impossible multipliers, error codes, NULL handling |
| `test_crc32` | CRC-32/ISO-HDLC known answer (`123456789` -> `0xCBF43926`), empty input, incremental == one-shot, single-bit flip changes result |
| `test_mailbox` | magic/ABI reset, boot counter increments, command consumption clears the word, log truncation to `sizeof(log)-1` with NUL |
| `test_sensor_map` | the whole HE36 wiring model: 12 conversion channels, the channel-to-pin table, the scan-slot-to-physical-column permutation, the three one-hot bank codes and their active-low driving, key index <-> (bank, slot), the 36 key names and HID usages (unique, no collisions), the 8x12 mux matrix (only codes 1/2/4 map keys), and the 1/8 smoothing accumulator's convergence and dead band |
| `test_gen_he36_libhmk` | key legend/HID usage agreement, uniqueness, four-profile/four-layer metadata and default keymaps, freshness of the committed libhmk keymap/configurator metadata, and read-only behavior when generated files are stale |
| `test_hmk_analog` | read-only `COMMAND_ANALOG_INFO` request format, response decoding across both 21-key chunks, validation errors, and single/repeated rest-press summaries |
| `test_hid_nonblocking` | polled-USB HID sender has no busy wait, reports retry every layout pass and sent snapshots advance only after TinyUSB accepts a report; verifies watchdog feed/arm hooks in the libhmk port |
| `test_peek_probe` | persistence probe is inert, ELF/source wrappers reject known writer paths and legacy digests, and read/persist workflows fail closed without hardware access |
| `test_validate_elf` | HID, RGB layout and quarantined flashprobe ELF guard behavior, including rejection of linked production writer symbols |
| `test_store_fake_flash` | production store on a NOR fake: empty/max payload, CRC, load capacity, sequence wrap/tie order, corrupt-newest fallback, and preservation of the previous valid slot through every partial-sector-erase and partial-program halfword prefix, verify failures and final-read failure. Does not model controller status/timing, real erase behavior, power integrity or USB interruption. |
| `test_flash_controller` | production `platform/ch32v305/flash.c` against a fake register/flash backend: range/alignment guards, unlock/lock, sector/page erase, halfword programming, read/verify/blank checks, write-protect flags, missing operation-start evidence, stuck-BSY timeout, and cleanup. This is a host model of software control flow, not qualification of CH32V305 register semantics, timing, physical flash, power loss, USB/sensor interruption, or persistence. |
| `test_usb_watch` | the hot-replug ladder: no action ever before a host frame has been seen (a charger must not reboot the board), re-attach 400 ms after silence, then rebuild / re-attach / rebuild / chip reset at 800 ms intervals, the five-attempt budget and `gave_up`, suspend suppressing the whole ladder, a short gap being tolerated and measured, the 11-bit frame counter wrap-around, a fresh boot after a self-reboot arming nothing, a mount flag that must not veto the silence ladder, and the second failure mode: traffic that never becomes a mounted device (rebuild after 3 s, at most three times) versus a slow enumerating host that is left alone |

The sensor suite is the guard rail against the most expensive class of bug on
this board: a permutation that is wrong in one place and plausible everywhere.
It checks the tables against each other rather than against themselves, e.g. every
conversion slot's channel must map to the pin that the column table names.

The clock tests deliberately cover the awkward values: 12 MHz (multiplier 1.5
would be wrong here), 65 MHz (code 13 = 6.5x), 160 MHz (code 15 = 16x), and
20 MHz which has no representable code and must be rejected rather than
silently rounded.

## 2. Static image validation

This is host-only and does not access the keyboard. It does not authorize any
hardware procedure described in historical sections below.

Runs as a build step, also standalone. Check count depends on the image: the
keyboard image validates its custom keyboard/vendor reports, while `he36_hmk`
validates libhmk's keyboard/NKRO, generic HID and raw-HID descriptors.

```powershell
python tools/validate_elf.py \
    --elf build/artifacts/he36_kbd.elf \
    --bin build/artifacts/he36_kbd.bin \
    --manifest build/artifacts/he36_kbd.json
```

Do not hard-code the check count in a test expectation. The validator parses the
ELF32 itself (no pyelftools dependency) and checks:

- identity: `ET_EXEC`, `EM_RISCV`, entry `0x08000000`, `_start` there;
- reset: `.init` at the origin, first opcode is a `jal`, and the binary's first
  bytes equal the ELF section;
- vector table: exactly 416 bytes, 64-byte aligned, at the expected image
  offset, slot 0 = initial SP, all handlers inside fast flash, HardFault and
  SysTick non-zero, binary copy identical;
- placement: every allocated section inside flash/SRAM, nothing but the mailbox
  and the scan window above the stack floor, no executable RAM, no overlaps;
- scan window: the `.noinit.he36_scan` block is placed at exactly `0x20007E00`
  with the documented size, outside the stack and outside `.bss`, so a reset
  cannot move it and the linker cannot merge it away;
- program headers: at least one flash segment, flash segments below the config
  window, RAM segments below the stack floor;
- symbols: the full linker contract is present, `_estack`, `_ebss`,
  `_data_lma` sane;
- image: non-empty, 4-byte aligned, below the config window;
- integrity: CRC-32 and SHA-256 of the binary, emitted into the manifest;
- quarantined flashprobe: its explicit build validation rejects known flash/store writer symbols.

A failure exits non-zero and stops the build. The checks are the contract, not
a suggestion: fix the code, not the validator.

The Python regression suite runs as part of `tools/test.ps1` via discovery of
`tests/test_*.py`. The generated-header check is also available directly with
`python tools/gen_he36_libhmk.py --check`; it verifies both committed headers
without writing files. The descriptor tests include the three linked libhmk report
contracts (keyboard/NKRO, generic HID, raw HID) as well as the custom keyboard
and vendor-descriptor path in the firmware validator.

The libhmk analog reader is Windows-only for live hardware access. No live reader command is authorized by this document; its offline packet/summary tests do not require hardware. Historical interfaces were:

Do not run these historical commands against a device without exact current-
session authorization and an image-specific reviewed plan.

Indices are zero-based. `measure` captures rest and held-press samples and
reports the ADC movement and normalized distance for each press, the spread
across repetitions, and whether each reached the current
`DEFAULT_ACTUATION_POINT` of 89. It is read-only and does not change thresholds.
The raw-HID reader has completed one live, uncontrolled 36-key snapshot over
`MI_02`. That confirms the read transport for that session only; it does not
establish actuation or repeatability. The guided `measure` mode has not captured
press data because its attempted run had no interactive input. Windows Code 43
enumeration or a non-libhmk image prevents live access.

The retired `tools/read_state.py` and `tools/status.ps1` are disabled stubs;
there is no supported offline parser command in those entry points. Any retained
host-only verdict tests are separate from live-device workflows and do not
validate hardware or authorize an acceptance run.

## 3. Build matrix

| Variant | Command | Status |
| --- | --- | --- |
| default (no console) | `./tools/build.ps1 -BuildDir build -LedLevel 0` | passes in the Phase 5 completion run |
| diagnostic UART | `./tools/build.ps1 -DiagUart -BuildDir build-uart -LedLevel 0` | passes in the Phase 5 completion run |
| host tests | `./tools/test.ps1` | passes |

The two firmware variants exist because the console must not silently creep into
the shipping image: `HE36_DIAG_UART=1` is an explicit build-time choice that
drives PA9/PA10.

## 4. Runtime self-test (runs in the image)

Executed once at boot, before the main loop, and re-runnable through the
mailbox command `SELF`:

1. **RAM march** over the unused region between `.bss` and the stack floor
   (skips the mailbox), pattern `0x55555555`/`0xAAAAAAAA`.
2. **CRC-32 known answer** on the string `"123456789"` -> `0xCBF43926`.
3. **FPU**: single-precision add/multiply/compare with known results. The ABI is
   `ilp32f`, so a broken FPU is a silent wrong-answer bug otherwise.
4. **Tick**: the 64-bit counter must advance and never go backwards over a
   short busy wait.
5. **Clock plan**: the running SYSCLK must match the value the PLL code
   computed.
6. **Layout**: at least 1 KiB between `_ebss` and the stack floor.
7. **Vectors**: slots 2..103 all point inside fast flash.

Results land in `selftest_status` (bitmask) and `selftest_detail` in the
mailbox. A failure is reported, never fatal.

## 5. Historical hardware-in-the-loop notes (not an approved procedure)

The historical checklist below required mailbox reads, debugger halt/resume,
and direct clock-register manipulation. It is retained as context only and is
not an approved procedure. No hardware action is authorized by this section.

### Historical Phase 2 sensor-path procedure (not approved for execution)

This historical checklist used flashing, physical power cycling, debugger
reads, and key presses. It is retained as a record of prior validation ideas,
not as an approved sensor procedure. A future plan must specify the exact image,
read method, physical actions, authorization, and evidence criteria.

Historical replug, cold-start, and lighting acceptance notes are intentionally
omitted here because prior recipes required debugger reads, flash, and physical
power manipulation. See [`FLASHING.md`](FLASHING.md) and
[`RECOVERY.md`](RECOVERY.md); a future hardware plan must be independently
reviewed and explicitly authorized for each action in the current session.

## RGB timer/DMA candidate

**Offline validated; not flashed or electrically measured.** Driver:
`bsp/he36/led_strip.c`, pure encoder/patterns: `bsp/he36/led_encode.c`.

### Retained key waveform and bar PWM candidate

`clock_plan.c` selects HCLK 144 MHz and APB1 /2 = 72 MHz. The key strip retains
its prior SPI2/PB15 route: SPI2 /32, mode 0, 8-bit MSB first, `0 -> 1000`,
`1 -> 1110`, GRB, with DMA feeding DATAR. The five-pixel bar uses TIM3_CH2/PB5
at nominal 800 kbit/s. Calculated timings (not scope-verified), in ns:

| Zone/transport | T0H | T0L | T1H | T1L | bit period |
| --- | ---: | ---: | ---: | ---: | ---: |
| Keys: SPI2 2.25 MHz / four symbols | 444.4 | 1333.3 | 1333.3 | 444.4 | 1777.8 |
| Bar: TIM3 PWM/DMA | 312.5 | 937.5 | 798.6 | 451.4 | 1250 |

The key waveform is preserved for compatibility with the previously working
key route; no LED model or datasheet compliance is claimed. Scope both MCU pins
and first LED DINs. SPI-DMA inter-byte gaps under ADC contention also need
measurement. Neither timer calculations nor the source schedule establish
actual wire timing.

### Datasheet revision comparison

Primary manufacturer PDF contents inspected (not an identification of fitted parts):

| PDF / page | T0H | T0L | T1H | T1L | reset low |
| --- | --- | --- | --- | --- | --- |
| [Worldsemi legacy WS2812B](https://cdn-shop.adafruit.com/datasheets/WS2812B.pdf), p3, unnumbered revision | 250–550 ns | 700–1000 ns | 650–950 ns | 300–600 ns | >50 us |
| [Worldsemi WS2812B V5](https://addressable.wiki/datasheets/worldsemi/ws2812b-v5-c114586.pdf), p3 | 220–380 ns | 580–1000 ns | 580–1000 ns | 580–1000 ns | >280 us |
| [Opsco SK6805-EC15 rev05](https://www.ledlightinghut.com/files/SK6805-EC15-REV-05-EN.pdf), p7 | 200–400 ns | >=800 ns | 580–1000 ns | >=200 ns | >80 us |
| [Opsco SK6805-EC15-001 A/1](https://addressable.wiki/datasheets/opsco/sk6805-ec15-c2890035.pdf), p7, 2025-08-07 | 200–400 ns | >=700 ns | >=700 ns | >=200 ns | >200 us |

Rev05 requires period >=1.2 us; A/1 allows 0.9–20 us. The bar's
312.5/937.5/798.6/451.4 ns target fits legacy WS2812B and both SK6805 sheets,
but **not V5 T1L**. There is no 1250 ns solution meeting both V5's >=580 ns
T1L and A/1's >=700 ns T1H. The retained key SPI timings are not asserted to
meet any of these sheets. Identify the fitted parts before claiming either zone
is datasheet-compliant. No reliable XL-1515RGBC-WS2812B revision was
established; compatibility with that name is not claimed. Signal voltage is another open requirement: the legacy WS2812B
sheet requires VIH >=0.7*VDD (3.5 V at 5 V); MCU output around 3 V does not
prove adequate logic margin or the presence of a level shifter.

### Peripheral and performance design

RM v2.4 clock tree: timer = PCLK for APB /1, otherwise 2*PCLK. TIM3 receives
144 MHz from APB1=72 MHz. Initialization reads RCC CFGR0, requires PLL
selected, HCLK /1 and SystemCoreClock 144 MHz; it leaves PB5 low on failure.
This verifies the configured tree, not oscillator frequency on a scope. PSC=0,
ARR=179, CCR0=45 and bar CCR1=115. No APB, system, ADC or USB clock changes.

The bar uses TIM3_UP/DMA1 ch3, byte SRAM source to halfword CCR
(zero-extension per RM table 11-1). Keys use SPI2_TX/DMA1 ch5 with byte
transfers to DATAR. Both DMA channels are LOW priority; ADC1 keeps ch1 HIGH.
USBHS has its own endpoint DMA. The bar PWM preload pipeline clocks each bit on
UPDATE, with two zero-duty terminal entries; after DMA completion the timer
remains low. A wrap-safe state machine enforces >=320 us low before another
transfer. Waveform storage is 480+122 = **602 bytes**, plus 123 shadow-color
bytes and small state. Setters never touch active DMA memory. Encoding advances
at most one pixel per poll; zones are round-robin. No waits, interrupt masks,
DMA IRQs, pump calls or polling inside a waveform. The ELF validator checks
both DMA arrays in SRAM and hot functions in fast flash. SPI DMA gaps under
ADC contention, CPU encoding wall time, worst loop latency, actual 8 kHz report
delivery and scan jitter still need measurement.

### Current and startup policy

Brightness is capped before percent scaling: libhmk <=32/255/channel, custom
100 mA-descriptor images <=2/255/channel; black padding never illuminates.
Using a conservative 60 mA full-white estimate per LED, 41 LEDs at cap32
would be ~309 mA LED channel current; cap2 ~19.3 mA, **excluding quiescent
and MCU/sensor current**. Those are estimates, not verified current limits.
No lit frame is allowed before USB configuration or during reported suspend;
the next frame blanks both zones, preserving desired colors for resume.
PA9/PA10 existing power policy is unchanged (not toggled as a diagnostic).
Verify supply current/rail stability; stop if over budget, unstable or hot.
The optional UART build shares PA9 with an existing enable: compile check only,
not a deployable RGB diagnostic. Do not flash it for lighting acceptance.

### Reproduce and accept

```powershell
./tools/build.ps1 -BuildDir build-rgb
./tools/build.ps1 -BuildDir build-rgb-test -RgbDiagnostic
# optional independent order overrides: -KeyOrder 0 -BarOrder 0 (0 RGB, 1 GRB)
```

Normal libhmk image: dim neutral keys, solid red bar, unchanged 2 s keepalive.
Diagnostic libhmk image: 500 ms/step; 0–2 solid RGB both zones; 3–38 individual
key LEDs (bar off); 39–43 individual bar LEDs (keys off); 44–79 simultaneous
blue key/red bar chase; 80–82 steady-red keys with bar-only RGB. Repeats after
41.5 s. Single-pixel sequence is in wire order, not physical key order.

The candidate and former instrument checklist are historical. No later image,
power cycle, scope capture, device read, or lighting acceptance is authorized by
this section. Any future measurement needs a separate reviewed plan and exact
current-session authorization; build and ELF results alone are not hardware
evidence.

## 6. What is explicitly *not* tested yet

- The scripted replug acceptance run above has not been executed. The operator
  reports that the latest `he36_hmk` candidate continued working through multiple
  unplug/replug cycles, but the exact cycle count, rail behavior and recovery
  counters were not recorded.
- The operator confirms that all 36 physical keys map correctly, are registered,
  and produce host input. A quantitative actuation-threshold measurement and
  rollover checks remain open; the per-key behavior has not been recorded as a
  measured report/counter test.
- The deployed software-GPIO image changes bar colors every two seconds despite
  constant-red source intent (operator report). The revised hybrid candidate
  retains SPI2/PB15 for keys and uses PWM/DMA for the bar; it was flashed after
  the restore attempt. Programmer write/start was accepted, but cold boot,
  electrical timing, visible-color, supply current and concurrent scan/USB
  performance acceptance have not been confirmed.
- Quantitative sensor behavior in [SENSORS.md](SENSORS.md): actuation threshold,
  per-key repeatability, polarity margin and settling time. The operator confirms
  the latest libhmk image maps/registers all 36 keys and reaches the host, but no
  threshold measurement has been made.
- Pin conflicts on footprints that were never traced.
- Thermal or current draw.
- Flash write cycles of the reserved config window.
- Behaviour with the OEM bootloader still installed (the image assumes it is
  replaced).