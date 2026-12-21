/*
 * HE36 Reloaded - Hall sensor bank scanning (CH32V305).
 */
#include "he36_sensor.h"

#include "he36_adc.h"
#include "he36_platform.h"
#include "he36_regs.h"
#ifdef HE36_ADC_DMA_IRQ_SCAN
#include "he36_bank_queue.h"
#endif

/*
 * Placed at HE36_SCAN_ADDR by the linker so a debugger can dump it without
 * symbols. It is not preserved across boots: he36_sensor_init() clears it, so
 * a block that was never re-initialised is visibly stale rather than wrong.
 */
he36_scan_block_t g_he36_scan __attribute__((section(".noinit.he36_scan"), aligned(4)));

#ifdef HE36_ADC_TIMER_TRIGGERED
static volatile uint16_t s_dma[HE36_COLUMN_COUNT];
#elif defined(HE36_FAST_SCAN)
static volatile uint16_t s_dma[2u * HE36_COLUMN_COUNT];
#else
static volatile uint16_t s_dma[HE36_COLUMN_COUNT];
#endif
static unsigned s_bank;
static int s_running;
#ifndef HE36_SENSOR_RAW_ONLY
static int s_baseline_valid;
#endif
static uint8_t s_last_bank = 0xFFu;
static uint8_t s_active_sample_code = 0xFFu;
static uint16_t s_active_settle_us;

/* Pass bookkeeping for the free-running converter. */
#ifndef HE36_SENSOR_RAW_ONLY
static uint8_t s_filter_init_banks;
#endif
#ifndef HE36_ADC_DMA_IRQ_SCAN
static uint32_t s_seen_passes;   /* passes already consumed */
#endif
#ifdef HE36_SCAN_DIAGNOSTICS
#include "he36_scan_telemetry.h"
he36_scan_perf_t g_he36_scan_perf;
he36_scan_counters_t g_he36_scan_counters;
#if HE36_DETAILED_PERF_TIMING
he36_scan_timings_t g_he36_scan_timings;
#endif
static uint32_t s_diag_last_bank_at;
static int s_diag_have_bank;
static uint32_t s_diag_bank_passes;
#if HE36_SCAN_POLL_PROFILING
static uint32_t s_diag_last_poll_at;
static int s_diag_have_poll;
#endif
#endif
static uint16_t s_settle_us;
#if !defined(HE36_FAST_SCAN) && !defined(HE36_ADC_TIMER_TRIGGERED)
static int s_flush;              /* discard legacy DMA passes until bank settle   */
#endif
static uint32_t s_select_at;     /* time of the most recent bank change            */
#ifdef HE36_ADC_DMA_IRQ_SCAN
#define HE36_IRQ_SCAN_RETRY_LIMIT 3u
static _Atomic uint32_t s_pass_at;
static _Atomic uint32_t s_irq_fault;
static he36_bank_queue_t s_queue;
static uint32_t s_generation;
static uint32_t s_consumer_generation;
static unsigned s_expected_bank;
static unsigned s_restart_attempts;
static int s_paused;
#if defined(HE36_SCAN_DIAGNOSTICS) && HE36_DETAILED_PERF_TIMING
static uint32_t s_pause_at;
#endif
#else
static uint32_t s_pass_at;
#endif
#ifdef HE36_FOUNDATION_APP
static uint32_t s_ticks_per_us;
#endif

static inline uint32_t scan_now(void)
{
#ifdef HE36_FOUNDATION_APP
    return HE36_SYSTICK->CNT_L;
#else
    return (uint32_t)he36_micros();
#endif
}

static inline uint32_t scan_time(uint32_t microseconds)
{
#ifdef HE36_FOUNDATION_APP
    return microseconds * s_ticks_per_us;
#else
    return microseconds;
#endif
}


/*
 * The settle wait is applied as "no boundary counts before SETTLE_US has
 * elapsed since the bank change", so a bank change that lands just before a
 * pass boundary cannot smuggle half-settled samples into the published pass.
 */

static const struct {
    he36_gpio_regs_t *gpio;
    uint32_t mask;
} s_bank_output[HE36_BANK_COUNT] = {
#define BANK_OUTPUT(port, pin) {HE36_GPIO##port, 1u << (pin)},
    HE36_BANK_PIN_ROWS(BANK_OUTPUT)
#undef BANK_OUTPUT
};

/*
 * Drive every bank enable high (inactive). Called before enabling any bank so
 * the previously selected bank is always released first, as the OEM firmware
 * does: two enabled banks would parallel two sensor columns.
 */
static void banks_disable_all(void)
{
    for (unsigned i = 0; i < HE36_BANK_COUNT; i++) {
        he36_gpio_write(s_bank_output[i].gpio, s_bank_output[i].mask,
                        s_bank_output[i].mask);
    }
}

