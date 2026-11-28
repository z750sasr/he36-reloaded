/*
 * HE36 Reloaded - USB1 full-speed device controller bring-up (CH32V305).
 *
 * The USB-C connector is wired to the MCU's USB1 pins, PA11 = D- and
 * PA12 = D+ (operator-traced; the USB2 high-speed PHY pins PB6/PB7 are not
 * routed to the connector on this board). A USBHS image therefore never saw a
 * single bus event: its controller was clocked and its pull-up asserted, but
 * there was no host on those two pins.
 *
 * Clocking follows the WCH SDK's USBFS_RCC_Init() for CH32V30x_D8C parts
 * (EVT/EXAM/USB/USBFS/DEVICE/...): the 48 MHz controller clock comes from the
 * USB PHY PLL (CFGR2 bit 31 = 1), whose reference is the crystal divided down
 * to 4 MHz, and the USBFS AHB gate is opened last. CFGR0[23:22] is left at
 * PLL/3 (= 48.000 MHz from the 144 MHz system clock) so the module is also
 * correct if the 48 MHz is taken from PLLCLK instead.
 */
#ifndef HE36_USB_FS_H
#define HE36_USB_FS_H

#include <stdint.h>

/*
 * Switch on the USBFS clock. Returns 0 when the crystal is running and feeds
 * the USB PLL, -1 when only HSI could be used (the +-1% HSI error is far
 * outside what full speed allows, so that fallback is diagnostic only).
 */
int he36_usbfs_clock_enable(void);

/* SIE reset, as in the WCH USBFS device examples. Call before tusb_init(). */
void he36_usbfs_soft_reset(void);

/* Reads back BASE_CTRL | MIS_ST << 8 | INT_FG << 16 for diagnostics. */
uint32_t he36_usbfs_status(void);

/*
 * Raw controller telemetry for the SRAM mailbox, so a host-side symptom can be
 * checked against what the peripheral itself reports without halting the core.
 * UDEV_CTRL carries the live D+/D- line levels in bits 5 and 4, and the
 * counters make host activity visible even when enumeration fails:
 *   [0] BASE_CTRL | UDEV_CTRL << 8 | INT_EN << 16 | DEV_ADDR << 24,
 *   [1] MIS_ST | INT_FG << 8 | INT_ST << 16,
 *   [2] RX_LEN, [3] UEP0_DMA,
 *   [4] IRQ count, [5] bus-reset count, [6] suspend count, [7] transfer count.
 */
void he36_usbfs_snapshot(uint32_t out[8]);

/* IRQn 83 vector; the startup table declares it weak. */
void USBFS_IRQHandler(void);

#endif /* HE36_USB_FS_H */