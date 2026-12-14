/*
 * HE36 Reloaded - system clock bring-up (CH32V305, 144 MHz).
 *
 * Two ways to reach 144 MHz are supported:
 *
 *   HSE  : external crystal/resonator on OSC_IN/OSC_OUT, 8 MHz typical,
 *          PLL source = HSE, multiplier 18.
 *   HSI  : internal 8 MHz RC oscillator. The CH32V305 PLL can use it with the
 *          EXTEN "pre-divider bypass" bit set (EXTEN_CTR bit 4), which feeds
 *          8 MHz into the PLL instead of the usual HSI/2, so the same 18x
 *          multiplier applies.
 *
 * The board's crystal population is unverified (docs/HARDWARE.md), so the
 * firmware always tries HSE first and falls back to HSI. Every wait loop is
 * bounded: a missing crystal can therefore never wedge the boot.
 */
#include "he36_regs.h"
#include "he36_platform.h"
#include "he36_clock_plan.h"

uint32_t SystemCoreClock = 8000000u;

/*
 * HE36_CLOCK_USE_HSE is off by default: the crystal is present (operator
 * observation) but its frequency has not been read from the part, and a wrong
 * multiplier runs the core too fast. Until HE36_CLOCK_HSE_HZ is confirmed, the
 * PLL runs from HSI and the crystal is only probed, so the image is safe on any
 * board.
 */
#ifndef HE36_CLOCK_USE_HSE
#define HE36_CLOCK_USE_HSE 0
#endif
#ifndef HE36_CLOCK_HSE_HZ
#define HE36_CLOCK_HSE_HZ 8000000u
#endif

static const uint32_t k_hsi_hz = 8000000u;
static const uint32_t k_hse_hz = HE36_CLOCK_HSE_HZ;
static const uint32_t k_wait_spins = 200000u;
/*
 * Crystal start-up is milliseconds, not microseconds, and the loop rate
 * depends on the clock the previous owner left behind: the same count is
 * ~25 ms at 144 MHz and ~1 s at 8 MHz HSI (the normal cold-start rate). A
 * missing crystal therefore delays the boot by about a second, once.
 */
static const uint32_t k_hse_start_spins = 1500000u;

static he36_clock_info_t s_clock = {
    8000000u, 8000000u, 80u, HE36_CLOCK_SRC_HSI, 0u, 0u, { 0u }, 0u, 0u
};

const he36_clock_info_t *he36_clock_info(void) { return &s_clock; }
uint32_t he36_clock_hz(void) { return s_clock.sysclk_hz; }

static int wait_flag(volatile uint32_t *reg, uint32_t mask, uint32_t spins)
{
    while (spins-- != 0u) {
        if ((*reg & mask) != 0u) {
            return 0;
        }
    }
    return -1;
}

static int wait_field(volatile uint32_t *reg, uint32_t mask, uint32_t value, uint32_t spins)
{
    while (spins-- != 0u) {
        if ((*reg & mask) == value) {
            return 0;
        }
    }
    return -1;
}

static uint32_t presc_code(uint32_t div)
{
    switch (div) {
    case 1u:  return 0u;
    case 2u:  return 4u;
    case 4u:  return 5u;
    case 8u:  return 6u;
    case 16u: return 7u;
    default:  return 0u;
    }
}

/*
 * Give up on the PLL and report HSI. This is a truthful slow state: the
 * firmware keeps running diagnostics, and the mailbox says so, instead of
 * claiming a frequency the hardware did not accept.
 */
static int clock_degrade(void)
{
    s_clock.degraded = 1u;
    s_clock.pll_mult_x10 = 0u;
    s_clock.sysclk_hz = k_hsi_hz;
    s_clock.ctlr = HE36_RCC->CTLR;
    s_clock.cfgr0 = HE36_RCC->CFGR0;
    SystemCoreClock = k_hsi_hz;
    return -1;
}

static void clock_program_pll(const he36_clock_plan_t *plan)
{
    uint32_t cfgr = HE36_RCC->CFGR0;

    cfgr &= ~(HE36_RCC_CFGR0_HPRE_MASK | HE36_RCC_CFGR0_PPRE1_MASK |
              HE36_RCC_CFGR0_PPRE2_MASK | HE36_RCC_CFGR0_PLLSRC |
              HE36_RCC_CFGR0_PLLXTPRE | HE36_RCC_CFGR0_PLLMULL_MASK);

    cfgr |= (presc_code(plan->ahb_div) << 4);
    cfgr |= (presc_code(plan->apb1_div) << 8);
#if defined(HE36_RGB_EFFECTS) || \
    (defined(HE36_FAST_SCAN) && defined(HE36_FOUNDATION_APP))
    /* APB2 / 2 keeps the ADC input clock within the intended 12 MHz setup. */
    cfgr |= HE36_RCC_CFGR0_PPRE2_DIV2;
#else
    cfgr |= (presc_code(plan->apb2_div) << 11);
#endif
    cfgr |= (plan->mult_code << 18);

    /* PLL reference selection is decided by the caller through s_clock.source. */
    if (s_clock.source == HE36_CLOCK_SRC_HSE) {
        cfgr |= HE36_RCC_CFGR0_PLLSRC; /* HSE, no /2 */
    }
    HE36_RCC->CFGR0 = cfgr;
}

