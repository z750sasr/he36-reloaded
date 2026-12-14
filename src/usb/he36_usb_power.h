/* Foreground policy. Hardware pulse ownership lives in the USBHS backend. */
#ifndef HE36_USB_POWER_H
#define HE36_USB_POWER_H

#include <stdbool.h>
#include <stdint.h>

enum { HE36_WAKE_IDLE_MS = 6u, HE36_WAKE_RETRY_MS = 250u, HE36_RESUME_FLASH_GRACE_MS = 10u };

typedef struct {
    uint32_t since;
    uint32_t attempt_at;
    uint16_t frame;
    uint8_t advancing;
    bool allowed;
    bool pending;
    bool waiting;
} he36_usb_power_t;

static inline bool he36_usb_power_press(he36_usb_power_t *p)
{
    if (!p->allowed || p->pending || p->waiting)
        return false;
    p->pending = true;
    return true;
}

static inline bool he36_usb_power_progress(he36_usb_power_t *p, uint16_t frame,
                                           uint32_t now, bool signaling)
{
    if (signaling || now - p->since >= 4u)
        p->advancing = 0;
    if (!signaling && frame != p->frame) {
        p->since = now;
        if (p->advancing < 2u)
            ++p->advancing;
    }
    p->frame = frame;
    return p->advancing == 2u;
}

static inline bool he36_usb_power_due(const he36_usb_power_t *p, uint32_t now)
{
    /* Millisecond truncation can otherwise make a difference of 5 less than 5 ms. */
    return p->pending && now - p->since >= HE36_WAKE_IDLE_MS && !p->advancing;
}

static inline bool he36_usb_power_timeout(he36_usb_power_t *p, uint32_t now)
{
    if (!p->waiting || now - p->attempt_at < HE36_WAKE_RETRY_MS)
        return false;
    p->waiting = false;
    return true;
}
#endif
