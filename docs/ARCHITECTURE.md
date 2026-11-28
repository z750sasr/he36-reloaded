# Architecture

## 1. Principles

1. **No RTOS.** One main loop plus short ISRs. The CH32V305 has a hardware
   interrupt stack, but the C stack is still shared, so ISRs stay tiny.
2. **Static allocation.** Every buffer has a compile-time size. No malloc, no
   variable-length arrays, no recursion in interrupt context.
3. **Layers point downwards.** `app` -> `bsp` -> `platform` -> registers.
   Nothing in `platform` knows what a key is.
4. **Hardware facts live in one place.** Pin roles and evidence grades are data
   in `bsp/he36/board.c`, not scattered `#define`s.
5. **Observability before features.** The mailbox exists before USB does, so
   every later phase can be debugged without a console.
6. **The build refuses a broken layout.** Linker asserts plus an ELF validator,
   not a code review, are what keep the image honest.

## 2. Layers

```
src/app/            application: main_kbd.c (the keyboard), main_usb.c (probe)
   |            \
src/usb/      \    TinyUSB device: descriptors, HID, session recovery
   |            \
port/libhmk/        the four libhmk hardware headers, implemented (Phase 5 seam)
   |
bsp/he36/           sensor tables + bank scan (sensor_map.c, sensor.c), board desc
   |
platform/ch32v305/  clock, tick, CRC, fault capture, mailbox, ADC+DMA, USBHS, console
   |
                    CH32V305 registers (he36_regs.h)
```

`src/usb/` sits beside the port layer: it knows about keys only through the
reports it is handed. The LED transport lives under `bsp`. The dependency rule is
the same everywhere: drivers never call the app, the app owns policy, and
`platform` never learns what a key is.

The libhmk port layer sits *above* the board description on purpose: libhmk thinks
in terms of an analogue matrix with a multiplexer, and this board has three
one-hot bank enables. The translation lives in `port/libhmk/analog.c` plus
`bsp/he36/sensor.c`, so the library never sees a one-hot pin and the board code
never sees a libhmk type.

## 3. Boot sequence

```
0x08000000  .init      jal handle_reset
            handle_reset:
              gp, sp                <- linker symbols
              .data copy, .bss zero
              csr 0xbc0 = 0x1f      QingKe: 2-stage pipelining
              csr 0x804 = 0x0b      nesting + hardware stack + HPE
              mstatus   = 0x6088    MPIE/MPP machine mode
              fcsr      = 0
              mtvec     = _vector_base | 3    (vectored)
              jal SystemInit
              call main             (never returns)
```

`main` (phase 0):

```
mailbox_init           validate magic/abi, bump boot_count, stamp identity
tick_init              64-bit SysTick, HCLK/8, free-running
board_init             only the optional UART, nothing else
selftest_run           RAM, CRC, FPU, tick, clock, layout, vectors
sensor_init            ADC1+DMA1 configured, first bank enabled
banner + report        optional UART
loop:
    sensor_poll        wait for the DMA, publish the bank, switch, settle
    take_command       SELF / CLOG / ZERO / unknown
    heartbeat++
    mailbox_update     uptime + seq
    sleep 100 ms
```

`sensor_poll()` is called far more often than the loop sleeps: one call advances
one bank, so three calls complete a 36-key scan in about 837 µs. The 100 ms sleep
is bring-up pacing, not the scan rate.

## 4. Modules

