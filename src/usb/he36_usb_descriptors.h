/*
 * Descriptor request counters.
 *
 * Part of the GPL-3.0-or-later libhmk port for the HE36 keyboard.
 */
#ifndef HE36_USB_DESCRIPTORS_H
#define HE36_USB_DESCRIPTORS_H

#include <stdint.h>

/* Counts one callback invocation per host descriptor request. Callable from
 * the interrupt-blessed DCD path, so it only touches static counters. */
void he36_usb_desc_note(uint32_t which, uint32_t detail);

/* Mount events, counted where tud_mount_cb() lives. */
void he36_usb_desc_note_mount(void);

/* Snapshot for the mailbox: see he36_mailbox.h for the word meanings. */
void he36_usb_desc_stats(uint32_t out[4]);

#endif /* HE36_USB_DESCRIPTORS_H */
