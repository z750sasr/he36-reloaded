/*
 * HE36 Reloaded - USB high-speed device controller bring-up (CH32V305).
 *
 * The operator traced the USB connector to MCU pins 58/59, which the
 * datasheet numbers PB6 (D-) and PB7 (D+): the USB2.0 high-speed PHY.
 * The full-speed USBFS pair (PA11/PA12, pins 44/45) is therefore not the
 * connector pair, and the ROM USB ISP loader - which lives on USBFS - is not
 * usable through this connector either.
 *
 * Which of the two possible 48 MHz sources this board accepts is not yet
 * established; HE36_USB48M_FROM_PHY selects it at build time.
 */
#ifndef HE36_USB_HS_H
#define HE36_USB_HS_H

#include <stdbool.h>
#include <stdint.h>

void he36_usbhs_wake_start(void);
void he36_usbhs_wake_cancel(void);
void he36_usbhs_wake_reset(void);
bool he36_usbhs_wake_active(void);
uint32_t he36_usbhs_wake_completed(void);
void he36_usbhs_note_suspend_irq(void);
bool he36_usbhs_confirm_resume(void);
uint32_t he36_usbhs_resume_irqs(void);

/*
 * Switch the 48 MHz USBHS clock on. Returns 0 when the crystal is running and
 * feeds the USB PLL, -1 when only HSI could be used (a fallback that cannot
 * meet the +-500 ppm a high-speed link needs, so it is diagnostic only).
 */
int he36_usbhs_clock_enable(void);

/* PHY/controller soft reset, as in the WCH USBHS device examples. */
void he36_usbhs_soft_reset(void);

/*
 * Host frame counter (FRAME_NO, 11 bits). It advances only while a host is
 * sending frames, so "unchanged for longer than the frame period" is the one
 * way this device can tell that the cable was pulled: the controller itself
 * raises no event for an unplug.
 */
uint16_t he36_usbhs_frame(void);

/*
 * D+ pull-up on/off. This is the real detach: TinyUSB's WCH USBHS DCD has no
 * dcd_connect()/dcd_disconnect(), so the library's own attach calls do nothing
 * on this port.
 */
void he36_usbhs_pullup(int on);
uint32_t he36_usbhs_line_state(void);

/* CONTROL|HOST_CTRL<<8|INT_FG<<16|MIS_ST<<24, for the diag console. */
uint32_t he36_usbhs_status(void);

/*
 * Raw controller telemetry for the SRAM mailbox, so a host-side symptom can be
 * checked against what the peripheral itself reports without halting the core:
 *   [0] CONTROL | HOST_CTRL<<8 | INT_EN<<16
 *   [1] FRAME_NO | SUSPEND<<16
 *   [2] SPEED_TYPE | MIS_ST<<8 | INT_FG<<16 | INT_ST<<24
 *   [3] bus-reset count | IRQ count<<16
 *   [4] transfer count | suspend count<<16
 *   [5] ENDP_CONFIG
 *   [6] UEP0_DMA
 *   [7] DEV_AD | RX_LEN<<16
 *
 * A host that is really on the other end of the cable increments [3] (bus
 * reset) and [4] (transfers); a device with its pull-up asserted and nothing
 * attached shows a single suspend and nothing else.
 */
void he36_usbhs_snapshot(uint32_t out[8]);

/*
 * Drive the controller from the main loop.
 *
 * Bring-up measured the controller latching BUS_RST/SUSPEND/SETUP flags while
 * the PFIC stopped delivering IRQn 85 after one entry, so enumeration must not
 * depend on the interrupt path. Call this as often as possible (at least once
 * per millisecond) before tud_task(); an interrupt entry, when the PFIC does
 * deliver one, runs the same service routine.
 */
void he36_usbhs_poll(void);

/* IRQn 85 vector; the name comes from the startup table, not from TinyUSB. */
/* Keep the resident Foundation recovery image independent of this app fix. */
#if defined(__riscv) && !defined(HE36_RECOVERY_IMAGE)
__attribute__((interrupt("machine")))
#endif
void USBHS_IRQHandler(void);

#endif /* HE36_USB_HS_H */