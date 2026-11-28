/*
 * HE36 Reloaded - host-presence watcher (pure logic, no hardware).
 *
 * A USB device has no way to notice that the cable was pulled except by the
 * host stopping what it normally does: sending a frame every 125 us (high
 * speed) or 1 ms (full speed). This watcher turns the controller's frame
 * counter into a decision, so the recovery ladder can be tested on the host
 * instead of debugged over a dead keyboard.
 *
 * Facts it relies on:
 *   - FRAME_NO only advances when a host frame (SOF) arrives, so a stopped
 *     counter means the host is gone, asleep or never there;
 *   - a host that suspends us is not gone, so a suspend suppresses action;
 *   - Windows and Linux both keep a stale port state after an abrupt
 *     unplug, which is why a device that merely re-asserts its pull-up can
 *     stay invisible: the ladder starts with a real detach, not a reset.
 */
#ifndef HE36_USB_WATCH_H
#define HE36_USB_WATCH_H

#include <stdint.h>

/* Silence that means "the host is gone", not "the host is quiet". */
#define HE36_USB_WATCH_DEAD_MS 400u
/*
 * Frames are arriving but the host has not configured us for this long: the
 * enumeration itself is stuck (the measured failure on this board was EP0
 * answering NAK forever, which Windows reports as "Device Descriptor Request
 * Failed"). A stuck enumeration is not a disconnect, so it gets its own rule.
 */
#define HE36_USB_WATCH_ENUM_MS 3000u
/* Bounded, because a host that never configures us must not be able to loop us. */
#define HE36_USB_WATCH_ENUM_MAX 3u
/* Space between two recovery attempts once the bus is declared dead. */
#define HE36_USB_WATCH_RETRY_MS 800u
/* Attempt 1..5: re-attach, rebuild, re-attach, rebuild, reboot. */
#define HE36_USB_WATCH_MAX_ATTEMPTS 5u

typedef enum {
    HE36_USB_ACT_NONE = 0,
    HE36_USB_ACT_REATTACH,   /* drop the pull-up, restore it */
    HE36_USB_ACT_REBUILD,    /* tear the device stack down, init it again */
    HE36_USB_ACT_REBOOT      /* last resort: reset the whole chip */
} he36_usb_action_t;

typedef struct {
    uint32_t dead_since_ms;   /* start of the current silence window      */
    uint32_t attempts;        /* recovery attempts in this silence        */
    uint32_t frames;          /* host frames seen since power-on          */
    uint32_t longest_gap_ms;  /* longest silence that ended in traffic    */
    uint32_t enum_since_ms;   /* first frame seen while unconfigured      */
    uint16_t last_frame;      /* last frame-counter value observed        */
    uint8_t  dead;            /* silence detected, window running         */
    uint8_t  saw_frames;      /* a host has talked to us since power-on   */
    uint8_t  suspended;       /* host asked us to suspend                 */
    uint8_t  gave_up;         /* ladder exhausted, wait for the host      */
    uint8_t  mounted;         /* host has configured us                   */
    uint8_t  enum_waiting;    /* counting an unconfigured enumeration     */
    uint8_t  enum_attempts;   /* rebuilds spent on stuck enumeration      */
} he36_usb_watch_t;

void he36_usb_watch_init(he36_usb_watch_t *w);

/*
 * One step. `frame` is the controller's frame counter, `suspended` the last
 * suspend/resume notification, `mounted` whether the host has configured us
 * (tud_mounted()). Returns the action the caller should perform; the caller
 * owns the side effects, which keeps this function pure.
 */
he36_usb_action_t he36_usb_watch_step(he36_usb_watch_t *w, uint32_t now_ms,
                                      uint16_t frame, int suspended, int mounted);

/*
 * Cold-start bring-up ladder. The watcher above deliberately refuses to act
 * until a host has talked to us once; that is what makes it safe on a charging
 * port, and it is also why it cannot help with the failure this board actually
 * showed: a power-up after which the host never sees the device at all. In that
 * state the keyboard is already useless, so retrying costs nothing, and the
 * first thing to retry is not the device stack but the analogue start-up that
 * a "reset and run" from a debugger never repeats (see docs/DECISIONS.md).
 *
 * The order is the same cheap-to-expensive one as the watcher, with one
 * addition: after two detach/rebuild rounds the chip resets itself, because a
 * reset is the only operation that repeats the crystal start and the PHY
 * reference from a cold rail. That budget is persistent (the count is kept in
 * the .noinit mailbox across the resets it spends), so it cannot become a
 * reset loop: at most HE36_USB_BOOT_MAX_REBOOTS resets per power-up, after
 * which the ladder keeps re-attaching slowly and forever.
 */
#define HE36_USB_BOOT_MS 1200u          /* first wait after tusb_init()       */
#define HE36_USB_BOOT_RETRY_MS 2500u    /* spacing before the reset budget    */
#define HE36_USB_BOOT_SLOW_MS 5000u     /* spacing once the budget is spent   */
#define HE36_USB_BOOT_MAX_REBOOTS 3u
#define HE36_USB_BOOT_MAX_ATTEMPTS 5u   /* attempt 5 is the reboot            */

typedef struct {
    uint32_t since_ms;   /* start of the current bring-up window        */
    uint8_t  attempts;   /* actions taken since power-on                */
    uint8_t  reboots;    /* chip resets spent, persistent across them   */
    uint8_t  started;    /* since_ms has been initialised               */
    uint8_t  answered;   /* a host has spoken: the bring-up is over     */
} he36_usb_boot_t;

/* `reboots_used` comes from .noinit: it is the count the previous boot spent. */
void he36_usb_boot_init(he36_usb_boot_t *b, uint32_t now_ms, uint8_t reboots_used);

/*
 * One step of the bring-up. `host_traffic` is "the frame counter moved since
 * the last call", `mounted` is tud_mounted(), `suspended` the DCD's suspend
 * state. Once a host answers, this returns NONE forever after: recovery then
 * belongs to the watcher, which knows the difference between a dead host and a
 * host that is merely enumerating.
 */
he36_usb_action_t he36_usb_boot_step(he36_usb_boot_t *b, uint32_t now_ms,
                                     int host_traffic, int mounted, int suspended);

/* Chip resets spent so far (the value to keep in .noinit). */
uint8_t he36_usb_boot_reboots(const he36_usb_boot_t *b);

#endif /* HE36_USB_WATCH_H */