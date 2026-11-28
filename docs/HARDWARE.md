# Hardware

> **Device-operation warning:** debugger reads, resets, writes, erases and
> physical power-cycle tests described here are historical evidence, not an
> approved procedure or authorization. Exact-action authorization in the current
> session and an image-specific reviewed plan are required. Read
> [`FLASHING.md`](FLASHING.md) and [`RECOVERY.md`](RECOVERY.md).

Everything in this file is either **verified** (datasheet, historical device
read, or operator measurement) or **probable** (derived from the HE30 v0.28
sources). A historical grade is not approval to repeat a device operation.

## 1. Microcontroller

| Property | Value | Grade |
| --- | --- | --- |
| Part | CH32V305RBT6, LQFP64 | verified — package marking |
| Core | QingKe V4F, RV32IMafc + single-precision FPU | verified — `misa=0x40901125` read from the core |
| Max SYSCLK | 144 MHz | verified — datasheet V3.9, and reached on this board |
| Fast flash | 128 KiB at `0x08000000`, zero wait at 144 MHz | verified — datasheet, `device id = 0xbeb7abcd`, `flash size = 128kbytes` |
| Slow flash | 352 KiB at `0x08020000` .. `0x08078000` | verified — datasheet |
| SRAM | 32 KiB at `0x20000000` | verified — datasheet |
| ADC | 2 x 12-bit, up to 16 external channels each | verified — datasheet |
| USB | USBFS (USB1) **and** USBHS (USB2) device controllers | verified — datasheet |
| Debug | WCH 2-wire (SWDIO/SWCLK), plus the ROM USB ISP loader | historical probe evidence only; the system bootloader is prohibited |
| Read protection | not documented under current restrictions | must not inspect or change |

### USB pin mapping (datasheet, LQFP64)

| Function | Pins |
| --- | --- |
| USB1 (full speed) | pin 44 `PA11/USB1DM`, pin 45 `PA12/USB1DP` |
| USB2 (high speed) | pin 58 `PB6/USB2DM`, pin 59 `PB7/USB2DP` |

**The connector is on MCU pins 58 and 59**, i.e. `PB6`/`PB7` — the USB2.0
high-speed PHY (grade V: not only the operator trace and the package map, but a
live enumeration on this board, see [PINOUT.md](PINOUT.md) §3).

**The firmware drives USBHS** — `0x40023400`, `USBHS_IRQn` 85 — clocked from
the USB PLL fed by the crystal (`CFGR2` bit 31 = 48 MHz from the PHY PLL,
bit 30 PHY alive, bits [29:28] 4 MHz reference, bits [26:24] divide by 2), with
the AHB gate `AHBPCENR` bit 13. The controller is serviced from the main loop,
not from its interrupt: see the PFIC measurement in
[DECISIONS.md](DECISIONS.md) D-027.

The full-speed pair `PA11`/`PA12` is **not** connected to the connector on
this board. This is a historical pin-map observation only; no bootloader or
recovery path is approved. Do not use the ROM USB ISP loader or infer a recovery
method from connector routing.

> Open question (Q6 in [PROGRESS.md](PROGRESS.md)): the stock HE30 image drives
> the USBFS block at `0x50000000` and installs its USB vector in slot 99
> (`USBFS_IRQn`). Since only pins 58/59 reach the connector, that image cannot
> have enumerated as read; the disassembly of its USB2 path is incomplete. This
> does not affect the current firmware.