| File | Responsibility | Depends on |
| --- | --- | --- |
| `platform/ch32v305/startup_ch32v305.S` | reset, vector table, C runtime init | linker symbols |
| `platform/ch32v305/clock_plan.c` | pure PLL/bus-divider arithmetic | nothing |
| `platform/ch32v305/clock.c` | HSE probe, PLL bring-up, degraded fallback | regs, plan |
| `platform/ch32v305/tick.c` | 64-bit SysTick, µs/ms/delay | regs, clock info |
| `platform/ch32v305/crc32.c` | reflected CRC-32 (bitwise) | nothing |
| `platform/ch32v305/mailbox.c` | debug record at `0x20007F00` | tick, clock, build id |
| `platform/ch32v305/fault.c` | record `mcause/mepc/mtval`, park | mailbox |
| `platform/ch32v305/selftest.c` | seven boot-time invariants | all of the above |
| `platform/ch32v305/diag_uart.c` | optional USART1 console + formatter | regs, clock |
| `platform/ch32v305/libc_min.c` | mem*/str* subset (freestanding) | nothing |
| `platform/ch32v305/adc.c` | ADC1 + DMA1: 12 channels per bank, clock, calibration, bounded waits | regs, clock |
| `bsp/he36/board.c` | pin inventory, counts, phase-1 pin policy | platform |
| `bsp/he36/sensor_map.c` | pure tables: channels, pins, banks, key names, HID codes, 1/8 smoother | nothing (host-testable) |
| `bsp/he36/sensor.c` | one-hot bank interlock, scan state machine, publish into `.noinit` | adc, sensor_map, tick |
| `port/libhmk/analog.c` | libhmk `analog_init/task/read` over the scan | sensor, config |
| `platform/ch32v305/usb_hs.c` | USBHS clock/PHY bring-up, polled service, frame counter, D+ pull-up | regs, clock |
| `src/usb/usb_descriptors.c` | device/configuration/string descriptors, high- and full-speed twins | TinyUSB |
| `src/usb/hid_keyboard.c` | 6-key boot report assembly, pending-report state machine, statistics | TinyUSB |
| `src/usb/usb_watch.c` | pure host-liveness ladder: re-attach, rebuild, reset (host-tested) | nothing |
| `src/usb/usb_session.c` | performs those actions, TinyUSB suspend/resume/mount hooks | usb_watch, usb_hs, TinyUSB |
| `src/app/main_kbd.c` | keyboard policy: scan, detect, report, LEDs, mailbox counters | all of the above |

## 5. Failure handling

- **Clock**: any failure falls back to 8 MHz HSI and sets `degraded`. The image
  always reaches `main`.
- **Fault**: every vector slot is a weak alias of `Default_Handler`, which
  records `mcause/mepc/mtval` (plus `ra`/`sp`) in the mailbox, disables
  `mstatus.MIE` and requests a system reset. The record survives the reset
  because the mailbox is `.noinit`, so `boot_count` and `fault_cause` tell the
  next reader what happened. After three recorded faults the handler stops
  resetting and parks, because a crash loop that erases its own evidence is worse
  than a stopped board. A weak symbol can be overridden by a real handler.
- **Self-test failure**: reported, not fatal. A failed RAM test on a bricked
  board is information; halting would hide it.

## 6. Interrupt policy

Phase 0 enables no interrupt source. All 104 slots exist, are in flash and are
reachable, which is what the validator proves. Phase 3+ assigns:

| IRQ | Owner (planned) |
| --- | --- |
| `DMA1_Channel5` | key shift-register transfer complete |
| `ADC1_2` | unused: the sensor path polls the DMA flag (D-021) |
| `USBHS` | TinyUSB device controller, serviced by polling (D-027); the vector is enabled by `dcd_init` and is a second entry point |
| `SysTick` | still unused; the counter is free-running |

## 7. Diagnostics strategy

Three independent channels, in order of availability:

1. **RAM mailbox** — always present, needs only a debugger.
2. **USART1 console** — compiled out by default; assumes PA9/PA10 are free.
3. **Fault record** — survives a crash loop because `.noinit` outlives a soft
   reset, so even a boot loop can be read out.

Phase 4 adds USB HID output (done: a boot keyboard); Phase 5 adds a HID-based
diagnostic channel that does not need a driver. The USB session counters in the
mailbox are the fourth channel: they answer "did the replug recover by itself?"
without a debugger, because a keyboard in a bag has no debugger attached.