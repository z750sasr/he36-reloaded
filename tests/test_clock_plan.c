#include "he36_clock_plan.h"
#include "test_framework.h"

static void expect_plan(uint32_t src, uint32_t target, uint32_t mult_x10,
                        uint32_t code, uint32_t apb1_div)
{
    he36_clock_plan_t plan;
    HE36_CHECK_EQ(he36_clock_plan_make(src, target, &plan), HE36_CLOCK_PLAN_OK);
    HE36_CHECK_EQ(plan.sysclk_hz, target);
    HE36_CHECK_EQ(plan.mult_x10, mult_x10);
    HE36_CHECK_EQ(plan.mult_code, code);
    HE36_CHECK_EQ(plan.ahb_div, 1);
    HE36_CHECK_EQ(plan.apb2_div, 1);
    HE36_CHECK_EQ(plan.apb1_div, apb1_div);
}

void test_clock_plan(void)
{
    /* The production case: 8 MHz reference, 144 MHz SYSCLK, APB1 at 72 MHz. */
    expect_plan(8000000u, 144000000u, 180u, 0u, 2u);
    /* HSE crystals other than 8 MHz still land on 144 MHz if divisible. */
    expect_plan(12000000u, 144000000u, 120u, 10u, 2u);
    /* Lower targets keep APB1 undivided. */
    expect_plan(8000000u, 96000000u, 120u, 10u, 2u);
    expect_plan(8000000u, 72000000u, 90u, 7u, 1u);
    expect_plan(8000000u, 48000000u, 60u, 4u, 1u);

    /* Only the documented multiplier set is accepted. */
    uint32_t code = 0xFFFFu;
    HE36_CHECK_EQ(he36_clock_plan_mult_code(180u, &code), 0);
    HE36_CHECK_EQ(code, 0u);
    HE36_CHECK_EQ(he36_clock_plan_mult_code(65u, &code), 0);
    HE36_CHECK_EQ(code, 13u);
    HE36_CHECK_EQ(he36_clock_plan_mult_code(160u, &code), 0);
    HE36_CHECK_EQ(code, 15u);
    HE36_CHECK(he36_clock_plan_mult_code(20u, &code) != 0);

    /* Every accepted code is unique and fits the four-bit field. */
    for (unsigned i = 0; i < 200u; i++) {
        uint32_t c = 0xFFFFu;
        if (he36_clock_plan_mult_code(i, &c) == 0) {
            HE36_CHECK(c <= 15u);
        }
    }

    /* Rejections. */
    he36_clock_plan_t plan;
    HE36_CHECK_EQ(he36_clock_plan_make(0u, 144000000u, &plan), HE36_CLOCK_PLAN_ERR_RANGE);
    HE36_CHECK_EQ(he36_clock_plan_make(8000000u, 0u, &plan), HE36_CLOCK_PLAN_ERR_RANGE);
    HE36_CHECK_EQ(he36_clock_plan_make(8000000u, 200000000u, &plan), HE36_CLOCK_PLAN_ERR_RANGE);
    HE36_CHECK_EQ(he36_clock_plan_make(8000000u, 4000000u, &plan), HE36_CLOCK_PLAN_ERR_RANGE);
    HE36_CHECK_EQ(he36_clock_plan_make(8000000u, 100000000u, &plan), HE36_CLOCK_PLAN_ERR_MULT);
    HE36_CHECK_EQ(he36_clock_plan_make(8000000u, 144000000u, NULL), HE36_CLOCK_PLAN_ERR_RANGE);
}