int he36_clock_boot(uint32_t target_hz)
{
    he36_clock_plan_t plan;
    uint32_t want;
    uint32_t attempt;
    int use_hse = 0;

    /* Internal oscillator is always available and is the fallback. */
    HE36_RCC->CTLR |= HE36_RCC_CTLR_HSION;
    (void)wait_flag(&HE36_RCC->CTLR, HE36_RCC_CTLR_HSIRDY, k_wait_spins);

    /* Route an undivided HSI into the PLL (no effect on the HSE path). */
    HE36_EXTEN->EXTEN_CTR |= HE36_EXTEN_PLL_HSI_PRE;

    /*
     * Probe for a crystal. HSEBYP is cleared first: with the bypass set, HSEON
     * only enables the clock input path and the oscillator driver stays off,
     * so the crystal never starts and HSERDY never sets. The bit can be left
     * behind by an earlier clock owner (the OE image, the ROM loader, or a
     * warm restart after a debugger reset that does not reset the RCC).
     */
    HE36_RCC->CTLR &= ~HE36_RCC_CTLR_HSEBYP;
    HE36_RCC->CTLR |= HE36_RCC_CTLR_HSEON;
    if (wait_flag(&HE36_RCC->CTLR, HE36_RCC_CTLR_HSERDY, k_hse_start_spins) == 0) {
        s_clock.hse_present = 1u;
        if (HE36_CLOCK_USE_HSE) {
            use_hse = 1;
        }
    }

    s_clock.source = use_hse ? HE36_CLOCK_SRC_HSE : HE36_CLOCK_SRC_HSI;
    s_clock.pll_ref_hz = use_hse ? k_hse_hz : k_hsi_hz;

    if (he36_clock_plan_make(s_clock.pll_ref_hz, target_hz, &plan) != 0) {
        return clock_degrade();
    }

    /*
     * The PLL has to be stopped *and reported stopped* before CFGR0 is
     * reprogrammed. While PLLON is still set the hardware drops the PLL fields
     * of the write, which silently keeps the previous multiplier in force;
     * measured on this board: a warm restart left the 15x of the previous owner
     * in place while the firmware believed it had programmed 18x.
     */
    HE36_RCC->CTLR &= ~HE36_RCC_CTLR_PLLON;
    if (wait_field(&HE36_RCC->CTLR, HE36_RCC_CTLR_PLLRDY, 0u, k_wait_spins) != 0) {
        return clock_degrade();
    }

    want = ((s_clock.source == HE36_CLOCK_SRC_HSE) ? HE36_RCC_CFGR0_PLLSRC : 0u) |
           ((uint32_t)plan.mult_code << 18);

    clock_program_pll(&plan);
    for (attempt = 0u; attempt < 3u; attempt++) {
        if ((HE36_RCC->CFGR0 &
             (HE36_RCC_CFGR0_PLLSRC | HE36_RCC_CFGR0_PLLMULL_MASK)) == want) {
            break;
        }
        clock_program_pll(&plan);
    }
    if ((HE36_RCC->CFGR0 &
         (HE36_RCC_CFGR0_PLLSRC | HE36_RCC_CFGR0_PLLMULL_MASK)) != want) {
        /* The multiplier did not latch: do not start a PLL of unknown rate. */
        return clock_degrade();
    }

    HE36_RCC->CTLR |= HE36_RCC_CTLR_PLLON;

    if (wait_flag(&HE36_RCC->CTLR, HE36_RCC_CTLR_PLLRDY, k_wait_spins) != 0) {
        /* PLL never locked: stay on HSI so the board still runs diagnostics. */
        HE36_RCC->CTLR &= ~HE36_RCC_CTLR_PLLON;
        return clock_degrade();
    }

    HE36_RCC->CFGR0 = (HE36_RCC->CFGR0 & ~HE36_RCC_CFGR0_SW_MASK) |
                      HE36_RCC_CFGR0_SW_PLL;
    if (wait_field(&HE36_RCC->CFGR0, HE36_RCC_CFGR0_SWS_MASK,
                   HE36_RCC_CFGR0_SWS_PLL, k_wait_spins) != 0) {
        return clock_degrade();
    }

    s_clock.pll_mult_x10 = plan.mult_x10;
    s_clock.sysclk_hz = plan.sysclk_hz;
    s_clock.degraded = 0u;
    s_clock.ctlr = HE36_RCC->CTLR;
    s_clock.cfgr0 = HE36_RCC->CFGR0;
    SystemCoreClock = plan.sysclk_hz;
    return 0;
}

void SystemInit(void) { (void)he36_clock_boot(HE36_SYSCLK_HZ); }
