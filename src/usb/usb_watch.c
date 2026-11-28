/*
 * HE36 Reloaded - host-presence watcher. See he36_usb_watch.h.
 *
 * The ladder is deliberately ordered from cheapest to most destructive:
 *
 *   1  re-attach   drop the D+ pull-up for 60 ms. A host that lost the
 *                  device mid-transfer keeps the port in a failed state
 *                  until it sees a real detach; a bare re-init does not
 *                  produce one. Costs ~60 ms and no state.
 *   2  rebuild     deinit TinyUSB, soft-reset the USBHS PHY, init again.
 *                  Recovers a controller left with a stale 48 MHz source
 *                  or a wedged endpoint, which a pull-up cycle cannot.
 *   3  re-attach again, 4 rebuild again - the two failures are not always
 *      ordered the same way, so both get a second turn.
 *   5  reboot      request a system reset: the only way back from a state
 *                  the peripheral cannot leave (for example a PHY that lost
 *                  its reference clock when the rail sagged). Bounded: on
 *                  the next boot `saw_frames` is zero again, so the watcher
 *                  will not reboot a device that is plugged into a charger.
 *
 * Nothing happens before a host has been seen once since power-on. That one
 * rule is what makes the reboot safe: a keyboard on a charging port (no
 * host, no frames, ever) never resets itself, and after a reboot the counter
 * starts at zero, so a host that is really gone cannot cause a reset loop.
 *
 * A second, independent rule covers the opposite failure: the host is sending
 * frames but has not configured us. That is not a disconnect - the frames prove
 * the host is there - it is an enumeration that stalled, which is exactly what
 * this board did when EP0 answered NAK forever (D-027). The answer is a
 * rebuild, not a detach, and it is capped so a host that never configures us
 * cannot keep the device in a rebuild loop.
 */
#include "he36_usb_watch.h"

void he36_usb_watch_init(he36_usb_watch_t *w)
{
    if (w == 0) {
        return;
    }

    w->dead_since_ms = 0u;
    w->attempts = 0u;
    w->enum_since_ms = 0u;
    w->enum_waiting = 0u;
    w->enum_attempts = 0u;
    w->mounted = 0u;
    w->frames = 0u;
    w->longest_gap_ms = 0u;
    w->last_frame = 0u;
    w->dead = 0u;
    w->saw_frames = 0u;
    w->suspended = 0u;
    w->gave_up = 0u;
}

static uint32_t watch_window_ms(const he36_usb_watch_t *w)
{
    /* The first action waits only for the short timeout; every retry gets a
     * longer window so a 400 ms host hiccup cannot cause five attempts. */
    return (w->attempts == 0u) ? HE36_USB_WATCH_DEAD_MS : HE36_USB_WATCH_RETRY_MS;
}

he36_usb_action_t he36_usb_watch_step(he36_usb_watch_t *w, uint32_t now_ms,
                                      uint16_t frame, int suspended, int mounted)
{
    int traffic;

    if (w == 0) {
        return HE36_USB_ACT_NONE;
    }

    w->suspended = (suspended != 0) ? 1u : 0u;
    w->mounted = (mounted != 0) ? 1u : 0u;
    traffic = (frame != w->last_frame) ? 1 : 0;
    if (traffic != 0) {
        /* A moving frame counter is itself a resume indication, even when the
         * controller omitted its resume callback. */
        w->suspended = 0u;
    }

    if (traffic != 0) {
        /* The host is talking again. Close the silence window and forget
         * every attempt: the ladder always restarts from the cheapest step. */
        if (w->dead != 0u) {
            uint32_t gap = now_ms - w->dead_since_ms;

            if (gap > w->longest_gap_ms) {
                w->longest_gap_ms = gap;
            }
        }
        w->last_frame = frame;
        w->frames++;
        w->saw_frames = 1u;
        w->dead = 0u;
        w->attempts = 0u;
        w->gave_up = 0u;
    }

    if (w->saw_frames == 0u) {
        return HE36_USB_ACT_NONE;
    }

    if (w->mounted != 0u) {
        /* Configured: the host is healthy. Reset the enumeration budget so a
         * later struggle gets a full one. Note that a configured device that
         * is then unplugged stays "configured" until the next bus reset, so
         * this must not veto the silence ladder below. */
        w->enum_waiting = 0u;
        w->enum_attempts = 0u;
    } else if (traffic != 0) {
        /* Frames without a configuration: the host is enumerating us and not
         * getting there. Wait a human-visible moment, then rebuild once. */
        if (w->enum_waiting == 0u) {
            w->enum_waiting = 1u;
            w->enum_since_ms = now_ms;
        } else if ((uint32_t)(now_ms - w->enum_since_ms) >= HE36_USB_WATCH_ENUM_MS) {
            w->enum_waiting = 0u;
            if (w->enum_attempts < HE36_USB_WATCH_ENUM_MAX) {
                w->enum_attempts++;
                return HE36_USB_ACT_REBUILD;
            }
        }
    }

    if (traffic != 0) {
        return HE36_USB_ACT_NONE;
    }
    /* No frames at all from here on. */
    if (w->gave_up != 0u) {
        return HE36_USB_ACT_NONE;
    }

    if (w->suspended != 0u) {
        /* An idle or sleeping host stops sending frames on purpose, and this
         * port cannot send a remote wake-up. Acting here would turn every
         * selective suspend into a disconnect - and would break "press a key
         * to wake the machine", which needs the port to stay configured. */
        w->dead = 0u;
        return HE36_USB_ACT_NONE;
    }

    if (w->dead == 0u) {
        w->dead = 1u;
        w->dead_since_ms = now_ms;
        return HE36_USB_ACT_NONE;
    }

    if ((uint32_t)(now_ms - w->dead_since_ms) < watch_window_ms(w)) {
        return HE36_USB_ACT_NONE;
    }

    w->dead_since_ms = now_ms;
    w->attempts++;

    switch (w->attempts) {
    case 1u:
    case 3u:
        return HE36_USB_ACT_REATTACH;
    case 2u:
    case 4u:
        return HE36_USB_ACT_REBUILD;
    case HE36_USB_WATCH_MAX_ATTEMPTS:
        return HE36_USB_ACT_REBOOT;
    default:
        w->gave_up = 1u;
        return HE36_USB_ACT_NONE;
    }
}

