#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "he36_sensor.h"
#include "he36_adc.h"
#include "he36_platform.h"
#include "he36_regs.h"
#include "test_framework.h"
#ifdef HE36_ADC_DMA_IRQ_SCAN
#include "he36_bank_queue.h"
#include "he36_scan_telemetry.h"
#endif

he36_gpio_regs_t g_test_gpio[4];
static uint32_t s_fake_time;
#ifdef HE36_ADC_DMA_IRQ_SCAN
static int s_irq_enabled;
#endif
static uint32_t s_passes;
static uint32_t s_flags;
static uint32_t s_last_flags;
static unsigned s_trigger_next_calls;
static unsigned s_timer_collect_calls;
static unsigned s_timer_rearm_calls;
static int s_timer_results[8];
static unsigned s_timer_result_count;
static unsigned s_timer_result_index;
static unsigned s_adc_start_calls;
static uint16_t s_adc_settle_us;
static int s_adc_start_result;
static int s_copy_results[4];
static unsigned s_copy_count;
static unsigned s_copy_index;
static uint16_t s_copy_value;
static uint32_t s_flags_after_copy[4];
static int s_trigger_result;
static int s_rearm_result;
static he36_adc_failure_reason_t s_last_failure_reason;

#ifdef HE36_ADC_EARLY_BANK_SELECT
/* Exercise real scanner GPIO writes with a simulated active-low switch. A
 * rejected completion must leave the old bank selected until fault shutdown. */
enum dma_phase { STOPPED, ARMED, VALIDATED, COPIED, REARMED };
static enum dma_phase s_phase;
static unsigned s_selected, s_finished, s_activations, s_completed_copies;
static uint32_t s_selection_time;
static int s_copy_fault;

void he36_gpio_write(he36_gpio_regs_t *port, uint32_t mask, uint32_t value)
{
    unsigned bank = port == HE36_GPIOC && mask == (1u << 13) ? 0u :
                    port == HE36_GPIOC && mask == (1u << 14) ? 1u :
                    port == HE36_GPIOB && mask == (1u << 10) ? 2u : HE36_BANK_COUNT;
    HE36_CHECK(bank < HE36_BANK_COUNT);
    if (value) {
        HE36_CHECK_EQ(value, mask);
        if (bank == s_selected) {
            HE36_CHECK(s_phase == STOPPED || s_phase == VALIDATED);
            s_selected = HE36_BANK_COUNT;
        }
    } else {
        HE36_CHECK_EQ(s_selected, HE36_BANK_COUNT); /* break-before-make */
        HE36_CHECK(s_phase == STOPPED || s_phase == VALIDATED);
        HE36_CHECK_EQ(bank, s_phase == STOPPED ? 0u : (s_finished + 1u) % HE36_BANK_COUNT);
        s_selected = bank;
        s_selection_time = s_fake_time;
        ++s_activations;
    }
}
#endif

uint64_t he36_micros(void) { return s_fake_time; }
void he36_delay_us(uint32_t microseconds) { s_fake_time += microseconds; }
uint32_t he36_clock_hz(void) { return 144000000u; }