/* Select one bank: all off, then the active-low line of that bank low. */
static void bank_select(unsigned bank)
{
    banks_disable_all();
    if (bank < HE36_BANK_COUNT) {
        he36_gpio_write(s_bank_output[bank].gpio, s_bank_output[bank].mask,
                        0u); /* 0 = enabled (active low) */
    }
}

/* Normal scanning changes only the active-low pair, with break-before-make. */
static inline void bank_switch(unsigned old_bank, unsigned new_bank)
{
    he36_gpio_write(s_bank_output[old_bank].gpio, s_bank_output[old_bank].mask,
                    s_bank_output[old_bank].mask);
    he36_gpio_write(s_bank_output[new_bank].gpio, s_bank_output[new_bank].mask, 0u);
}

static void publish_bank(unsigned bank, const volatile uint16_t *samples)
{
#ifndef HE36_SENSOR_RAW_ONLY
    const uint8_t bank_mask = (uint8_t)(1u << bank);
    const int filter_initialized = (s_filter_init_banks & bank_mask) != 0u;
#endif
    for (unsigned slot = 0; slot < HE36_COLUMN_COUNT; slot++) {
        unsigned key = bank * HE36_COLUMN_COUNT + slot;
        uint16_t raw = samples[slot];

        g_he36_scan.raw[key] = raw;
#ifndef HE36_SENSOR_RAW_ONLY
        if (g_he36_scan.baseline[key] != 0u) {
            /*
             * Rest tracking. The Hall outputs drift with temperature (measured:
             * ~65 counts over the first seconds after a cold power-on, i.e.
             * small but well above sensor noise), so a baseline captured once
             * at boot would slowly turn into false presses. A key that is
             * within the tracking band is at rest by definition, so its
             * reference is pulled towards the live value by 1/64 per pass.
             */
            int32_t delta = (int32_t)raw - (int32_t)g_he36_scan.baseline[key];

            if (delta > -(int32_t)HE36_SENSOR_TRACK_BAND &&
                delta < (int32_t)HE36_SENSOR_TRACK_BAND) {
                /* 1/16 per pass with a minimum step of one count, so the
                 * residual settles to zero instead of stalling at the
                 * truncation step of the division. */
                int32_t step = delta / 16;

                if (step == 0 && delta != 0) {
                    step = (delta > 0) ? 1 : -1;
                }
                g_he36_scan.baseline[key] =
                    (uint16_t)((int32_t)g_he36_scan.baseline[key] + step);
            }
        }
        if (!filter_initialized) {
            /* A bank is always published as a complete twelve-key snapshot,
             * so one bit per bank is sufficient to mark its filters seeded. */
            g_he36_scan.filtered[key] = raw;
        } else {
            g_he36_scan.filtered[key] = he36_smooth_u16(g_he36_scan.filtered[key], raw);
        }
#endif
    }
#ifndef HE36_SENSOR_RAW_ONLY
    s_filter_init_banks |= bank_mask;
#endif
    g_he36_scan.banks++;
#if defined(HE36_SCAN_DIAGNOSTICS) && !defined(HE36_ADC_DMA_IRQ_SCAN)
    g_he36_scan_counters.published_banks++;
#endif
    g_he36_scan.stage = HE36_STAGE_SCANNING;
    s_last_bank = (uint8_t)bank;
}

#ifdef HE36_SCAN_DIAGNOSTICS
static void record_accepted_bank(unsigned bank, uint32_t now, uint32_t selected_at)
{
    g_he36_scan_counters.valid_banks++;
    if (bank == HE36_BANK_COUNT - 1u) {
        g_he36_scan_counters.acquired_matrices++;
    }
    if (s_diag_have_bank) {
        const uint32_t interval = now - s_diag_last_bank_at;
#if HE36_DETAILED_PERF_TIMING
        he36_scan_timing_add(&g_he36_scan_timings.bank_interval, interval);
#endif
        /* 41.667 us per bank is the measurement target for all backends. */
        if (interval > scan_time(125u) / HE36_BANK_COUNT) {
            g_he36_scan_counters.bank_target_overruns++;
        }
    }
    s_diag_last_bank_at = now;
    s_diag_have_bank = 1;
    g_he36_scan_perf.accepted_banks++;
    switch (s_diag_bank_passes) {
    case 1u: g_he36_scan_perf.bank_1_pass++; break;
    case 2u: g_he36_scan_perf.bank_2_pass++; break;
    case 3u: g_he36_scan_perf.bank_3_pass++; break;
    default: g_he36_scan_perf.bank_4_plus_pass++; break;
    }
    const uint32_t bank_ticks = now - selected_at;
    if (bank_ticks > g_he36_scan_perf.max_bank_ticks) {
        g_he36_scan_perf.max_bank_ticks = bank_ticks;
    }
    s_diag_bank_passes = 0u;
}
#endif

