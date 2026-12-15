#ifndef HE36_SCAN_TELEMETRY_H
#define HE36_SCAN_TELEMETRY_H

#include <stdint.h>

#ifndef HE36_DETAILED_PERF_TIMING
#define HE36_DETAILED_PERF_TIMING 1
#endif

#ifndef HE36_SCAN_POLL_PROFILING
#define HE36_SCAN_POLL_PROFILING 1
#endif

typedef struct {
    uint32_t count;
    uint32_t total;
    uint32_t max;
} he36_scan_timing_t;

/* Low SysTick words are subtracted modulo 2^32, as are cumulative totals. */
static inline void he36_scan_timing_add(he36_scan_timing_t *timing, uint32_t ticks)
{
    timing->count++;
    timing->total += ticks;
    if (ticks > timing->max) {
        timing->max = ticks;
    }
}

typedef struct {
    uint32_t valid_banks;
    uint32_t acquired_matrices;
    uint32_t published_banks;
    uint32_t processed_banks;
    uint32_t processed_matrices;
    uint32_t dma_errors;
    uint32_t sync_errors;
    uint32_t unexpected_triggers;
    uint32_t timeouts;
    uint32_t irq_entries;
    uint32_t queue_overflows;
    uint32_t dropped_banks;
    uint32_t queue_high_water;
    uint32_t restarts;
    uint32_t settings_pauses;
    uint32_t consumer_resync_drops;
    uint32_t bank_target_overruns;
} he36_scan_counters_t;

typedef struct {
    he36_scan_timing_t bank_interval;
    he36_scan_timing_t service_interval;
    he36_scan_timing_t select_to_arm;
    he36_scan_timing_t snapshot_validation;
    he36_scan_timing_t copying;
    he36_scan_timing_t arm_to_observation;
    he36_scan_timing_t rearm;
    he36_scan_timing_t bank_switch;
    he36_scan_timing_t foreground_processing;
    he36_scan_timing_t isr_body;
    he36_scan_timing_t settings_pause;
} he36_scan_timings_t;

extern he36_scan_counters_t g_he36_scan_counters;
#if HE36_DETAILED_PERF_TIMING
extern he36_scan_timings_t g_he36_scan_timings;
#endif

#endif
