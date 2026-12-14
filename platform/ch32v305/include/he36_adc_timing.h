/*
 * HE36 Reloaded - pure planner for the experimental ADC/TIM4 backend.
 *
 * TIM4 PWM2/OC4REF is planned to fire one compare event after each ADC DMA
 * boundary. The requested settle time is a lower bound on the inter-trigger delay; conversion
 * time is budgeted separately. 24 kHz is only an upper target for ADC sequences,
 * not a throughput guarantee for complete scans or the application loop.
 */
#ifndef HE36_ADC_TIMING_H
#define HE36_ADC_TIMING_H

#include <stdint.h>

#define HE36_ADC_TIMER_TARGET_HZ 24000u
#define HE36_ADC_TIMER_GUARD_US 2u
#define HE36_ADC_TIMER_MAX_SETTLE_US 500u

typedef struct {
    uint16_t prescaler;
    uint16_t autoreload;
    uint16_t compare;
    uint32_t delay_ticks;
    uint32_t trigger_hz;
} he36_adc_timer_plan_t;

static inline int he36_adc_timer_plan_make(uint8_t sample_code,
                                            uint16_t settle_us,
                                            uint32_t adc_hz,
                                            uint32_t timer_hz,
                                            he36_adc_timer_plan_t *plan)
{
    static const uint16_t rank_cycles[8] = {
        14u, 20u, 26u, 41u, 54u, 68u, 84u, 252u
    };
    if (sample_code > 7u || settle_us == 0u ||
        settle_us > HE36_ADC_TIMER_MAX_SETTLE_US ||
        adc_hz == 0u || timer_hz == 0u || plan == 0) {
        return -1;
    }

    const uint64_t sequence_cycles = (uint64_t)rank_cycles[sample_code] * 12u;
    const uint64_t conversion_ticks =
        (sequence_cycles * timer_hz + adc_hz - 1u) / adc_hz;
    const uint64_t settle_ticks =
        ((uint64_t)(settle_us + HE36_ADC_TIMER_GUARD_US) * timer_hz +
         999999u) / 1000000u;



    const uint64_t delay_ticks = settle_ticks;

    /* A PWM2 compare needs at least two timer counts for a rising edge. */
    if (delay_ticks < 2u || delay_ticks > UINT32_MAX) {
        return -1;
    }
    /*
     * PWM2 changes OC4REF on the compare count. Keep ARR beyond CCR4 so the
     * compare event occurs before the update event; PSC+1 scales the compare
     * delay. Both registers are 16-bit.
     */
    uint64_t prescaler_div = (delay_ticks + 65533u) / 65534u;
    if (prescaler_div == 0u) {
        prescaler_div = 1u;
    }
    uint64_t compare_count =
        (delay_ticks + prescaler_div - 1u) / prescaler_div;
    uint64_t arr_count = compare_count + 2u;
    if (prescaler_div > 65536u || compare_count < 2u ||
        arr_count > 65536u) {
        return -1;
    }
    const uint64_t actual_delay = prescaler_div * compare_count;
    if (actual_delay > UINT32_MAX) {
        return -1;
    }
    plan->prescaler = (uint16_t)(prescaler_div - 1u);
    plan->autoreload = (uint16_t)(arr_count - 1u);
    plan->compare = (uint16_t)compare_count;
    plan->delay_ticks = (uint32_t)actual_delay;
    const uint64_t actual_period = conversion_ticks + actual_delay;
    plan->trigger_hz = (uint32_t)(timer_hz / actual_period);
    return 0;
}

#endif /* HE36_ADC_TIMING_H */
