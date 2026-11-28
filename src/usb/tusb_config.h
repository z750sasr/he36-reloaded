/*
 * HE36 Reloaded - TinyUSB 0.20 configuration.
 *
 * The CH32V305 USB2 high-speed controller (PB6 = D-, PB7 = D+, MCU pins
 * 58/59), which the operator traced as the pair wired to this board's USB
 * connector. Focused HE36 images use RHPORT0; the libhmk image uses RHPORT1 to
 * match its upstream BOARD_USB_HS selection. Both select the WCH USBHS DCD.
 *
 * The USBHS driver in TinyUSB 0.20 refuses to build for full speed
 * ("OPT_MODE_FULL_SPEED not currently supported on CH32"), so high speed is
 * the only configuration; a host without a 480 Mbit/s port cannot use it.
 */
#ifndef HE36_TUSB_CONFIG_H
#define HE36_TUSB_CONFIG_H

#ifdef __cplusplus
extern "C" {
#endif

#define CFG_TUSB_MCU OPT_MCU_CH32V307
#define CFG_TUSB_OS OPT_OS_NONE

/* The WCH USBHS DCD routes all events as RHPORT0. The libhmk target also
 * defines BOARD_USB_FS as its port-0 selector, while BOARD_USB_HS retains the
 * high-speed descriptor and clock configuration. */
#define CFG_TUSB_RHPORT0_MODE (OPT_MODE_DEVICE | OPT_MODE_HIGH_SPEED)

#define CFG_TUD_MAX_SPEED OPT_MODE_HIGH_SPEED

#ifndef CFG_TUD_ENABLED
#define CFG_TUD_ENABLED 1
#endif

/* High-speed devices must answer with a 64-byte control packet. */
#ifndef CFG_TUD_ENDPOINT0_SIZE
#define CFG_TUD_ENDPOINT0_SIZE 64
#endif

#ifndef CFG_TUSB_MEM_ALIGN
#define CFG_TUSB_MEM_ALIGN __attribute__((aligned(4)))
#endif

#define CFG_TUSB_DEBUG 0

/* ---- device class: HID interfaces (image-specific count below) ---- */
/* libhmk has keyboard, generic HID and raw HID; he36_kbd has keyboard and
 * vendor diagnostics. Keep the stack count aligned with each image. */
#if defined(HE36_LIBHMK)
#define CFG_TUD_HID 3
#else
#define CFG_TUD_HID 2
#endif
/*
 * HID endpoint buffer size. It covers the largest report used by either image
 * (including the 64-byte libhmk raw-HID reports); it costs no extra packet
 * overhead on this high-speed controller.
 */
#define CFG_TUD_HID_EP_BUFSIZE 64

/* Select the WCH USBIP explicitly: USBHS on, USBFS off. */
#define CFG_TUD_WCH_USBIP_USBHS 1
#define CFG_TUD_WCH_USBIP_USBFS 0

#ifdef __cplusplus
}
#endif

#endif /* HE36_TUSB_CONFIG_H */