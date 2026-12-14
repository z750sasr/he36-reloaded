#ifndef HE36_USB_PERF_H
#define HE36_USB_PERF_H

#include <stdbool.h>
#include <stdint.h>
#include "he36_regs.h"

/* This diagnostic uses the free-running low word. All observed intervals are
 * expected to be much shorter than a wrap (~239 s at 18 MHz). */
#ifdef HE36_USB_PERF_TEST_CLOCK
uint32_t he36_usb_perf_tick(void);
#else
static inline uint32_t he36_usb_perf_tick(void)
{
    return HE36_SYSTICK->CNT_L;
}
#endif

enum { HE36_USB_PERF_PAGE_COUNT = 8, HE36_USB_PERF_QUEUE_SLOTS = 8 };

extern volatile uint32_t he36_usb_perf_in_sequence;
extern volatile uint32_t he36_usb_perf_in_observed_at;

void he36_usb_perf_physical_edge(uint8_t key, bool pressed);
void he36_usb_perf_layout_edge(uint8_t key, bool pressed);
void he36_usb_perf_layout_done(void);
void he36_usb_perf_commit(unsigned slot);
void he36_usb_perf_armed(uint32_t at, uint32_t observation_sequence, int slot);
void he36_usb_perf_completed(uint32_t callback_at, bool queued_successor);
void he36_usb_perf_barrier(void);
void he36_usb_perf_page(uint8_t page, uint32_t words[14]);
void he36_usbhs_perf_status(uint32_t words[14]);

#endif
