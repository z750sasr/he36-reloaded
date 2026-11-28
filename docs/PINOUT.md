# Pinout

Only pins with a documented role appear here. Everything else is **not
inventoried** and this firmware leaves it in reset state (input floating).

Evidence grades:

- **V** verified — measured on this board, stated by the datasheet, or confirmed
  by the operator against the PCB.
- **P** probable — from HE30 v0.28 sources / earlier HE30 tracing. Hypothesis.
- **U** unknown — role known, pin unknown.

## 1. Hall-sensor analogue channels

Three independent confirmations agree: the operator's pin/channel set, the OEM
image's conversion sequence (channels 10, 11, 12, 13, 4, 5, 6, 7, 14, 15, 8, 9,
twelve half-word DMA transfers per bank) and the operator's key-map image, which
gives the physical column order left to right.

| Slot | MCU pin | ADC channel | Physical column | Evidence |
| --- | --- | --- | --- | --- |
| 0 | PC0 | ADC1_IN10 | 11 | V |
| 1 | PC1 | ADC1_IN11 | 10 | V |
| 2 | PC2 | ADC1_IN12 | 8 | V |
| 3 | PC3 | ADC1_IN13 | 9 | V |
| 4 | PA4 | ADC1_IN4 | 7 | V |
| 5 | PA5 | ADC1_IN5 | 6 | V |
| 6 | PA6 | ADC1_IN6 | 0 | V |
| 7 | PA7 | ADC1_IN7 | 1 | V |
| 8 | PC4 | ADC1_IN14 | 2 | V |
| 9 | PC5 | ADC1_IN15 | 3 | V |
| 10 | PB0 | ADC1_IN8 | 4 | V |
| 11 | PB1 | ADC1_IN9 | 5 | V |

**Do not copy the HE30 v0.28 order.** That firmware scans
`{6,7,14,15,8,9,5,4,12,13,11,10}`: the same twelve channels, in a different
sequence, because the HE30 wires its columns differently. Using the HE30 order on
this board would map every key to the wrong column while looking plausible.

The table is data in `bsp/he36/sensor_map.c` and is cross-checked by the host
tests (every conversion slot's channel must resolve to the pin the column table
names).

### Bank enables

| Signal | MCU pin | Evidence | Note |
| --- | --- | --- | --- |
| BANK0_EN | PC13 | V | one-hot, **active low**, keys 0..11 |
| BANK1_EN | PC14 | V | one-hot, active low, keys 12..23 |
| BANK2_EN | PB10 | V | one-hot, active low, keys 24..35 |

3 groups x 12 columns = 36 keys. There is **no multiplexer** on this board: the
three lines are supply switches for the Hall sensors, exactly one is low at a
time, and the OEM disables the previous bank before enabling the next. The OEM's
settle delay of 16 000 cycles (~111 µs) is reproduced but has not been measured as
a minimum — see [SENSORS.md](SENSORS.md) §10.

**Why this matters:** a plain reading of libhmk's analogue interface would drive
these as a binary-coded 3-bit mux, which would enable two banks at once on codes
3, 5, 6 and 7 and read two keys from the same pin.

## 2. Serial data lines (P)

| Signal | MCU pin | Evidence | Note |
| --- | --- | --- | --- |
| KEY_SDATA | PB15 | P | key RGB data; retained SPI2 MOSI / DMA1 ch5 |
| BAR_SDATA | PB5 | P | bar RGB data; candidate TIM3_CH2 partial remap / DMA1 ch3, formerly software GPIO |
| LED power enable | PA9, PA10 | P | donor trace: PA9/PA10 reach keyboard LED VCC through a high-side switch |

Clock and latch lines for these transports are **not** in the inventory yet.
`wiring.json` only records the data lines and the LED order.

The two zones have independent MCU data outputs: PB15 for keys and PB5 for
five bar LEDs. Existing separate-strip behavior and the PB5 GPIO illumination
observation support this topology; no continuity measurement proves the entire
PCB route. Do NOT bridge the outputs. The superseded `build-lightbar` artifact
used SPI2 plus software GPIO at a nominal 2.25 MHz symbol rate.

