/*
 * HE36 Reloaded - monotonic time base.
 *
 * The QingKe V4F system tick is a free-running 64-bit up-counter at
 * 0xE000F000. CTLR.STCLK (bit 2) selects the prescaler: on this die STCLK=0
 * gives HCLK/8 and STCLK=1 gives HCLK. Measuring both settings on the board
 * (2026) showed rates of exactly HCLK/8 and HCLK, so the /8 setting is used:
 * 18 MHz at SYSCLK 144 MHz, which keeps 64-bit tick arithmetic in range for
 * very long delays and needs no reload interrupt.
 */
#include "he36_regs.h"
#include "he36_platform.h"

static uint32_t s_ticks_per_us = 18u;
static uint32_t s_ticks_per_ms = 18000u;

uint64_t he36_ticks(void)
{
    uint32_t hi1;
    uint32_t lo;
    uint32_t hi2;

    do {
        hi1 = HE36_SYSTICK->CNT_H;
        lo = HE36_SYSTICK->CNT_L;
        hi2 = HE36_SYSTICK->CNT_H;
    } while (hi1 != hi2);

    return ((uint64_t)hi2 << 32) | (uint64_t)lo;
}

void he36_tick_init(void)
{
    s_ticks_per_us = SystemCoreClock / 8000000u;
    if (s_ticks_per_us == 0u) {
        s_ticks_per_us = 1u;
    }
    s_ticks_per_ms = SystemCoreClock / 8000u;
    if (s_ticks_per_ms == 0u) {
        s_ticks_per_ms = 1u;
    }

    HE36_SYSTICK->CTLR = 0u; /* stopped, prescaler = HCLK/8 */
    HE36_SYSTICK->CNT_L = 0u;
    HE36_SYSTICK->CNT_H = 0u;
    HE36_SYSTICK->CTLR = HE36_SYSTICK_CTLR_STE; /* STCLK=0: HCLK/8 */
}

/* Divide the low word in base 2^16 after reducing the high word.
 * Clock setup supplies a nonzero divisor; divisors above 2^16 use the
 * full-width path so appending a chunk cannot overflow. */
static inline uint32_t div_u64_low32(uint64_t ticks, uint32_t divisor)
{
    const uint32_t hi = (uint32_t)(ticks >> 32);
    const uint32_t lo = (uint32_t)ticks;

    if (hi == 0u)
        return lo / divisor;
    if (divisor > 65536u)
        return (uint32_t)(ticks / divisor);

    uint32_t remainder = hi % divisor;
    uint32_t value = (remainder << 16) | (lo >> 16);
    const uint32_t quotient_hi = value / divisor;

    remainder = value - quotient_hi * divisor;
    value = (remainder << 16) | (lo & 0xFFFFu);
    return (quotient_hi << 16) | (value / divisor);
}

uint64_t he36_micros(void) { return he36_ticks() / (uint64_t)s_ticks_per_us; }
uint32_t he36_micros32(void) { return div_u64_low32(he36_ticks(), s_ticks_per_us); }
uint32_t he36_millis(void) { return div_u64_low32(he36_ticks(), s_ticks_per_ms); }
uint32_t he36_tick_hz(void) { return s_ticks_per_us * 1000000u; }

static he36_pump_fn s_pump;

void he36_pump_set(he36_pump_fn fn)
{
    s_pump = fn;
}

void he36_pump(void)
{
    if (s_pump != 0) {
        s_pump();
    }
}

void he36_delay_us(uint32_t us)
{
    uint64_t target = he36_ticks() + (uint64_t)us * (uint64_t)s_ticks_per_us;
    /*
     * The wait is bounded on iteration count as well as on the tick counter. If
     * the counter ever stops (wrong prescaler, disabled tick, a debugger that
     * froze the core time base), a delay must still return: a stuck delay in the
     * sensor scan would look like a dead keyboard with no evidence at all.
     * 40 iterations per requested microsecond is ~30x the real loop rate.
     */
    uint32_t spins = us * 40u + 1000u;
    /* ~64 loop iterations is a few microseconds: frequent enough for a USB
     * control transfer, rare enough not to dominate a sub-millisecond wait. */
    uint32_t pump_after = 64u;

    while (he36_ticks() < target) {
        if (--pump_after == 0u) {
            pump_after = 64u;
            he36_pump();
        }
        if (spins-- == 0u) {
            break;
        }
    }
}

void he36_delay_ms(uint32_t ms)
{
    while (ms-- != 0u) {
        he36_delay_us(1000u);
    }
}