void he36_usb_boot_init(he36_usb_boot_t *b, uint32_t now_ms, uint8_t reboots_used)
{
    if (b == 0) {
        return;
    }

    b->since_ms = now_ms;
    b->attempts = 0u;
    b->reboots = (reboots_used > HE36_USB_BOOT_MAX_REBOOTS) ? HE36_USB_BOOT_MAX_REBOOTS
                                                           : reboots_used;
    b->started = 1u;
    b->answered = 0u;
}

uint8_t he36_usb_boot_reboots(const he36_usb_boot_t *b)
{
    return (b == 0) ? 0u : b->reboots;
}

static uint32_t boot_window_ms(const he36_usb_boot_t *b)
{
    if (b->attempts == 0u) {
        return HE36_USB_BOOT_MS;
    }
    if (b->attempts < HE36_USB_BOOT_MAX_ATTEMPTS) {
        return HE36_USB_BOOT_RETRY_MS;
    }
    return HE36_USB_BOOT_SLOW_MS;
}

he36_usb_action_t he36_usb_boot_step(he36_usb_boot_t *b, uint32_t now_ms,
                                     int host_traffic, int mounted, int suspended)
{
    if (b == 0) {
        return HE36_USB_ACT_NONE;
    }

    if (host_traffic != 0 || mounted != 0) {
        /* A host answered. Whatever the bring-up was doing, it is over, and the
         * watcher's ladder owns the next decision. The latch makes this final:
         * a caller that keeps stepping the bring-up after a successful attach
         * must not be able to detach a working keyboard. */
        b->answered = 1u;
        b->attempts = 0u;
        b->since_ms = now_ms;
        return HE36_USB_ACT_NONE;
    }

    if (b->answered != 0u) {
        return HE36_USB_ACT_NONE;
    }

    if (suspended != 0) {
        /* A suspend can only follow a bus reset, so a host exists after all;
         * re-attaching would undo the port state the host just built. */
        b->since_ms = now_ms;
        return HE36_USB_ACT_NONE;
    }

    if (b->started == 0u) {
        b->started = 1u;
        b->since_ms = now_ms;
        return HE36_USB_ACT_NONE;
    }

    if ((uint32_t)(now_ms - b->since_ms) < boot_window_ms(b)) {
        return HE36_USB_ACT_NONE;
    }

    b->since_ms = now_ms;
    if (b->attempts < 255u) {
        b->attempts++;
    }

    switch (b->attempts) {
    case 1u:
    case 3u:
        return HE36_USB_ACT_REATTACH;
    case 2u:
    case 4u:
        return HE36_USB_ACT_REBUILD;
    case HE36_USB_BOOT_MAX_ATTEMPTS:
        /* The last step that is not free. It is spent once per power-up, and
         * only when a reset can still change the outcome. */
        if (b->reboots < HE36_USB_BOOT_MAX_REBOOTS) {
            b->reboots++;
            return HE36_USB_ACT_REBOOT;
        }
        return HE36_USB_ACT_REATTACH;
    default:
        /* Budget spent: keep trying the cheap step, slowly, forever. A device
         * that is not mounted has nothing better to do, and the host may be
         * powered but wedged (its port recovers on the next real detach). */
        return HE36_USB_ACT_REATTACH;
    }
}