int he36_adc_init(const uint8_t *channels, unsigned count,
                  volatile uint16_t *buffer, uint8_t sample_code,
                  uint16_t settle_us)
{
    (void)channels; (void)count; (void)buffer; (void)sample_code;
    s_adc_settle_us = settle_us;
    return 0;
}
int he36_adc_start(void)
{
    s_adc_start_calls++;
#ifdef HE36_ADC_DMA_IRQ_SCAN
    s_passes = 0u;
#endif
    return s_adc_start_result;
}
uint32_t he36_adc_passes(void)
{
    s_last_flags = s_flags;
    if (s_flags & HE36_DMA_INTFR_HT1) s_passes++;
    if (s_flags & HE36_DMA_INTFR_TC1) s_passes++;
    s_flags = 0u;
    return s_passes;
}
uint32_t he36_adc_last_boundary_flags(void) { return s_last_flags; }
void he36_adc_failure_set_context(uint32_t current_bank, uint32_t completed_banks)
{ (void)current_bank; (void)completed_banks; }
void he36_adc_failure_report(he36_adc_failure_reason_t reason)
{ s_last_failure_reason = reason; }
#ifdef HE36_ADC_TIMER_TRIGGERED
uint32_t he36_adc_timer_armed_at(void) { return s_fake_time; }
int he36_adc_trigger_next(void)
{
#ifdef HE36_ADC_DMA_IRQ_SCAN
    HE36_CHECK_EQ(s_irq_enabled, 1);
#endif
#ifdef HE36_ADC_EARLY_BANK_SELECT
    HE36_CHECK(s_phase == STOPPED || s_phase == REARMED);
    HE36_CHECK(s_selected < HE36_BANK_COUNT);
    if (s_phase == REARMED)
        HE36_CHECK_EQ(s_fake_time - s_selection_time, 3u); /* copy + rearm */
    s_phase = ARMED;
#endif
    s_trigger_next_calls++;
    return s_trigger_result;
}
#ifdef HE36_ADC_EARLY_BANK_SELECT
int he36_adc_timer_finish(void)
{
    HE36_CHECK_EQ(s_phase, ARMED);
    HE36_CHECK(s_selected < HE36_BANK_COUNT);
    ++s_timer_collect_calls;
    if (s_timer_result_index >= s_timer_result_count) return 0;
    const int result = s_timer_results[s_timer_result_index++];
    if (result == 1) {
        s_finished = s_selected;
        s_phase = VALIDATED;
    }
    return result;
}

int he36_adc_timer_copy_completed(uint16_t *destination)
{
    HE36_CHECK_EQ(s_phase, VALIDATED);
    HE36_CHECK_EQ(s_selected, (s_finished + 1u) % HE36_BANK_COUNT);
    if (s_copy_fault) return -1;
    for (unsigned i = 0; i < HE36_COLUMN_COUNT; i++)
        destination[i] = (uint16_t)(s_copy_value + i);
    s_fake_time += 2u;
    ++s_completed_copies;
    ++s_passes;
    s_phase = COPIED;
    return 1;
}
#else
int he36_adc_timer_collect(uint16_t *destination)
{
    s_timer_collect_calls++;
    if (s_timer_result_index >= s_timer_result_count) return 0;
    const int result = s_timer_results[s_timer_result_index++];
    if (result > 0) {
        for (unsigned i = 0; i < HE36_COLUMN_COUNT; i++) {
            destination[i] = (uint16_t)(s_copy_value + i);
        }
        s_passes++;
    }
    return result;
}
#endif
int he36_adc_timer_rearm(void)
{
#ifdef HE36_ADC_EARLY_BANK_SELECT
    HE36_CHECK_EQ(s_phase, COPIED);
    HE36_CHECK_EQ(s_selected, (s_finished + 1u) % HE36_BANK_COUNT);
    s_phase = REARMED;
    ++s_fake_time;
#endif
    s_timer_rearm_calls++;
    return s_rearm_result;
}
#endif
int he36_adc_copy_settled_pass(uint16_t *destination, uint32_t selected_at,
                               uint32_t settle)
{
    (void)selected_at; (void)settle;
    if (s_copy_index >= s_copy_count) return -99;
    int result = s_copy_results[s_copy_index++];
    if (result == -1) {
        s_flags |= s_flags_after_copy[s_copy_index - 1u];
    }
    if (result > 0) {
        for (unsigned i = 0; i < HE36_COLUMN_COUNT; i++) {
            destination[i] = (uint16_t)(s_copy_value + i);
        }
    }
    return result;
}
#ifdef HE36_ADC_DMA_IRQ_SCAN
void he36_adc_dma_irq_enable(void) { s_irq_enabled = 1; }
void he36_adc_dma_irq_disable(void) { s_irq_enabled = 0; }
void he36_adc_stop(void)
{
    he36_adc_dma_irq_disable();
#ifdef HE36_ADC_EARLY_BANK_SELECT
    s_phase = STOPPED;
#endif
}
int he36_adc_dma_irq_start(void)
{
    he36_adc_dma_irq_enable();
    return he36_adc_trigger_next();
}
#else
void he36_adc_stop(void) {}
#endif
int he36_adc_running(void) { return 1; }
uint32_t he36_adc_errors_live(void) { return 0u; }
uint32_t he36_adc_clock_hz(void) { return 12000000u; }
uint32_t he36_adc_errors(void) { return 0u; }
uint16_t he36_adc_calibration(void) { return 0u; }
int he36_adc_channel_pin(uint8_t channel, char *port, uint8_t *pin)
{ (void)channel; (void)port; (void)pin; return 1; }

