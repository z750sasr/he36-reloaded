/* Exercise the real conversions with a local SysTick register block. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>

#include "he36_regs.h"

static he36_systick_regs_t s_regs;
#undef HE36_SYSTICK
#define HE36_SYSTICK (&s_regs)
#include "../platform/ch32v305/tick.c"

uint32_t SystemCoreClock = 144000000u;

static void check_timestamp(uint64_t ticks)
{
    s_regs.CNT_L = (uint32_t)ticks;
    s_regs.CNT_H = (uint32_t)(ticks >> 32);
    assert(he36_ticks() == ticks);
    assert(he36_micros() == ticks / s_ticks_per_us);
    assert(he36_micros32() == (uint32_t)(ticks / s_ticks_per_us));
    assert(he36_millis() == (uint32_t)(ticks / s_ticks_per_ms));
}

int main(void)
{
    const uint64_t wrap = UINT64_C(1) << 32;
    static const uint32_t clocks[] = {0u, 8000000u, 48000000u, 96000000u, 144000000u};
    uint64_t random = 1u;
    for (unsigned clock = 0u; clock < sizeof(clocks) / sizeof(clocks[0]); ++clock) {
        SystemCoreClock = clocks[clock];
        he36_tick_init();
        assert(s_regs.CTLR == HE36_SYSTICK_CTLR_STE);
        assert(he36_ticks() == 0u);
        const uint64_t wraps[] = {wrap, wrap * s_ticks_per_us, wrap * s_ticks_per_ms};
        for (unsigned i = 0u; i < sizeof(wraps) / sizeof(wraps[0]); ++i) {
            check_timestamp(wraps[i] - 1u);
            check_timestamp(wraps[i]);
            check_timestamp(wraps[i] + 1u);
        }
        check_timestamp(UINT64_MAX);
        for (unsigned i = 0u; i < 5000u; ++i) {
            random = random * UINT64_C(6364136223846793005) + 1u;
            check_timestamp(random);
        }
    }

    static const uint32_t divisors[] = {1u, 18u, 18000u, 65535u, 65536u, 65537u, UINT32_MAX};
    for (unsigned d = 0u; d < sizeof(divisors) / sizeof(divisors[0]); ++d) {
        for (unsigned i = 0u; i < 5000u; ++i) {
            random = random * UINT64_C(6364136223846793005) + 1u;
            assert(div_u64_low32(random, divisors[d]) == (uint32_t)(random / divisors[d]));
        }
    }
    puts("SysTick arithmetic and rollover tests passed");
    return 0;
}