**Verified host enumeration (2026-11-26):** the attached HE36R-0001 used
High Speed with a 125 µs interrupt interval on its keyboard endpoint.
Windows hub evidence and its scope are recorded in [USB.md](USB.md#8-khz-keyboard-timing-investigation).

## 2. Historical clock-tree facts and measurements

```
   HSI 8 MHz RC  ─┐
                  ├─> PLL (x18) ─> SYSCLK 144 MHz ─> AHB  /1 144 MHz
   HSE 8 MHz xtal ┘                                 ├─> APB2 /1 144 MHz
      (PD0/PD1, fitted, starts)                     └─> APB1 /2  72 MHz
```

**The crystal is fitted and works.** Verified on this board:

1. `HSEON` then `HSERDY` within ~50 ms with the core halted (`CTLR` bit 17).
2. Programming the PLL from HSE at 3x and measuring the tick gave 24.2 MHz,
   i.e. `f_HSE = 8.07 MHz` — an 8 MHz crystal within measurement error, and the
   only value in the standard series that divides 144 MHz at an integer 18x.
3. With the PLL at 18x from HSE the tick measures 18.00 MHz and the 100 ms
   heartbeat lands within a beat of the host clock over 5 s windows.

Firmware behaviour (implemented and observed running):

1. HSI is always enabled first, because the chip boots from it.
2. `EXTEN_CTR |= EXTEN_PLL_HSI_PRE` (bit 4) removes the HSI/2 pre-divider so the
   HSI path can reach 144 MHz at all. (Measured: with bit 4 clear the PLL input
   is 4 MHz, not 8 MHz.)
3. HSE is probed with a bounded spin (~200 ms at 8 MHz). If it locks, the PLL
   runs from HSE at 18x; otherwise from HSI at 18x. `HE36_CLOCK_USE_HSE` is ON
   by default now that the crystal is confirmed.
4. If the PLL fails to lock or the switch never completes, the clock falls back
   to 8 MHz HSI and the image sets `degraded` in its mailbox. It never hangs.

Observed register state at 144 MHz from the crystal:

| Register | Value | Meaning |
| --- | --- | --- |
| `RCC_CFGR0` | `0x0001040A` | `PLLSRC=HSE`, `PLLMULL=0` (18x), `SW=SWS=PLL`, `PPRE1=/2` |
| `RCC_CTLR` | `0x03036483` | `PLLON`, `PLLRDY`, `HSEON`, `HSERDY`, `HSION`, `HSIRDY` |

The multiplier is encoded in `RCC_CFGR0[21:18]` and **cannot be written while
`PLLON` is set** — such writes are silently dropped. Verified: with `PLLON=1` a
new code never appears in the field; with `PLLON=0` it appears immediately and
takes effect on the next lock. Code `0` is 18x, `1` is 3x (measured 24.2 MHz
from the crystal), `12` is 14x, `14` is 15x.

*Still unknown*: the crystal part marking and load capacitance, and whether the
board passes it through any series resistor. None of that is needed to run it.

## 3. Historical timebase observations

The CH32V305 SysTick is a **64-bit free-running up counter** at `0xE000F000`
(`CTLR`, `SR`, `CNT_L`, `CNT_H`), not the 24-bit ARM-style block. The firmware
runs it free and never enables its interrupt.

**`STCLK` (bit 2) semantics, measured on this die:**

| `CTLR` | Prescaler | Measured at 144 MHz |
| --- | --- | --- |
| `0x1` (`STCLK=0`) | HCLK/8 | 18.0 MHz |
| `0x5` (`STCLK=1`) | HCLK | 144 MHz |

This is the opposite of what the first draft assumed; the assumption produced
an 8x-too-fast timebase and was caught by comparing the counter against the
host clock. The firmware now uses `STCLK=0`: 1 µs = 18 ticks (55.6 ns).

Counter reads use a hi/lo/hi retry loop so a 32-bit wrap cannot tear. At 18 MHz
the 64-bit counter wraps after ~32 000 years, so uptime is a plain division.

## 4. Historical board and interface observations

A 36-key Hall-effect matrix, RGB lighting and a USB connection on `PB6`/`PB7`.
The operator confirmed the analogue channels and bank structure recorded in
[docs/PINOUT.md](PINOUT.md); every remaining electrical detail is listed there
with an explicit grade.

Sensor wiring, now **verified** (operator + the OEM image, cross-checked against
the key-map image; full detail in [SENSORS.md](SENSORS.md)):

- 12 shared analogue channels: `PC0`/`PC1`/`PC2`/`PC3`/`PA4`/`PA5`/`PA6`/`PA7`/
  `PC4`/`PC5`/`PB0`/`PB1` = `ADC1_IN10`, `IN11`, `IN12`, `IN13`, `IN4`, `IN5`,
  `IN6`, `IN7`, `IN14`, `IN15`, `IN8`, `IN9`, in that conversion order;
- 3 x 12 = 36 Hall sensors, **no multiplexer** anywhere in the analogue path;
- settle time in the OEM firmware: 16 000 core cycles (~111 µs at 144 MHz),
  reproduced but not measured as a minimum;
- Hall supply **3.82 V**, analogue reference (VDDA) **3.03 V**, no divider
  between sensor and pin. That combination means a count is 0.740 mV and the top
  of a sensor's travel can legitimately read 4095 (D-023);
- the OEM converts with ADC1 + DMA, twelve half-words per bank, ~1/8 accumulator
  smoothing, per-key baselines and a non-linear 201-entry table per key class.

The ADC clock on this board is PCLK2/8 = 18 MHz, which is above the datasheet's
14 MHz limit (D-022). It is a deviation, recorded rather than hidden: the OEM may
have run the same configuration, and the alternative (PCLK2/16, 9 MHz) doubles
the conversion time.

## 5. Debug access

| Item | State |
| --- | --- |
| Probe | WCH-LinkE, `mode:RV version 2.23` |
| Transport | `sdi` at 6 MHz (the WCH OpenOCD fork), `target wch_riscv` |
| Target VDD | 3.3 V, supplied by the keyboard's own USB lead |
| Read protection | historical observation only; do not inspect or change it under current restrictions |
| Reset pin | not driven by this firmware |

Historical D-025 records describe debugger sessions that returned unreliable
state, could stop the core, or failed to start it. The detailed probe commands
and speed recommendations are deliberately omitted: this is not a debugger
runbook. No current write or device-readback workflow is approved.
`tools/flash.ps1` checks image integrity but does not grant authorization;
`tools/read_state.py` is not an approved live reader.

## 6. Historical power-on observations (not current state)

Old probe records and programmer output were inconsistent and could not
independently establish the current image, boot, or continued operation. This
section makes no present-tense claim about device contents or state. The OEM
image was historically reported overwritten; preserved backups are forensic
artifacts, not approved restore choices. No generic bootloader or recovery path
is approved; do not infer one from the pin map.
