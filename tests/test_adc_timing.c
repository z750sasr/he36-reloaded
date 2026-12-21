#include <stdint.h>

#include "he36_adc_timing.h"
#include "test_framework.h"

void test_adc_timing(void)
{
    he36_adc_timer_plan_t plan;

    HE36_CHECK_EQ(he36_adc_timer_plan_make(1u, 12u, 12000000u,
                                            144000000u, &plan), 0);
    /* CCR4 includes the settle interval and guard, without ADC conversion time. */
    HE36_CHECK_EQ(plan.trigger_hz, 29411u);
    HE36_CHECK_EQ(plan.delay_ticks, 2016u);
    HE36_CHECK_EQ(plan.prescaler, 0u);
    HE36_CHECK_EQ(plan.autoreload, 2017u);
    HE36_CHECK_EQ(plan.compare, 2016u);

    /* A 5 -> 8 us minimum adds 432 TIM4 ticks on top of the same guard.
     * These are ideal sequence ceilings, excluding IRQ and rearm overhead. */
    HE36_CHECK_EQ(he36_adc_timer_plan_make(1u, 5u, 12000000u,
                                           144000000u, &plan), 0);
    HE36_CHECK_EQ(plan.delay_ticks, 1008u);
    HE36_CHECK_EQ(plan.trigger_hz, 37037u);
    HE36_CHECK_EQ(he36_adc_timer_plan_make(1u, 8u, 12000000u,
                                           144000000u, &plan), 0);
    HE36_CHECK_EQ(plan.prescaler, 0u);
    HE36_CHECK_EQ(plan.compare, 1440u);
    HE36_CHECK_EQ(plan.autoreload, 1441u);
    HE36_CHECK_EQ(plan.trigger_hz, 33333u);

    /* Switching early must never trade the 2 us guard for throughput.
     * Cover every supported setting, including the prescaler transition. */
    for (unsigned settle = 1; settle <= 500u; ++settle) {
        for (unsigned sample = 0; sample < 8u; ++sample) {
            HE36_CHECK_EQ(he36_adc_timer_plan_make(sample, settle, 12000000u,
                                                   144000000u, &plan), 0);
            const uint32_t divider = (uint32_t)plan.prescaler + 1u;
            const uint32_t minimum = (settle + 2u) * 144u;
            HE36_CHECK_EQ(plan.compare * divider, plan.delay_ticks);
            HE36_CHECK(plan.delay_ticks >= minimum && plan.delay_ticks < minimum + divider);
            HE36_CHECK(plan.compare < plan.autoreload);
        }
    }

    /* Long sample time dominates the target interval; do not claim 24 kHz. */
    HE36_CHECK_EQ(he36_adc_timer_plan_make(7u, 12u, 12000000u,
                                            144000000u, &plan), 0);
    HE36_CHECK(plan.trigger_hz < HE36_ADC_TIMER_TARGET_HZ);
    HE36_CHECK(plan.trigger_hz > 0u);

    /* Very long timer periods require a representable prescaler and ARR. */
    HE36_CHECK_EQ(he36_adc_timer_plan_make(1u, 500u, 12000000u,
                                            144000000u, &plan), 0);
    HE36_CHECK(plan.prescaler > 0u);
    HE36_CHECK(plan.delay_ticks >= 502u * 144u);
    HE36_CHECK(plan.compare < plan.autoreload);
    HE36_CHECK(plan.delay_ticks ==
               ((uint32_t)plan.prescaler + 1u) * plan.compare);

    HE36_CHECK(he36_adc_timer_plan_make(8u, 12u, 12000000u,
                                         144000000u, &plan) != 0);
    HE36_CHECK(he36_adc_timer_plan_make(1u, 0u, 12000000u,
                                         144000000u, &plan) != 0);
    HE36_CHECK(he36_adc_timer_plan_make(1u, 501u, 12000000u,
                                         144000000u, &plan) != 0);
    HE36_CHECK(he36_adc_timer_plan_make(1u, 12u, 0u,
                                         144000000u, &plan) != 0);
    HE36_CHECK(he36_adc_timer_plan_make(1u, 12u, 12000000u,
                                         0u, &plan) != 0);
    HE36_CHECK(he36_adc_timer_plan_make(1u, 12u, 12000000u,
                                         144000000u, 0) != 0);
}