static void setup_settle(uint16_t requested_us)
{
    memset(g_test_gpio, 0, sizeof(g_test_gpio));
    s_fake_time = 0u;
#ifdef HE36_ADC_EARLY_BANK_SELECT
    s_phase = STOPPED;
    s_selected = HE36_BANK_COUNT;
    s_activations = s_completed_copies = 0;
    s_copy_fault = 0;
#endif
    s_passes = 0u;
    s_flags = 0u;
    s_last_flags = 0u;
    s_trigger_next_calls = 0u;
    s_timer_collect_calls = 0u;
    s_timer_rearm_calls = 0u;
    memset(s_timer_results, 0, sizeof(s_timer_results));
    s_timer_result_count = 0u;
    s_timer_result_index = 0u;
    s_adc_start_calls = 0u;
    s_adc_start_result = 0;
    s_copy_count = 0u;
    s_copy_index = 0u;
    s_copy_value = 1234u;
    memset(s_flags_after_copy, 0, sizeof(s_flags_after_copy));
    s_trigger_result = 0;
    s_rearm_result = 0;
    s_last_failure_reason = HE36_ADC_FAIL_NONE;
    s_adc_settle_us = 0u;
    HE36_CHECK_EQ(he36_sensor_init(1u, requested_us), 0);
}

static void setup(void)
{
    setup_settle(5u);
}

#ifndef HE36_ADC_TIMER_TRIGGERED
static void set_copy_results(int first, int second)
{
    s_copy_results[0] = first;
    s_copy_results[1] = second;
    s_copy_count = 2u;
    s_copy_index = 0u;
}
#endif

#ifdef HE36_ADC_TIMER_TRIGGERED
static void set_timer_results(const int *results, unsigned count)
{
    memcpy(s_timer_results, results, count * sizeof(results[0]));
    s_timer_result_count = count;
    s_timer_result_index = 0u;
}
#endif

static void test_all_36_raw_publication(void)
{
    setup();

    /* Three generations, each with a distinct bank/rank sentinel. */
    for (unsigned bank = 0; bank < HE36_BANK_COUNT; ++bank) {
        const uint16_t base = (uint16_t)(1000u + bank * 100u);
#ifndef HE36_ADC_DMA_IRQ_SCAN
        s_passes = bank + 1u;
#endif
        s_copy_value = base;
#ifdef HE36_ADC_TIMER_TRIGGERED
        const int complete[] = { 1 };
        set_timer_results(complete, 1u);
#ifdef HE36_ADC_DMA_IRQ_SCAN
        he36_sensor_dma_irq();
#endif
#else
        set_copy_results(1, 0);
#endif
        HE36_CHECK_EQ(he36_sensor_poll(), 1);
        HE36_CHECK_EQ(he36_sensor_last_bank(), bank);

        for (unsigned slot = 0; slot < HE36_COLUMN_COUNT; ++slot) {
            const unsigned key = bank * HE36_COLUMN_COUNT + slot;
            HE36_CHECK_EQ(g_he36_scan.raw[key], base + slot);
        }
    }

    /* The two reported keys stay at their canonical physical slots. */
    HE36_CHECK_EQ(he36_key_index(2u, 4u), 28u); /* Space */
    HE36_CHECK_EQ(he36_key_index(2u, 10u), 34u); /* F5 */
    HE36_CHECK_EQ(g_he36_scan.raw[28], 1204u);
    HE36_CHECK_EQ(g_he36_scan.raw[34], 1210u);
}

