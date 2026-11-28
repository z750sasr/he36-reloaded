# libhmk audit and CH32V305 compatibility

Audited tree: `C:\GitHub\libhmk` at commit `1d2b2e2`
(2026-10-11). Licence GPL-3.0 (`LICENSE` present at the repository root).

The question this document answers: *can libhmk be the application layer for a
CH32V305 keyboard without forking it?*

## 1. Shape of the library

```
src/                 portable application layer (~130 KiB of C)
  main.c             boot, scheduling, main loop
  matrix.c           key scanning, debouncing, analogue->key logic
  advanced_keys.c    rapid trigger, per-key actuation, snap tap, ...
  layout.c keycodes.c hid.c usb_descriptors.c xinput.c
  commands.c         host/console command interface
  eeconfig.c wear_leveling.c flash.c migration.c crc32.c
  distance.c         Hall-effect distance model
src/hardware/<mcu>/  one driver per MCU: at32f405xx, stm32f446xx
include/hardware/    the four interfaces a port must implement
scripts/             PlatformIO glue: JSON -> C macros, build flags
keyboards/<name>/    keyboard.json + keymap + hardware description
```

Existing MCU ports: **AT32F405** and **STM32F446**. Both are Cortex-M4F with
TinyUSB support. Neither is CH32V305. So a new port is required — but the
library was designed for exactly that: four headers define the contract.

## 2. The hardware interface (the whole porting surface)

| Header | Functions / macros | What a CH32V305 port must do |
| --- | --- | --- |
| `hardware/board_api.h` | `board_init`, `board_error_handler`, `board_reset`, `board_enter_bootloader`, `board_serial`, `board_cycle_count` | clock bring-up (reuse `platform/ch32v305/clock.c`), NVIC/PLIC setup, unique ID from ESIG, cycle counter from the QingKe counter CSR |
| `hardware/analog_api.h` | `analog_init`, `analog_task`, `analog_read`; macros `ADC_RESOLUTION`, `ADC_NUM_CHANNELS`, `ADC_NUM_MUX_INPUTS`, `ADC_MUX_INPUT_CHANNELS`, `ADC_NUM_MUX_SELECT_PINS`, `ADC_MUX_SELECT_PORTS/PINS`, `ADC_MUX_INPUT_MATRIX`, `ADC_SAMPLE_DELAY` | ADC1 + DMA + 3 GPIO enables, one-shot sequence per bank |
| `hardware/timer_api.h` | `timer_init`, `timer_read` (milliseconds) | `platform/ch32v305/tick.c` already provides exactly this |
| `hardware/flash_api.h` | `flash_init`, `flash_sector_size`, `flash_erase`, `flash_read`, `flash_write` | CH32V305 flash controller; sector = page; must not stall USB while writing |

That is six + three + two + five functions and a dozen macros. Nothing else in
`src/` touches a register. This is the key finding: **the port is small and
well-bounded.**

## 3. How the analogue model maps to HE36

libhmk's model is *not* a row/column matrix. It is:

- `ADC_NUM_MUX_SELECT_PINS` GPIO outputs forming a **binary** bank selector;
- `ADC_NUM_MUX_INPUTS` shared ADC channels;
- a `matrix[1 << select_pins][inputs]` table of key indices, where a value
  `>= NUM_KEYS` means "nothing connected".

From `src/hardware/stm32f446xx/analog.c`:

```c
current_mux_channel = (current_mux_channel + 1) & ((1 << ADC_NUM_MUX_SELECT_PINS) - 1);
for (i = 0; i < ADC_NUM_MUX_SELECT_PINS; i++)
    HAL_GPIO_WritePin(port[i], pin[i], (current_mux_channel >> i) & 1);
```

and the generator emits `ADC_MUX_INPUT_MATRIX` transposed
(`zip(*mux.matrix)` in `scripts/make.py`), so the C table is
`[select_state][adc_input]`.

### HE36 in that model

| libhmk macro | HE36 value | Confidence |
| --- | --- | --- |
| `NUM_KEYS` | 36 | from the product |
| `ADC_NUM_CHANNELS` | 12 external ADC inputs used | probable (PA4-A7, PB0/1, PC0-5) |
| `ADC_NUM_MUX_INPUTS` | 12 | probable |
| `ADC_NUM_MUX_SELECT_PINS` | 3 (PC13, PC14, PB10) | probable |
| `ADC_MUX_INPUT_MATRIX` | 8 x 12, rows 3..7 all "unused" | depends on decode |
| `ADC_SAMPLE_DELAY` | ~111 us (OEM 16000 cycles) | probable |

Two consequences worth stating plainly:

1. **Binary vs one-hot does not matter.** The library simply steps through the
   select code 0..7 and looks up the row. If the board's three lines are
   one-hot (codes 1, 2, 4) only those rows are populated; if they are binary
   (codes 0, 1, 2) the first three rows are. Either way the *table* absorbs the
   difference and no library code changes. This removes the largest unknown from
   the port: the bank decode only affects a data table we generate.
