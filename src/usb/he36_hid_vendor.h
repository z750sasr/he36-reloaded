/*
 * HE36 Reloaded - vendor diagnostic channel over the keyboard's HID interface.
 *
 * The device answers a 63-byte vendor-defined feature report (usage page
 * 0xFF00, no report id) with GET_REPORT and takes the request that selects the
 * answer with SET_REPORT. Both are class control transfers on endpoint 0: the
 * interrupt IN path that carries keystrokes is not involved, and a host that
 * never touches the report sees exactly the keyboard it saw before.
 *
 * This module is the transport only. It remembers the last request and asks a
 * provider installed by the application for the bytes of the answer, so the
 * keyboard image owns the data and this file stays free of sensor knowledge.
 */
#ifndef HE36_HID_VENDOR_H
#define HE36_HID_VENDOR_H

#include <stdint.h>

/*
 * Payload size of the feature report. The descriptor in usb_descriptors.c must
 * declare the same count; tools/validate_elf.py parses the flashed descriptor
 * and fails the build if the two ever disagree.
 */
#define HE36_VDIAG_REPORT_LEN 63u

/*
 * Fill `out` (capacity `out_len`) with the answer to `request`. Called on every
 * GET_REPORT, so it must not block and must not read memory that may be
 * changing under it in a way that matters - it runs in the USB task context.
 */
typedef void (*he36_vdiag_fill_fn)(uint8_t const *request, uint16_t request_len,
                                   uint8_t *out, uint16_t out_len);

void he36_vdiag_set_provider(he36_vdiag_fill_fn fill);

/* Store a SET_REPORT request. Over-long requests are truncated, not refused. */
void he36_vdiag_set_request(uint8_t const *data, uint16_t len);

/*
 * Pack the answer into `out` and return the number of bytes to send. Returns 0
 * when there is no room, which makes the USB stack stall the request instead of
 * sending a zero-length report that a host would read as data.
 */
uint16_t he36_vdiag_get_response(uint8_t *out, uint16_t reqlen);

/* Requests received and answers served, since boot. */
uint32_t he36_vdiag_sets(void);
uint32_t he36_vdiag_gets(void);

#endif /* HE36_HID_VENDOR_H */