#ifdef HE36_ADC_DMA_IRQ_SCAN
static void irq_sample(int result, uint16_t first_sample)
{
    HE36_CHECK_EQ(s_irq_enabled, 1);
    set_timer_results(&result, 1u);
    s_copy_value = first_sample;
    he36_sensor_dma_irq();
}

static void test_effective_settle(void)
{
    const uint16_t requests[] = { 1u, 5u, 7u, 8u, 9u, 12u, 500u };
    for (unsigned i = 0; i < sizeof(requests) / sizeof(requests[0]); ++i) {
        uint16_t expected = requests[i];
#ifdef HE36_ADC_LONG_SETTLE
        if (expected < 8u) expected = 8u;
#endif
        setup_settle(requests[i]);
        HE36_CHECK_EQ(s_adc_settle_us, expected);
        HE36_CHECK_EQ(he36_sensor_active_settle_us(), expected);
        HE36_CHECK_EQ(he36_sensor_active_sample_code(), 1u);

        he36_sensor_pause();
        HE36_CHECK_EQ(s_irq_enabled, 0);
        he36_sensor_resume();
        HE36_CHECK_EQ(s_adc_start_calls, 2u);
        HE36_CHECK_EQ(he36_sensor_active_settle_us(), expected);
        irq_sample(-1, 3900u);
        HE36_CHECK_EQ(he36_sensor_poll(), 0);
        HE36_CHECK_EQ(s_adc_start_calls, 3u);
        HE36_CHECK_EQ(s_adc_settle_us, expected);
        HE36_CHECK_EQ(he36_sensor_active_settle_us(), expected);
        irq_sample(1, 2300u);
        HE36_CHECK_EQ(he36_sensor_poll(), 1);
        HE36_CHECK_EQ(he36_sensor_last_bank(), 0u);
        HE36_CHECK_EQ(g_he36_scan.raw[0], 2300u);
    }

    /* Reject invalid saved values before applying any experimental floor. */
    setup();
    HE36_CHECK_EQ(he36_sensor_init(1u, 0u), -1);
    HE36_CHECK_EQ(he36_sensor_init(1u, 501u), -1);
    HE36_CHECK_EQ(he36_sensor_init(8u, 5u), -1);
    HE36_CHECK_EQ(s_adc_start_calls, 1u);
}
#endif