#ifdef HE36_ADC_TIMER_TRIGGERED
static int timer_next_bank(unsigned next_bank, uint32_t completed_banks)
{
#ifndef HE36_ADC_EARLY_BANK_SELECT
#if defined(HE36_SCAN_DIAGNOSTICS) && HE36_DETAILED_PERF_TIMING
    const uint32_t switch_at = scan_now();
#endif
    bank_switch(s_bank, next_bank);
    s_select_at = scan_now();
#endif
#if defined(HE36_SCAN_DIAGNOSTICS) && HE36_DETAILED_PERF_TIMING
#ifdef HE36_ADC_EARLY_BANK_SELECT
    const uint32_t rearm_start = scan_now();
#else
    const uint32_t rearm_start = s_select_at;
#endif
#endif
    he36_adc_failure_set_context(next_bank, completed_banks);
    const int armed = he36_adc_timer_rearm();
#if defined(HE36_SCAN_DIAGNOSTICS) && HE36_DETAILED_PERF_TIMING
    const uint32_t rearmed_at = scan_now();
#endif
    if (armed != 0 || he36_adc_trigger_next() != 0) {
#ifdef HE36_SCAN_DIAGNOSTICS
        g_he36_scan_counters.sync_errors++;
#endif
        return -1;
    }
#if defined(HE36_SCAN_DIAGNOSTICS) && HE36_DETAILED_PERF_TIMING
    he36_scan_timing_add(&g_he36_scan_timings.select_to_arm,
                         he36_adc_timer_armed_at() - s_select_at);
#ifndef HE36_ADC_EARLY_BANK_SELECT
    he36_scan_timing_add(&g_he36_scan_timings.bank_switch, s_select_at - switch_at);
#endif
    he36_scan_timing_add(&g_he36_scan_timings.rearm, rearmed_at - rearm_start);
#endif
    return 0;
}
#endif

static void finish_matrix(void)
{
    g_he36_scan.seq++;
#ifndef HE36_SENSOR_RAW_ONLY
    if (!s_baseline_valid) {
        for (unsigned i = 0; i < HE36_KEY_COUNT; i++) {
            g_he36_scan.baseline[i] = g_he36_scan.filtered[i];
        }
        s_baseline_valid = 1;
    }
#endif
}

#ifdef HE36_ADC_DMA_IRQ_SCAN
/* Foreground may take ownership only with the DMA interrupt disabled. */
static int irq_scan_start(void)
{
    s_bank = 0u;
    s_expected_bank = 0u;
    atomic_store_explicit(&s_irq_fault, 0u, memory_order_relaxed);
    bank_select(s_bank);
    s_select_at = scan_now();
    atomic_store_explicit(&s_pass_at, s_select_at, memory_order_relaxed);
    he36_adc_failure_set_context(s_bank, s_generation);
    g_he36_scan.stage = HE36_STAGE_CONVERTING;
    s_running = 1;
    if (he36_adc_start() != 0 ||
        he36_adc_passes() != 0u || he36_adc_dma_irq_start() != 0) {
        he36_adc_stop();
        banks_disable_all();
        g_he36_scan.stage = HE36_STAGE_ADC_FAILED;
        s_running = 0;
        return -1;
    }
    return 0;
}

static void irq_scan_quiesce(void)
{
    he36_adc_stop();
    banks_disable_all();
    const uint32_t discarded = he36_bank_queue_discard(&s_queue);
#ifdef HE36_SCAN_DIAGNOSTICS
    g_he36_scan_counters.dropped_banks += discarded;
    s_diag_have_bank = 0;
#else
    (void)discarded;
#endif
    s_expected_bank = 0u;
}

void he36_sensor_pause(void)
{
    if (!s_running || s_paused) {
        return;
    }
#ifdef HE36_SCAN_DIAGNOSTICS
#if HE36_DETAILED_PERF_TIMING
    s_pause_at = scan_now();
#endif
    g_he36_scan_counters.settings_pauses++;
#endif
    irq_scan_quiesce();
    s_paused = 1;
}

void he36_sensor_resume(void)
{
    if (!s_paused) {
        return;
    }
    s_paused = 0;
    if (irq_scan_start() != 0) {
        g_he36_scan.errors++;
    }
#if defined(HE36_SCAN_DIAGNOSTICS) && HE36_DETAILED_PERF_TIMING
    he36_scan_timing_add(&g_he36_scan_timings.settings_pause, scan_now() - s_pause_at);
#endif
}

static void irq_scan_fault(void)
{
    he36_adc_stop();
    banks_disable_all();
    atomic_store_explicit(&s_irq_fault, 1u, memory_order_release);
}

