/*
 * HE36 Reloaded - one-slot HID keyboard report path (see hid_keyboard.c).
 */
#ifndef HE36_HID_KEYBOARD_H
#define HE36_HID_KEYBOARD_H

#include <stdint.h>

/* Boot-protocol keyboard report: modifiers, reserved, six keycodes. */
#define HE36_HID_REPORT_LEN 8u

/* Offer a report. Replaces any report that has not been sent yet. */
void he36_hid_offer(uint8_t const report[HE36_HID_REPORT_LEN]);

/* Send the offered report if the endpoint is ready. Call from tud_task() side. */
void he36_hid_pump(void);

/* offered = reports handed in, sent = accepted by the endpoint, done = acked. */
void he36_hid_stats(uint32_t *offered, uint32_t *sent, uint32_t *done);

#endif /* HE36_HID_KEYBOARD_H */