#ifdef HE36_ADC_EARLY_BANK_SELECT
static void test_early_switch_faults(void)
{
    /* The fake copy and rearm cross wrap while the next bank settles. */
    setup();
    s_fake_time = UINT32_MAX - 1u;
    irq_sample(1, 3000u);
    HE36_CHECK_EQ(s_fake_time, 1u);
    HE36_CHECK_EQ(s_selected, 1u);
    HE36_CHECK_EQ(s_completed_copies, 1u);
    HE36_CHECK_EQ(he36_sensor_poll(), 1);
    HE36_CHECK_EQ(g_he36_scan.raw[11], 3011u);
    s_fake_time = 27u;
    irq_sample(1, 3100u);
    /* Bank 1 was selected at UINT32_MAX - 1. Its copy finishes at 29,
     * before the 1 us simulated rearm. Measure the original bank's age. */
    HE36_CHECK_EQ(g_he36_scan_perf.max_bank_ticks, 31u);
#if HE36_DETAILED_PERF_TIMING
    HE36_CHECK_EQ(g_he36_scan_timings.select_to_arm.count, 2u);
    HE36_CHECK_EQ(g_he36_scan_timings.select_to_arm.max, 3u);
    HE36_CHECK_EQ(g_he36_scan_timings.rearm.max, 1u);
    HE36_CHECK_EQ(g_he36_scan_timings.bank_interval.max, 29u);
#endif
    HE36_CHECK_EQ(he36_sensor_poll(), 1);
    HE36_CHECK_EQ(g_he36_scan.raw[12], 3100u);

    for (unsigned failure = 0; failure < 4u; ++failure) {
        setup();
        s_copy_fault = failure == 1u;
        s_rearm_result = failure == 2u ? -1 : 0;
        s_trigger_result = failure == 3u ? -1 : 0;
        irq_sample(failure == 0u ? -1 : 1, 3700u);
        HE36_CHECK_EQ(s_activations, failure == 0u ? 1u : 2u);
        HE36_CHECK_EQ(s_completed_copies, failure < 2u ? 0u : 1u);
        HE36_CHECK_EQ(s_timer_rearm_calls, failure < 2u ? 0u : 1u);
        HE36_CHECK_EQ(s_trigger_next_calls, failure == 3u ? 2u : 1u);
        HE36_CHECK_EQ(s_selected, HE36_BANK_COUNT);
        HE36_CHECK_EQ(s_irq_enabled, 0);
        HE36_CHECK_EQ(g_he36_scan_counters.published_banks, 0u);
        s_copy_fault = s_rearm_result = s_trigger_result = 0;
        HE36_CHECK_EQ(he36_sensor_poll(), 0);
        HE36_CHECK_EQ(g_he36_scan_counters.restarts, 1u);
        HE36_CHECK_EQ(s_selected, 0u);
        irq_sample(1, 1300u);
        HE36_CHECK_EQ(he36_sensor_poll(), 1);
        HE36_CHECK_EQ(g_he36_scan.raw[0], 1300u);
        HE36_CHECK_EQ(g_he36_scan.seq, 0u);
    }
}
#endif