void he36_sensor_dma_irq(void)
{
    he36_bank_snapshot_t snapshot;
#ifdef HE36_ADC_EARLY_BANK_SELECT
    /* Keep the logical owner and timestamp of the old bank through the copy.
     * Only its physical enable changes early. TIM4 still runs its entire
     * configured settle window plus guard after CH1 has been rearmed. */
    const unsigned next_bank = (s_bank + 1u == HE36_BANK_COUNT) ? 0u : s_bank + 1u;
#ifdef HE36_SCAN_DIAGNOSTICS
    const uint32_t selected_at = s_select_at;
#endif
    if (he36_adc_timer_finish() != 1) {
        irq_scan_fault();
        return;
    }
#if defined(HE36_SCAN_DIAGNOSTICS) && HE36_DETAILED_PERF_TIMING
    const uint32_t switch_at = scan_now();
#endif
    bank_switch(s_bank, next_bank);
    s_select_at = scan_now();
#if defined(HE36_SCAN_DIAGNOSTICS) && HE36_DETAILED_PERF_TIMING
    he36_scan_timing_add(&g_he36_scan_timings.bank_switch, s_select_at - switch_at);
#endif
    const int result = he36_adc_timer_copy_completed(snapshot.samples);
#else
    const int result = he36_adc_timer_collect(snapshot.samples);
#endif
    if (result != 1) {
        irq_scan_fault();
        return;
    }
    const uint32_t now = scan_now();
    atomic_store_explicit(&s_pass_at, now, memory_order_relaxed);
    snapshot.bank = s_bank;
    snapshot.generation = ++s_generation;
#ifdef HE36_SCAN_DIAGNOSTICS
    const uint32_t flags = he36_adc_last_boundary_flags();
#endif
#ifndef HE36_ADC_EARLY_BANK_SELECT
#ifdef HE36_SCAN_DIAGNOSTICS
    const uint32_t selected_at = s_select_at;
#endif
    const unsigned next_bank = (s_bank + 1u == HE36_BANK_COUNT) ? 0u : s_bank + 1u;
#endif
    const int rearmed = timer_next_bank(next_bank, s_generation);
#ifdef HE36_SCAN_DIAGNOSTICS
    if ((flags & (HE36_DMA_INTFR_HT1 | HE36_DMA_INTFR_TC1)) ==
        (HE36_DMA_INTFR_HT1 | HE36_DMA_INTFR_TC1)) {
        g_he36_scan_perf.both_dma_flags++;
    }
    g_he36_scan_perf.dma_boundaries++;
    s_diag_bank_passes = 1u;
    record_accepted_bank(snapshot.bank, now, selected_at);
#endif
    if (rearmed != 0) {
#ifdef HE36_SCAN_DIAGNOSTICS
        g_he36_scan_counters.dropped_banks++;
#endif
        irq_scan_fault();
        return;
    }
    s_bank = next_bank;

    /* DMA now owns its original buffer again. This copy owns all 12 samples
     * independently and becomes visible only after it is fully written. */
    const uint32_t depth = he36_bank_queue_push(&s_queue, &snapshot);
#ifdef HE36_SCAN_DIAGNOSTICS
    if (depth == 0u) {
        g_he36_scan_counters.queue_overflows++;
        g_he36_scan_counters.dropped_banks++;
    } else {
        g_he36_scan_counters.published_banks++;
        if (depth > g_he36_scan_counters.queue_high_water) {
            g_he36_scan_counters.queue_high_water = depth;
        }
    }
#else
    (void)depth;
#endif
}

static int irq_scan_recover(void)
{
    g_he36_scan.errors++;
    irq_scan_quiesce();
    if (s_restart_attempts++ >= HE36_IRQ_SCAN_RETRY_LIMIT) {
        g_he36_scan.stage = HE36_STAGE_ADC_FAILED;
        s_running = 0;
        return -1;
    }
#ifdef HE36_SCAN_DIAGNOSTICS
    g_he36_scan_counters.restarts++;
#endif
    return irq_scan_start();
}

