#include <assert.h>
#include <stdio.h>
#include "he36_usb_perf.h"

static uint32_t now;
volatile uint32_t he36_usb_perf_in_sequence;
volatile uint32_t he36_usb_perf_in_observed_at;

uint32_t he36_usb_perf_tick(void) { return now; }
uint32_t he36_tick_hz(void) { return 18000000u; }
void he36_usbhs_perf_status(uint32_t words[14]) { words[0] = he36_tick_hz(); }

int main(void)
{
    uint32_t words[14];
    now = UINT32_MAX - 49u;
    he36_usb_perf_physical_edge(1, true);
    he36_usb_perf_layout_edge(1, true);
    now = 150u;
    he36_usb_perf_commit(0);
    he36_usb_perf_armed(600u, UINT32_MAX, 0);
    he36_usb_perf_in_sequence = 0;
    he36_usb_perf_in_observed_at = 2400u;
    he36_usb_perf_completed(2700u, true);
    he36_usb_perf_armed(5000u, 0u, -1);

    he36_usb_perf_page(4u, words);
    assert(words[0] == 1 && words[1] == 200 && words[2] == 200 && words[3] == 1);
    assert(words[7] == 1 && words[8] == 450 && words[11] == 1);
    he36_usb_perf_page(5u, words);
    assert(words[0] == 1 && words[1] == 1800 && words[4] == 1);
    assert(words[7] == 1 && words[8] == 300 && words[10] == 1);
    he36_usb_perf_page(6u, words);
    assert(words[0] == 1 && words[1] == 2300 && words[5] == 1);
    assert(words[7] == 1 && words[8] == 2600 && words[12] == 1);

    he36_usb_perf_completed(5100u, false); /* No observation, no queued successor. */
    he36_usb_perf_armed(5200u, 0u, -1);
    he36_usb_perf_in_sequence = 1;
    he36_usb_perf_in_observed_at = 5300u;
    he36_usb_perf_completed(5400u, true);
    he36_usb_perf_barrier(); /* Discard an already pending successor. */
    he36_usb_perf_armed(5500u, 1u, -1);
    he36_usb_perf_page(6u, words);
    assert(words[0] == 1 && words[7] == 1);

    now = 5600u;
    he36_usb_perf_physical_edge(2, false);
    he36_usb_perf_layout_edge(1, false);
    he36_usb_perf_commit(1);
    he36_usb_perf_page(4u, words);
    assert(words[0] == 1);
    he36_usb_perf_page(7u, words);
    assert(words[0] == 1 && words[1] == 1 && words[2] == 1);
    puts("USB report timing pairing, wraparound, histograms and queue barriers passed");
}
