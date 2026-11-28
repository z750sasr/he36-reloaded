/*
 * HE36 Reloaded - HID keyboard report path.
 *
 * There is exactly one report in flight. A caller offers an 8-byte boot-style
 * keyboard report; the USB task sends it when the endpoint is ready and the
 * completion callback frees the slot. A single slot rather than a queue is a
 * deliberate choice: an 8-byte HID report that the host has not collected is
 * stale by the time it could be sent twice, and a queue would only let the
 * device fall further behind the host poll.
 *
 * Counters are exposed so the mailbox can answer the question the descriptor
 * alone cannot: does the host actually poll the interrupt IN endpoint, or does
 * it merely accept the descriptors?
 */
#include "he36_hid_keyboard.h"

#include <stdbool.h>
#include <string.h>

#include "tusb.h"

static uint8_t  s_report[HE36_HID_REPORT_LEN];
static bool     s_pending;
static uint32_t s_offered;
static uint32_t s_sent;
static uint32_t s_done;

void he36_hid_offer(uint8_t const report[HE36_HID_REPORT_LEN])
{
    s_offered++;
    memcpy(s_report, report, HE36_HID_REPORT_LEN);
    s_pending = true;
}

/* Called from the USB task loop, never from an interrupt. */
void he36_hid_pump(void)
{
    if (!s_pending || !tud_hid_ready()) {
        return;
    }

    if (tud_hid_report(0, s_report, HE36_HID_REPORT_LEN)) {
        s_pending = false;
        s_sent++;
    }
}

void he36_hid_stats(uint32_t *offered, uint32_t *sent, uint32_t *done)
{
    *offered = s_offered;
    *sent = s_sent;
    *done = s_done;
}

/* TinyUSB: the host acknowledged the last report, so the endpoint is free. */
void tud_hid_report_complete_cb(uint8_t instance, uint8_t const *report,
                                uint16_t len)
{
    (void)instance;
    (void)report;
    (void)len;

    s_done++;
}