static int sensor_poll(uint32_t now)
{
    if (!s_running) {
        return -1;
    }
    if (s_paused) {
        return 0;
    }
    if (atomic_load_explicit(&s_irq_fault, memory_order_acquire)) {
        return irq_scan_recover();
    }
    const uint32_t last_pass = atomic_load_explicit(&s_pass_at, memory_order_relaxed);
    const uint32_t age = now - last_pass;
    if (age > scan_time(HE36_SENSOR_STALL_US) &&
        scan_now() - last_pass > scan_time(HE36_SENSOR_STALL_US)) {
        he36_adc_dma_irq_disable();
        /* Recheck after excluding the ISR so a late valid completion wins. */
        if (last_pass == atomic_load_explicit(&s_pass_at, memory_order_relaxed)) {
#ifdef HE36_SCAN_DIAGNOSTICS
            g_he36_scan_counters.timeouts++;
#endif
            he36_adc_failure_report(HE36_ADC_FAIL_SCANNER_STALL);
            return irq_scan_recover();
        }
        if (atomic_load_explicit(&s_irq_fault, memory_order_acquire)) {
            return irq_scan_recover();
        }
        he36_adc_dma_irq_enable();
    }

    he36_bank_snapshot_t snapshot;
    if (!he36_bank_queue_pop(&s_queue, &snapshot)) {
        return 0;
    }
    if (snapshot.bank != s_expected_bank ||
        (s_expected_bank != 0u && snapshot.generation - s_consumer_generation != 1u)) {
        /* After a dropped record, resume publication at bank zero. This
         * prevents a mixed or incomplete frame from incrementing seq. */
        s_expected_bank = 0u;
        if (snapshot.bank != 0u) {
#ifdef HE36_SCAN_DIAGNOSTICS
            g_he36_scan_counters.consumer_resync_drops++;
#endif
            return 0;
        }
    }
    s_consumer_generation = snapshot.generation;
    publish_bank(snapshot.bank, snapshot.samples);
    if (++s_expected_bank == HE36_BANK_COUNT) {
        s_expected_bank = 0u;
        s_restart_attempts = 0u;
        finish_matrix();
    }
    return 1;
}
#endif

int he36_sensor_init(uint8_t adc_sample_code, uint16_t settle_us)
{
    if (!he36_sensor_tuning_valid(adc_sample_code, settle_us)) {
        return -1;
    }
    s_settle_us = settle_us;
#ifdef HE36_ADC_LONG_SETTLE
    /* Apply the experiment only to acquisition. The requested tuning remains
     * the calibration key. Report the effective delay through 0x9F. */
    if (s_settle_us < 8u) {
        s_settle_us = 8u;
    }
#endif
    s_active_sample_code = 0xFFu;
    s_active_settle_us = 0u;
    g_he36_scan.magic = HE36_SCAN_MAGIC;
    g_he36_scan.seq = 0u;
    g_he36_scan.banks = 0u;
    g_he36_scan.errors = 0u;
    g_he36_scan.stage = HE36_STAGE_INIT;
    for (unsigned i = 0; i < HE36_KEY_COUNT; i++) {
        g_he36_scan.raw[i] = 0u;
        g_he36_scan.filtered[i] = 0u;
        g_he36_scan.baseline[i] = 0u;
    }
    s_bank = 0u;
    s_running = 0;
#ifdef HE36_ADC_DMA_IRQ_SCAN
    he36_adc_dma_irq_disable();
    (void)he36_bank_queue_discard(&s_queue);
    s_generation = 0u;
    s_restart_attempts = 0u;
    s_paused = 0;
#endif
#ifndef HE36_SENSOR_RAW_ONLY
    s_baseline_valid = 0;
#endif
    s_last_bank = 0xFFu;
#ifndef HE36_SENSOR_RAW_ONLY
    s_filter_init_banks = 0u;
#endif
#ifdef HE36_SCAN_DIAGNOSTICS
    g_he36_scan_perf = (he36_scan_perf_t){0};
    g_he36_scan_counters = (he36_scan_counters_t){0};
#if HE36_DETAILED_PERF_TIMING
    g_he36_scan_timings = (he36_scan_timings_t){0};
#endif
    s_diag_have_bank = 0;
    s_diag_bank_passes = 0u;
#if HE36_SCAN_POLL_PROFILING
    s_diag_last_poll_at = 0u;
    s_diag_have_poll = 0;
#endif
#endif

    /* Bank enables: push-pull outputs, all inactive before anything else. */
    for (unsigned i = 0; i < HE36_BANK_COUNT; i++) {
        he36_gpio_regs_t *g = s_bank_output[i].gpio;
        const uint32_t mask = s_bank_output[i].mask;
        he36_gpio_clock(g);
        he36_gpio_write(g, mask, mask); /* Preload inactive before enabling output. */
        he36_gpio_config(g, he36_bank_pins[i].pin, HE36_GPIO_OUT_PP_50);
    }
    banks_disable_all();
    g_he36_scan.stage = HE36_STAGE_BANKS;

    he36_adc_failure_set_context(s_bank, g_he36_scan.banks);
    if (he36_adc_init(he36_scan_channels, HE36_COLUMN_COUNT, s_dma,
                      adc_sample_code, s_settle_us) != 0) {
        he36_adc_failure_report(HE36_ADC_FAIL_ADC_CONFIGURATION);
        g_he36_scan.stage = HE36_STAGE_ADC_FAILED;
        return -1;
    }

#ifdef HE36_FOUNDATION_APP
    s_ticks_per_us = he36_clock_hz() / 8000000u;
    if (!s_ticks_per_us) {
        return -1;
    }
#endif
    s_active_sample_code = adc_sample_code;
    s_active_settle_us = s_settle_us;
#ifdef HE36_ADC_DMA_IRQ_SCAN
    return irq_scan_start();
#else
    bank_select(s_bank);
    he36_delay_us(s_settle_us);
    g_he36_scan.stage = HE36_STAGE_ADC;
    s_select_at = scan_now();
    s_pass_at = s_select_at;
    s_seen_passes = 0u;
    if (he36_adc_start() != 0) {
        g_he36_scan.stage = HE36_STAGE_ADC_FAILED;
        return -1;
    }
    if (he36_adc_passes() != 0u) {
        g_he36_scan.errors++;
        he36_adc_stop();
        g_he36_scan.stage = HE36_STAGE_ADC_FAILED;
        return -1;
    }
#ifdef HE36_ADC_TIMER_TRIGGERED
    g_he36_scan.stage = HE36_STAGE_CONVERTING;
    s_running = 1;
    he36_adc_failure_set_context(s_bank, 0u);
    if (he36_adc_trigger_next() != 0) {
        g_he36_scan.stage = HE36_STAGE_ADC_FAILED;
        s_running = 0;
        he36_adc_stop();
        return -1;
    }
#else
#if !defined(HE36_FAST_SCAN) && !defined(HE36_ADC_TIMER_TRIGGERED)
    s_flush = 1;
#endif
    g_he36_scan.stage = HE36_STAGE_CONVERTING;
    s_running = 1;
#endif
    return 0;
#endif
}