The revised candidate retains the previously used SPI2 MOSI route on PB15
with DMA1 ch5. Only the bar uses timer PWM/DMA: TIM3_CH2/PB5 with partial remap
and DMA1 ch3, nominal 800 kbit/s. These documented routes and calculated
waveforms are **not scope-verified on this board**. ADC1 retains DMA1 ch1 at
higher priority. `AFIO_PCFR1`'s header offset was corrected from 0x00 to **0x04**,
as specified in RM table 10-48 and SDK `AFIO_TypeDef`; this fixes the register
layout but does not establish the original color-cycling cause. The candidate
avoids the unverified TIM1 complementary-output key path used in the previous
candidate. Timing, safety limits and acceptance steps are in
[TESTING.md](TESTING.md#rgb-timerdma-candidate). LED models remain unidentified.

`PA9`/`PA10` are driven **high** as push-pull outputs to enable LED power. The
donor project traced them to an NPN/P-MOSFET high-side switch and uses "both
high" as its default bring-up mode, while its sibling binary leaves them as low
outputs or floating inputs. Confirming this needs a meter, not code: with the
firmware running, the two pads should sit at 3.3 V and the strip rail at 5 V.
The operator's bridge test showed the bar can illuminate from the key data
source, but the exact bridge points and independent bar data route remain
unverified.

## 3. USB

| Signal | MCU pin | Evidence | Note |
| --- | --- | --- | --- |
| USB_DM | MCU pin 58 | V | connector D-, traced by the operator |
| USB_DP | MCU pin 59 | V | connector D+, traced by the operator |
| USBHS PHY | PB6 (D-) / PB7 (D+) | V | pins 58/59 by the datasheet map, and now by enumeration |
| USBFS pins | PA11 / PA12 | P | USB1 pins of the package; **not** the connector pair on this board |

The connector sits on MCU pins **58 and 59**, which the package map in
[HARDWARE.md](HARDWARE.md) §1 numbers `PB6/USB2DM` and `PB7/USB2DP`: the
USB2.0 **high-speed** PHY. That was an inference from the pin table until the
first enumeration succeeded on it, and it no longer rests on inference:

* a high-speed image on this board asserts the device pull-up, the host resets
  the port, and the controller reports `SPEED_TYPE = 1` (negotiated high speed)
  and the address the host assigned in `DEV_AD`;
* the host then binds it: Windows lists `USB\VID_1209&PID_0001\HE36R-0001`
  ("USB Input Device") and `HID\VID_1209&PID_0001\...` ("HID Keyboard
  Device"), both healthy, with no unknown device left on the port;
* the earlier USBFS build on `PA11`/`PA12` never earned a bus reset, which is
  what an unconnected pair looks like.

**Still open (Q6):** the stock HE30 image drives the USBFS block at
`0x50000000` and installs its USB handler in vector slot 99 (`USBFS_IRQn` 83).
A device cannot enumerate on a pair that is not wired to the connector, so one
of the two readings of the stock image is incomplete — most likely the image
contains a USB2 path as well, or the disassembly scope missed the block that
feeds the connector. It does not change what this firmware does.

The USB image therefore targets **USBHS** (`0x40023400`, `USBHS_IRQn` 85) —
see [DECISIONS.md](DECISIONS.md) D-019 and D-027.

## 4. Clock

| Signal | MCU pin | Value | Evidence |
| --- | --- | --- | --- |
| OSC_IN | PD0 | 8 MHz crystal | V — fitted, starts, and PLL-measured at 8.07 MHz |
| OSC_OUT | PD1 | 8 MHz crystal | V |

The crystal is real and it starts: `HSERDY` sets within ~50 ms, and a 3x PLL
from it measured 24.2 MHz on the tick counter. Load capacitance is unknown and
does not matter while the oscillator starts reliably.

## 5. Debug and optional console

| Signal | MCU pin | Evidence | Note |
| --- | --- | --- | --- |
| SDI (SWDIO/SWCLK pair) | PA13 / PA14 | P | WCH 2-wire debug; the probe works on this board |
| DIAG_TX | PA9 | P | USART1 TX; only used with `-DiagUart` |
| DIAG_RX | PA10 | P | USART1 RX, never enabled by this firmware |

The diagnostic UART is **off by default**. Enabling it drives a real pin on the
assumption that PA9/PA10 are free; that assumption is unverified, so the RAM
mailbox remains the primary channel.

## 6. Unknown / not yet inventoried

| Role | Pin | Why it matters |
| --- | --- | --- |
| Key shift-register clock | U | needed for Phase 3 key read |
| Key shift-register latch | U | |
| LED clock / latch | U | needed for Phase 6 lighting (an addressable chain needs none; a clocked one does) |
| LED part number and colour order | U | key WS2812 family and miniature SK6805-compatible bar are operator hypotheses; RGB/GRB are independently configurable |
| LED power switch polarity | P | PA9/PA10 driven high; proving it needs a meter on the strip rail |
| Sensor supply voltage | measured: 3.82 V on the Hall rail | scaling: 3.82 V sensors against a 3.03 V reference means the top of travel can saturate the ADC (D-023) |
| Analogue reference | measured: VDDA = 3.03 V | 0.740 mV per count |
| EEPROM / external storage | U | Phase 7 persistence |
| VBUS sense | U | USB attach detection strategy |
| Reset / boot button | U | DFU entry without unplugging |
| Hall sensor part number | U | datasheet would confirm output range and slope |

Do not guess these. Each one gets an entry here only after a measurement, with
the measurement recorded in [docs/PROGRESS.md](PROGRESS.md).

Resolved by the sensor work and recorded above: the twelve analogue channels,
the three bank enables and their polarity, the absence of a multiplexer, the
sensor supply and the analogue reference.
