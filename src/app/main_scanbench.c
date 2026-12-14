/*
 * HE36 scan acquisition benchmark.
 *
 * Deliberately omits USB, libhmk matrix/layout work and LED rendering. It uses
 * the same fast settled scanner and the same ADC/RGB-effects clock branch as
 * the Foundation product image, while HE36_SENSOR_RAW_ONLY removes BSP
 * filtering and baseline work. The debugger-visible scan block remains at
 * HE36_SCAN_ADDR. This image measures acquisition throughput in isolation; it
 * does not validate RGB integration or analog settling on the board.
 */
#include "he36_platform.h"
#include "he36_regs.h"
#include "he36_iwdg.h"
#include "he36_sensor.h"

/* Inspect offline symbols and capture these fields only under an approved
 * hardware test plan. Each window uses the device timebase and counts
 * completed ordered matrices rather than ADC trigger events. */
volatile uint32_t g_he36_scanbench_window_ticks;
volatile uint32_t g_he36_scanbench_window_matrices;
volatile uint32_t g_he36_scanbench_window_id;
volatile uint32_t g_he36_scanbench_tick_hz;

int main(void)
{
    he36_tick_init();
    if (he36_iwdg_start(8000u) != 0) {
        for (;;) {
        }
    }
    if (he36_sensor_init(HE36_SCANBENCH_SAMPLE_CODE, HE36_SCANBENCH_SETTLE_US) != 0) {
        for (;;) {
            he36_iwdg_feed();
        }
    }

    uint32_t last_feed = HE36_SYSTICK->CNT_L;
    uint32_t window_start = last_feed;
    uint32_t window_seq = g_he36_scan.seq;
    const uint32_t tick_hz = he36_tick_hz();
    g_he36_scanbench_tick_hz = tick_hz;
    const uint32_t feed_interval = tick_hz / 1000u;
    for (;;) {
        (void)he36_sensor_poll();
        const uint32_t now = HE36_SYSTICK->CNT_L;
        if ((uint32_t)(now - last_feed) >= feed_interval) {
            he36_iwdg_feed();
            last_feed = now;
            if ((uint32_t)(now - window_start) >= tick_hz) {
                g_he36_scanbench_window_ticks = now - window_start;
                g_he36_scanbench_window_matrices = g_he36_scan.seq - window_seq;
                g_he36_scanbench_window_id++;
                window_start = now;
                window_seq = g_he36_scan.seq;
            }
        }
    }
}