#ifndef HE36_ADC_DMA_IRQ_SCAN
static int sensor_poll(void)
{
    if (!s_running) {
        return -1;
    }

    uint32_t passes = he36_adc_passes();
    uint32_t now = scan_now();

#ifdef HE36_ADC_TIMER_TRIGGERED
    uint16_t timer_samples[HE36_COLUMN_COUNT];
    he36_adc_failure_set_context(s_bank, g_he36_scan.banks);
    const int timer_result = he36_adc_timer_collect(timer_samples);
    if (timer_result < 0) {
        g_he36_scan.errors++;
        g_he36_scan.stage = HE36_STAGE_ADC_FAILED;
        s_running = 0;
        he36_adc_stop();
        return -1;
    }
    if (timer_result == 0) {
        if ((uint32_t)(now - s_pass_at) > scan_time(HE36_SENSOR_STALL_US)) {
            g_he36_scan.errors++;
#ifdef HE36_SCAN_DIAGNOSTICS
            g_he36_scan_counters.timeouts++;
            g_he36_scan_counters.restarts++;
            s_diag_have_bank = 0;
#endif
            he36_adc_failure_set_context(s_bank, g_he36_scan.banks);
            he36_adc_failure_report(HE36_ADC_FAIL_SCANNER_STALL);
            he36_adc_stop();
            bank_select(s_bank);
            s_select_at = scan_now();
            s_pass_at = s_select_at;
            s_seen_passes = 0u;
            if (he36_adc_start() != 0) {
                g_he36_scan.stage = HE36_STAGE_ADC_FAILED;
                s_running = 0;
                he36_adc_failure_report(HE36_ADC_FAIL_SCANNER_STALL);
                return -1;
            }
            he36_adc_failure_set_context(s_bank, g_he36_scan.banks);
            if (he36_adc_trigger_next() != 0) {
                g_he36_scan.stage = HE36_STAGE_ADC_FAILED;
                s_running = 0;
                he36_adc_stop();
                return -1;
            }
        }
        return 0;
    }
    passes = he36_adc_passes();
#else
    if (passes == s_seen_passes) {
        /* Nothing new: the free run may have died, which is worth counting. */
        if ((uint32_t)(now - s_pass_at) > scan_time(HE36_SENSOR_STALL_US)) {
            g_he36_scan.errors++;
#ifdef HE36_SCAN_DIAGNOSTICS
            g_he36_scan_counters.timeouts++;
            g_he36_scan_counters.restarts++;
            s_diag_have_bank = 0;
#endif
            he36_adc_failure_set_context(s_bank, g_he36_scan.banks);
            he36_adc_failure_report(HE36_ADC_FAIL_SCANNER_STALL);
            s_pass_at = now;
            he36_adc_stop();
            s_select_at = now;
            s_seen_passes = 0u;
            /* Start performs ADC peripheral reset and calibration before a
             * fresh rank-1 DMA transaction is armed. */
            if (he36_adc_start() != 0) {
                g_he36_scan.stage = HE36_STAGE_ADC_FAILED;
                s_running = 0;
                return -1;
            }
            s_seen_passes = he36_adc_passes();
#if !defined(HE36_FAST_SCAN) && !defined(HE36_ADC_TIMER_TRIGGERED)
            s_flush = 1;
#endif
        }
        return 0;
    }
#endif
#ifdef HE36_SCAN_DIAGNOSTICS
    const uint32_t pass_delta = passes - s_seen_passes;
    s_diag_bank_passes += pass_delta;
    g_he36_scan_perf.dma_boundaries += pass_delta;
    const uint32_t boundary_flags = he36_adc_last_boundary_flags();
    if ((boundary_flags & (HE36_DMA_INTFR_HT1 | HE36_DMA_INTFR_TC1)) ==
        (HE36_DMA_INTFR_HT1 | HE36_DMA_INTFR_TC1)) {
        g_he36_scan_perf.both_dma_flags++;
    }
#endif
    s_seen_passes = passes;
    s_pass_at = now;

#if !defined(HE36_FAST_SCAN) && !defined(HE36_ADC_TIMER_TRIGGERED)
    if (s_flush != 0) {
        /* The pass that just ended still mixed both banks; keep discarding
         * until the settle window has passed as well. */
        uint32_t settle_limit = s_settle_us;
#ifdef HE36_FAST_SCAN
        /* Account for polling after the DMA boundary instead of assuming
         * that the next pass began at the time we observed completion. */
        settle_limit += he36_adc_pass_age_us();
#endif
        const uint32_t elapsed = now - s_select_at;
        if (elapsed < scan_time(settle_limit)) {
            return 0;
        }
        s_flush = 0;
#ifdef HE36_FOUNDATION_APP
        /* If service was late by another whole ADC pass, its latest
         * completed snapshot was already taken after the settle window. */
        if (elapsed < scan_time(settle_limit + 18u)) {
            return 0;
        }
#else
        return 0;
#endif
    }
#endif

    const unsigned completed_bank = s_bank;
#if defined(HE36_ADC_TIMER_TRIGGERED)
    (void)completed_bank;

    uint16_t samples[HE36_COLUMN_COUNT];
    for (unsigned i = 0; i < HE36_COLUMN_COUNT; ++i) {
        samples[i] = timer_samples[i];
    }
#elif defined(HE36_FAST_SCAN)
    uint16_t samples[HE36_COLUMN_COUNT];
#if defined(HE36_ADC_SETTLED_SCAN) || defined(HE36_RGB_EFFECTS)
    int copy_result = he36_adc_copy_settled_pass(
        samples, s_select_at, scan_time(s_settle_us));
    if (copy_result <= 0) {
#ifdef HE36_SCAN_DIAGNOSTICS
        if (copy_result == 0) {
            g_he36_scan_perf.rejected_unsettled++;
        } else {
            g_he36_scan_perf.rejected_snapshot++;
        }
#endif
        const uint32_t retry_passes = (copy_result == -1)
            ? he36_adc_passes() : s_seen_passes;
        if (!he36_sensor_snapshot_retry_allowed(copy_result, retry_passes,
                                                s_seen_passes)) {
#ifdef HE36_ADC_TIMER_TRIGGERED
            /* No bank was published; produce a fresh sample for this bank. */
            he36_adc_failure_set_context(s_bank, g_he36_scan.banks);
            if (he36_adc_trigger_next() != 0) {
                g_he36_scan.errors++;
                g_he36_scan.stage = HE36_STAGE_ADC_FAILED;
                s_running = 0;
                he36_adc_stop();
                return -1;
            }
#endif
            return 0;
        }
#ifdef HE36_SCAN_DIAGNOSTICS
        const uint32_t retry_flags = he36_adc_last_boundary_flags();
        const uint32_t retry_delta = retry_passes - s_seen_passes;
#endif
        /* Account a newly observed boundary through the ADC ack path. */
        s_seen_passes = retry_passes;
        s_pass_at = scan_now();
#ifdef HE36_SCAN_DIAGNOSTICS
        s_diag_bank_passes += retry_delta;
        g_he36_scan_perf.dma_boundaries += retry_delta;
        if ((retry_flags & (HE36_DMA_INTFR_HT1 | HE36_DMA_INTFR_TC1)) ==
            (HE36_DMA_INTFR_HT1 | HE36_DMA_INTFR_TC1)) {
            g_he36_scan_perf.both_dma_flags++;
        }
#endif
        copy_result = he36_adc_copy_settled_pass(
            samples, s_select_at, scan_time(s_settle_us));
        if (copy_result <= 0) {
#ifdef HE36_ADC_TIMER_TRIGGERED
            /* The one-shot was consumed. Select the same bank, then retry. */
            bank_select(s_bank);
            s_select_at = scan_now();
            he36_adc_failure_set_context(s_bank, g_he36_scan.banks);
            if (he36_adc_timer_rearm() != 0 || he36_adc_trigger_next() != 0) {
                g_he36_scan.errors++;
                g_he36_scan.stage = HE36_STAGE_ADC_FAILED;
                s_running = 0;
                he36_adc_stop();
                return -1;
            }
#endif
#ifdef HE36_SCAN_DIAGNOSTICS
            if (copy_result == 0) {
                g_he36_scan_perf.rejected_unsettled++;
            } else {
                g_he36_scan_perf.rejected_snapshot++;
            }
#endif
#ifdef HE36_ADC_TIMER_TRIGGERED
            /* A failed second snapshot already started a fresh same-bank pass. */
#endif
            return 0;
        }
    }
#else
    if (!he36_adc_copy_last_pass(samples)) {
        return 0;
    }
#endif
#endif /* HE36_FAST_SCAN: timer branch owns its completed snapshot */
    /* Switch immediately after taking a coherent snapshot. Processing the
     * completed bank can now overlap settling of the next bank. */
#ifdef HE36_SCAN_DIAGNOSTICS
    record_accepted_bank(completed_bank, scan_now(), s_select_at);
#endif
#if defined(HE36_ADC_TIMER_TRIGGERED) || defined(HE36_FAST_SCAN)
    const unsigned next_bank = (s_bank + 1u == HE36_BANK_COUNT)
        ? 0u : s_bank + 1u;
#endif
#ifdef HE36_ADC_TIMER_TRIGGERED
    if (timer_next_bank(next_bank, g_he36_scan.banks + 1u) != 0) {
        g_he36_scan.errors++;
        g_he36_scan.stage = HE36_STAGE_ADC_FAILED;
        s_running = 0;
        he36_adc_stop();
        return -1;
    }
    publish_bank(completed_bank, samples);
#elif defined(HE36_FAST_SCAN)
    bank_switch(s_bank, next_bank);
    s_select_at = scan_now();
    publish_bank(completed_bank, samples);
#else
    publish_bank(completed_bank, s_dma);
#endif
    s_bank++;
    if (s_bank >= HE36_BANK_COUNT) {
        s_bank = 0u;
        finish_matrix();
    }

#if !defined(HE36_FAST_SCAN) && !defined(HE36_ADC_TIMER_TRIGGERED)
    bank_switch(completed_bank, s_bank);
    s_select_at = scan_now();
    s_flush = 1;
#endif
    return 1;
}