2. **The OEM bank order is a permutation.** HE30 v0.28 uses group order
   `[2, 0, 1]`, which is just which physical bank is scanned first. Key indices
   in the matrix are ours to choose; the scan order is irrelevant to
   correctness.

`ADC_SAMPLE_DELAY` is bounded by a static assert:
`(F_CPU / 1e6) * ADC_SAMPLE_DELAY < 65536` -> at 144 MHz the maximum is 455 us.
111 us fits with room to spare.

## 4. Gaps and risks for CH32V305

| # | Gap | Severity | Plan |
| --- | --- | --- | --- |
| G1 | No `ch32v305` driver directory | expected | new `hardware/ch32v305xx/` in *our* tree, same four headers |
| G2 | `scripts/drivers.py`/PlatformIO metadata knows only two MCUs | build-system only | we do not use PlatformIO; `tools/gen_config.py` emits the same macros |
| G3 | TinyUSB `CFG_TUSB_MCU` has no CH32V305 entry | medium | `OPT_MCU_CH32V307` covers the family (shared USBHS core); confirm at Phase 4 |
| G4 | Upstream wear levelling requires a backing store and erases sectors selected from `FLASH_SIZE`; that layout conflicted with the repo's reserved settings boundary | **resolved for bring-up** | `he36_hmk` now links a RAM-only cache; upstream wear levelling is excluded from this image. No physical backing store is allocated |
| G5 | `flash_api` erase/program behavior and persistence on this CH32V305 remain unverified | **high** | The libhmk flash port is read-only and rejects erase/program. Do not retry hardware persistence experiments without a separate review and authorization |
| G6 | Same-array programming can stall instruction fetch on this part (single-bank fast flash) | **high** | No libhmk path writes flash, during USB or otherwise. A future persistence design must first prove a compliant, safe mechanism and recovery path |
| G7 | `board_cycle_count()` assumes a Cortex-M DWT | low | QingKe V4 exposes a cycle CSR; otherwise derive from the 64-bit SysTick |
| G8 | `board_enter_bootloader()` assumes a vendor DFU in flash | low | map to "reset into ROM USB ISP" or a magic-config reboot, documented in RECOVERY |
| G9 | libhmk's main loop is built around a 1 ms tick and a blocking scan | low | our tick is already 1 kHz; scan budget is documented in PERFORMANCE |

## 5. What we will *not* do

- **No fork of libhmk sources.** We compile `src/*.c` (excluding
  `src/hardware/**`) unmodified and provide the four interfaces ourselves. Any
  upstream patch is a separate, justified change.
- **No PlatformIO.** It would drag in a second build system and its own
  download step. `tools/gen_config.py` reproduces the macro set from
  `keyboard.json` so the configuration stays in the library's own format.
- **No dynamic allocation.** libhmk already avoids it; the port must too.

## 6. Verdict

**Compatible.** The port is four headers, roughly 400-600 lines of new C, and a
JSON-to-macros generator. The sensor model fits HE36 without source changes, the
timer interface already exists in our platform layer, and the two real risks
(flash wear-levelling layout and same-array write stalls) are now explicit
constraints: the current libhmk image uses an SRAM-only store and a read-only
flash port. Persistent configuration remains unresolved.

## 7. Bring-up status: `he36_hmk` on the board

`he36_hmk` is the libhmk image, built beside `he36_kbd` and never in its place.
Earlier evidence reports boot-stage 9 and USB enumeration, but does not establish
correct key input. Its original flash backend was unsafe and has been replaced
by a volatile SRAM store. The revised image builds and passes ELF validation;
its RAM backend passes host tests, but it has not been tested on hardware.

Historical evidence from the earlier image reported mailbox `boot_stage` 9
(USB attached) and three host interfaces at `VID_1209&PID_0001`: `mi_00`
(keyboard), `mi_01` with collections `col01..col03` (libhmk generic interface),
and `mi_02` (raw). This is not evidence about the revised image or its typing.
`he36_kbd` remains the known-good image; it was not replaced by these changes.

The original D-045 workaround skipped 0-to-1 half-word writes yet returned
success, and upstream wear levelling erased sectors 26..29 below the allowed
`0x0801E000` settings boundary. D-046 replaces that design with a RAM-backed
wear-leveling API and a libhmk flash port whose erase/program calls always fail
closed. The revised implementation builds and validates structurally; its RAM
backend passes host tests, but it has not been tested on hardware.

`analog_init` also previously waited on a poll count even though
`he36_sensor_poll()` is non-blocking; it now uses a bounded millisecond wait.
That source change is present, but its runtime behavior still requires valid
hardware evidence. The recorded `hmk_typing.py` run selected the keyboard
collection and failed with Windows error 6 before receiving reports. Therefore
no claim that this image types is supported by that run.

Outstanding for libhmk: validate scanning and physical key-to-host input;
validate descriptors and metadata; and implement persistence only after flash
behavior is understood and a compliant design is reviewed.