void test_sensor_poll(void)
{
#ifdef HE36_ADC_DMA_IRQ_SCAN
    test_effective_settle();
#endif
#ifdef HE36_ADC_EARLY_BANK_SELECT
    test_early_switch_faults();
#endif
    test_all_36_raw_publication();
#ifdef HE36_ADC_DMA_IRQ_SCAN
    HE36_CHECK_EQ(g_he36_scan.seq, 1u);
    HE36_CHECK_EQ(g_he36_scan_counters.acquired_matrices, 1u);

    setup();
    irq_sample(0, 1111u);
    HE36_CHECK_EQ(s_irq_enabled, 0);
    HE36_CHECK_EQ(he36_sensor_poll(), 0);
    HE36_CHECK_EQ(s_timer_rearm_calls, 0u);
    HE36_CHECK_EQ(g_he36_scan.banks, 0u);
    HE36_CHECK_EQ(g_he36_scan_counters.restarts, 1u);
    HE36_CHECK_EQ(s_irq_enabled, 1);

    setup();
    for (unsigned i = 0; i < HE36_BANK_QUEUE_CAPACITY + 2u; ++i) {
        irq_sample(1, (uint16_t)(1000u + i * 100u));
    }
    HE36_CHECK_EQ(g_he36_scan_counters.valid_banks, 10u);
    HE36_CHECK_EQ(g_he36_scan_counters.queue_overflows, 2u);
    HE36_CHECK_EQ(g_he36_scan_counters.published_banks, 8u);
    HE36_CHECK_EQ(g_he36_scan_counters.queue_high_water, 8u);
    for (unsigned i = 0; i < HE36_BANK_QUEUE_CAPACITY; ++i) {
        HE36_CHECK_EQ(he36_sensor_poll(), 1);
        HE36_CHECK_EQ(he36_sensor_last_bank(), i % HE36_BANK_COUNT);
        HE36_CHECK_EQ(g_he36_scan.raw[(i % HE36_BANK_COUNT) * HE36_COLUMN_COUNT],
                       1000u + i * 100u);
    }
    HE36_CHECK_EQ(g_he36_scan.seq, 2u);
    irq_sample(1, 2100u); /* bank 1, after a generation gap */
    irq_sample(1, 2200u); /* bank 2 must not complete the old matrix */
    HE36_CHECK_EQ(he36_sensor_poll(), 0);
    HE36_CHECK_EQ(he36_sensor_poll(), 0);
    HE36_CHECK_EQ(g_he36_scan_counters.consumer_resync_drops, 2u);
    HE36_CHECK_EQ(g_he36_scan.seq, 2u);
    for (unsigned i = 0; i < HE36_BANK_COUNT; ++i) {
        irq_sample(1, (uint16_t)(3000u + i * 100u));
        HE36_CHECK_EQ(he36_sensor_poll(), 1);
    }
    HE36_CHECK_EQ(g_he36_scan.seq, 3u);
    HE36_CHECK_EQ(g_he36_scan_counters.acquired_matrices, 5u);

    setup();
    irq_sample(1, 1700u);
    irq_sample(-1, 3900u);
    HE36_CHECK_EQ(s_irq_enabled, 0);
    HE36_CHECK_EQ(he36_sensor_poll(), 0);
    HE36_CHECK_EQ(g_he36_scan.errors, 1u);
    HE36_CHECK_EQ(g_he36_scan_counters.restarts, 1u);
    HE36_CHECK_EQ(g_he36_scan_counters.dropped_banks, 1u);
    HE36_CHECK_EQ(g_he36_scan.banks, 0u);
    irq_sample(1, 1800u);
    HE36_CHECK_EQ(he36_sensor_poll(), 1);
    HE36_CHECK_EQ(g_he36_scan.raw[0], 1800u);
    HE36_CHECK_EQ(g_he36_scan.seq, 0u);

    irq_sample(1, 1900u);
    he36_sensor_pause();
    HE36_CHECK_EQ(s_irq_enabled, 0);
    HE36_CHECK_EQ(he36_sensor_poll(), 0);
    HE36_CHECK_EQ(g_he36_scan_counters.settings_pauses, 1u);
    he36_sensor_resume();
    irq_sample(1, 2000u);
    HE36_CHECK_EQ(he36_sensor_poll(), 1);
    HE36_CHECK_EQ(g_he36_scan.raw[0], 2000u);
    HE36_CHECK_EQ(g_he36_scan.raw[HE36_COLUMN_COUNT], 0u);
    HE36_CHECK_EQ(g_he36_scan.seq, 0u);

    setup();
    for (unsigned i = 0; i < 3u; ++i) {
        s_fake_time += HE36_SENSOR_STALL_US + 1u;
        HE36_CHECK_EQ(he36_sensor_poll(), 0);
        HE36_CHECK_EQ(s_irq_enabled, 1);
    }
    s_fake_time += HE36_SENSOR_STALL_US + 1u;
    HE36_CHECK_EQ(he36_sensor_poll(), -1);
    HE36_CHECK_EQ(s_irq_enabled, 0);
    HE36_CHECK_EQ(g_he36_scan_counters.restarts, 3u);
    HE36_CHECK_EQ(g_he36_scan_counters.timeouts, 4u);
    HE36_CHECK_EQ(s_last_failure_reason, HE36_ADC_FAIL_SCANNER_STALL);
    HE36_CHECK_EQ(g_he36_scan.banks, 0u);
#else
#ifdef HE36_ADC_TIMER_TRIGGERED
    setup();
    const int pending_then_complete[] = { 0, 1 };
    set_timer_results(pending_then_complete, 2u);
    s_copy_value = 2100u;
    HE36_CHECK_EQ(he36_sensor_poll(), 0);
    HE36_CHECK_EQ(g_he36_scan.banks, 0u);
    HE36_CHECK_EQ(he36_sensor_poll(), 1);
    HE36_CHECK_EQ(g_he36_scan.banks, 1u);
    HE36_CHECK_EQ(g_he36_scan.raw[0], 2100u);
    HE36_CHECK_EQ(g_he36_scan.raw[11], 2111u);
    HE36_CHECK_EQ(s_timer_collect_calls, 2u);
    HE36_CHECK_EQ(s_timer_rearm_calls, 1u);
    HE36_CHECK_EQ(s_trigger_next_calls, 2u);

    setup();
    const int fault[] = { -1 };
    set_timer_results(fault, 1u);
    HE36_CHECK_EQ(he36_sensor_poll(), -1);
    HE36_CHECK_EQ(g_he36_scan.banks, 0u);
    HE36_CHECK_EQ(g_he36_scan.errors, 1u);
    HE36_CHECK_EQ(s_timer_rearm_calls, 0u);

    setup();
    s_trigger_result = -1;
    HE36_CHECK_EQ(he36_sensor_init(1u, 5u), -1);
    HE36_CHECK_EQ(g_he36_scan.stage, HE36_STAGE_ADC_FAILED);
    HE36_CHECK_EQ(s_trigger_next_calls, 2u); /* includes setup()'s initial trigger */

    setup();
    const int complete_for_rearm[] = { 1 };
    set_timer_results(complete_for_rearm, 1u);
    s_rearm_result = -1;
    HE36_CHECK_EQ(he36_sensor_poll(), -1);
    HE36_CHECK_EQ(g_he36_scan.stage, HE36_STAGE_ADC_FAILED);
    HE36_CHECK_EQ(s_timer_rearm_calls, 1u);
#endif

    setup();
    s_passes = 1u;
#ifdef HE36_ADC_TIMER_TRIGGERED
    const int complete_once[] = { 1 };
    set_timer_results(complete_once, 1u);
#else
    set_copy_results(1, 0);
#endif
    HE36_CHECK_EQ(he36_sensor_poll(), 1);
#ifndef HE36_ADC_TIMER_TRIGGERED
    HE36_CHECK_EQ(s_copy_index, 1u);
#endif
    HE36_CHECK_EQ(g_he36_scan.banks, 1u);
    HE36_CHECK_EQ(g_he36_scan.raw[0], s_copy_value);
#ifdef HE36_ADC_TIMER_TRIGGERED
    HE36_CHECK_EQ(s_trigger_next_calls, 2u);
    HE36_CHECK_EQ(s_timer_collect_calls, 1u);
    HE36_CHECK_EQ(s_timer_rearm_calls, 1u);
#endif

    setup();
    s_fake_time = 10006u;
#ifdef HE36_ADC_TIMER_TRIGGERED
    s_adc_start_result = -1;
    HE36_CHECK_EQ(he36_sensor_poll(), -1);
    HE36_CHECK_EQ(s_last_failure_reason, HE36_ADC_FAIL_SCANNER_STALL);
#else
    HE36_CHECK_EQ(he36_sensor_poll(), 0);
#endif
    HE36_CHECK_EQ(s_adc_start_calls, 2u);
#ifdef HE36_ADC_TIMER_TRIGGERED
    HE36_CHECK_EQ(s_trigger_next_calls, 1u);
#endif

    setup();
#ifdef HE36_ADC_TIMER_TRIGGERED
    const int pending[] = { 0 };
    set_timer_results(pending, 1u);
#else
    set_copy_results(0, 1);
#endif
    HE36_CHECK_EQ(he36_sensor_poll(), 0);
#ifdef HE36_ADC_TIMER_TRIGGERED
    HE36_CHECK_EQ(s_timer_collect_calls, 1u);
    HE36_CHECK_EQ(s_copy_index, 0u);
#else
    HE36_CHECK_EQ(s_copy_index, 0u);
#endif
    HE36_CHECK_EQ(g_he36_scan.banks, 0u);
#ifdef HE36_ADC_TIMER_TRIGGERED
    HE36_CHECK_EQ(s_trigger_next_calls, 1u);
#endif

#ifndef HE36_ADC_TIMER_TRIGGERED
    setup();
    s_flags = HE36_DMA_INTFR_HT1;
    set_copy_results(-1, 1);
    HE36_CHECK_EQ(he36_sensor_poll(), 0);
    HE36_CHECK_EQ(s_copy_index, 1u);
    HE36_CHECK_EQ(g_he36_scan.banks, 0u);
#ifdef HE36_SCAN_DIAGNOSTICS
    HE36_CHECK_EQ(g_he36_scan_perf.rejected_snapshot, 1u);
    HE36_CHECK_EQ(g_he36_scan_perf.dma_boundaries, 1u);
#endif

    setup();
    s_flags = HE36_DMA_INTFR_HT1;
    s_flags_after_copy[0] = HE36_DMA_INTFR_HT1;
    s_copy_results[0] = -1;
    s_copy_results[1] = 1;
    s_copy_count = 2u;
    HE36_CHECK_EQ(he36_sensor_poll(), 1);
    HE36_CHECK_EQ(s_copy_index, 2u);
    HE36_CHECK_EQ(g_he36_scan.banks, 1u);
    HE36_CHECK_EQ(g_he36_scan.raw[0], s_copy_value);
#ifdef HE36_SCAN_DIAGNOSTICS
    HE36_CHECK_EQ(g_he36_scan_perf.rejected_snapshot, 1u);
    HE36_CHECK_EQ(g_he36_scan_perf.accepted_banks, 1u);
    HE36_CHECK_EQ(g_he36_scan_perf.dma_boundaries, 2u);
    HE36_CHECK_EQ(g_he36_scan_perf.bank_2_pass, 1u);
#endif

    setup();
    s_flags = HE36_DMA_INTFR_HT1;
    s_flags_after_copy[0] = HE36_DMA_INTFR_HT1 | HE36_DMA_INTFR_TC1;
    s_copy_results[0] = -1;
    s_copy_results[1] = -1;
    s_copy_count = 2u;
    HE36_CHECK_EQ(he36_sensor_poll(), 0);
    HE36_CHECK_EQ(s_copy_index, 2u);
    HE36_CHECK_EQ(g_he36_scan.banks, 0u);
#ifdef HE36_SCAN_DIAGNOSTICS
    HE36_CHECK_EQ(g_he36_scan_perf.rejected_snapshot, 2u);
    HE36_CHECK_EQ(g_he36_scan_perf.dma_boundaries, 3u);
    HE36_CHECK_EQ(g_he36_scan_perf.both_dma_flags, 1u);
#endif

    setup();
    s_flags = HE36_DMA_INTFR_HT1;
    s_flags_after_copy[0] = HE36_DMA_INTFR_HT1;
    s_flags_after_copy[1] = HE36_DMA_INTFR_TC1;
    s_copy_results[0] = -1;
    s_copy_results[1] = -1;
    s_copy_count = 2u;
    HE36_CHECK_EQ(he36_sensor_poll(), 0);
    HE36_CHECK_EQ(s_copy_index, 2u);
    HE36_CHECK_EQ(g_he36_scan.banks, 0u);
#ifdef HE36_SCAN_DIAGNOSTICS
    HE36_CHECK_EQ(g_he36_scan_perf.rejected_snapshot, 2u);
    HE36_CHECK_EQ(g_he36_scan_perf.dma_boundaries, 2u);
#endif
#endif /* !HE36_ADC_TIMER_TRIGGERED: continuous-DMA retry cases */
#endif /* foreground-poll tests */
}