#endif /* foreground-polled backends */

int he36_sensor_poll(void)
{
#if defined(HE36_ADC_DMA_IRQ_SCAN) || (defined(HE36_SCAN_DIAGNOSTICS) && HE36_SCAN_POLL_PROFILING)
    const uint32_t now = scan_now();
#endif
#if defined(HE36_SCAN_DIAGNOSTICS) && HE36_SCAN_POLL_PROFILING
    g_he36_scan_perf.polls++;
    if (s_diag_have_poll) {
        const uint32_t gap = now - s_diag_last_poll_at;
#if HE36_DETAILED_PERF_TIMING
        he36_scan_timing_add(&g_he36_scan_timings.service_interval, gap);
#endif
        if (gap > g_he36_scan_perf.max_poll_gap_ticks) {
            g_he36_scan_perf.max_poll_gap_ticks = gap;
        }
    }
    s_diag_last_poll_at = now;
    s_diag_have_poll = 1;
#endif
#ifdef HE36_ADC_DMA_IRQ_SCAN
    return sensor_poll(now);
#else
    return sensor_poll();
#endif
}

uint16_t he36_sensor_value(uint16_t key)
{
    return (key < HE36_KEY_COUNT) ? g_he36_scan.filtered[key] : 0u;
}

int he36_sensor_processing_available(void)
{
#ifdef HE36_SENSOR_RAW_ONLY
    return 0;
#else
    return 1;
#endif
}

uint8_t he36_sensor_active_sample_code(void) { return s_active_sample_code; }
uint16_t he36_sensor_active_settle_us(void) { return s_active_settle_us; }

uint8_t he36_sensor_last_bank(void) { return s_last_bank; }
#ifdef HE36_PER_KEY_CALIBRATION
uint32_t he36_sensor_last_generation(void) { return s_consumer_generation; }
#endif

void he36_sensor_rezero(void)
{
#ifndef HE36_SENSOR_RAW_ONLY
    for (unsigned i = 0; i < HE36_KEY_COUNT; i++) {
        g_he36_scan.baseline[i] = g_he36_scan.filtered[i];
    }
    s_baseline_valid = 1;
#endif
}

int he36_sensor_baseline_valid(void)
{
#ifdef HE36_SENSOR_RAW_ONLY
    return 0;
#else
    return s_baseline_valid;
#endif
}
