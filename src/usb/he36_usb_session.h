/*
 * HE36 Reloaded - USB session recovery (detach, re-attach, rebuild).
 *
 * Why this exists: a keyboard is unplugged and plugged back in all day, and
 * the device side of that event is invisible. The controller reports no
 * "cable pulled" event, the host keeps its port state, and a firmware that
 * only initialises USB once at boot can end up in the one state the operator
 * actually saw: powered, LEDs on, enumerated by nothing.
 *
 * The recovery decisions live in usb_watch.c (pure, host-tested). This module
 * performs them: a real pull-up detach, a full device-stack rebuild, and - if
 * the bus is still dead after both - a reset of the whole chip, which is
 * bounded so a keyboard sitting on a charger can never reset itself in a loop.
 */
#ifndef HE36_USB_SESSION_H
#define HE36_USB_SESSION_H

#include <stdbool.h>
#include <stdint.h>

/* The WCH USBHS DCD reports all events on RHPORT 0 for every image. */
#ifndef HE36_USB_RHPORT
#define HE36_USB_RHPORT 0u
#endif

/* How long the pull-up stays down when a host was talking to us and stops.
 * 60 ms is comfortably longer than the 10 ms minimum and short enough that the
 * operator never notices the gap. */
#define HE36_USB_SESSION_DETACH_MS 60u

/*
 * The hold used before a host has ever spoken to this power-up.
 *
 * Measured 2026-11-25: on a port that Windows had already disabled, two 60 ms
 * pull-up dips and a full device-stack rebuild produced no host activity at all
 * (USB_MIS_ST 0x05: SUSPEND set, no SETUP flag ever latched, zero descriptor
 * requests, 67 s). A hub that has marked a port failed needs to see the device
 * leave; 60 ms is enough for a working port, and evidently not enough here.
 * Two seconds is a cable-removal-shaped event and costs nothing when the host
 * was not talking to us anyway.
 */
#define HE36_USB_SESSION_COLD_DETACH_MS 2000u

typedef struct {
    uint32_t reattaches;      /* pull-up cycles requested                 */
    uint32_t rebuilds;        /* device stack torn down and rebuilt       */
    uint32_t reboots;         /* chip resets requested (should stay 0)    */
    uint32_t frames;          /* host frames seen since power-on          */
    uint32_t longest_gap_ms;  /* longest silence that the host survived   */
    uint32_t boot_reattaches; /* of the above, spent before a host spoke  */
    uint32_t boot_rebuilds;   /* of the above, spent before a host spoke  */
} he36_usb_session_stats_t;

/*
 * Call once, after tusb_init(). `boot_reboots` is the number of chip resets
 * the bring-up has already spent since this board was last powered: it lives in
 * the .noinit mailbox so it survives the resets it counts. Passing a value that
 * is not remembered across a power cycle would turn the bring-up ladder into a
 * reset loop, which is the one thing it must never become.
 */
void he36_usb_session_begin(uint8_t boot_reboots);

#ifdef HE36_LIBHMK
/* Foreground policy. A powered lamp can run indefinitely without USB frames.
 * Set before the first session poll and keep enabled through RGB timeout. */
void he36_usb_session_set_lamp(bool enabled);
bool he36_usb_session_lamp_silent(void);
#endif

/* Call every main-loop pass; cheap (one register read + a few compares). */
void he36_usb_session_poll(void);

void he36_usb_session_stats(he36_usb_session_stats_t *out);

#ifdef HE36_USB_REMOTE_WAKEUP
bool he36_usb_wake_tracking(void);
void he36_usb_wake_sample(unsigned key, bool press_edge, uint8_t distance);
void he36_usb_wake_input_invalidated(void);
bool he36_usb_flash_deferred(void);
void he36_usb_power_status(uint8_t page, uint32_t words[14]);
#endif

#endif /* HE36_USB_SESSION_H */
