/*
 * HE36 Reloaded - independent watchdog.
 *
 * Why this exists: the core can be left running garbage or stalled by a
 * supply dip that never reaches the power-on reset threshold, and then it
 * stays dead for as long as power is present. Nothing in the stuck core can
 * recover it; a watchdog that is already armed can. See docs/DECISIONS.md
 * D-040.
 */
#include "he36_iwdg.h"

#include "he36_regs.h"

/* WCH SDK: IWDG_BASE = APB1PERIPH_BASE (0x40000000) + 0x3000, four 32-bit
 * registers in this order. */
#define HE36_IWDG_BASE 0x40003000u
#define IWDG_CTLR  (*(volatile uint32_t *)(HE36_IWDG_BASE + 0x00u))
#define IWDG_PSCR  (*(volatile uint32_t *)(HE36_IWDG_BASE + 0x04u))
#define IWDG_RLDR  (*(volatile uint32_t *)(HE36_IWDG_BASE + 0x08u))
#define IWDG_STATR (*(volatile uint32_t *)(HE36_IWDG_BASE + 0x0Cu))

#define IWDG_KEY_UNLOCK 0x5555u
#define IWDG_KEY_FEED   0xAAAAu
#define IWDG_KEY_START  0xCCCCu

#define IWDG_STATR_PVU 0x0001u
#define IWDG_STATR_RVU 0x0002u

#define IWDG_RL_MAX 0x0FFFu

#define RCC_RMVF 0x01000000u
/* RCC_RSTSCKR, the same register that carries the reset flags. */
#define RCC_LSION (1u << 0)
#define RCC_LSIRDY (1u << 1)

static const uint32_t k_presc[7] = { 4u, 8u, 16u, 32u, 64u, 128u, 256u };

static int      s_armed;
static uint32_t s_timeout_ms;
static uint32_t s_reset_flags;

/* The prescaler and reload writes are latched asynchronously; the status bits
 * say when they have taken effect. Bounded, because a watchdog init that
 * spins forever is the same bug it is meant to catch. */
static int wait_clear(uint32_t mask)
{
    uint32_t spins = 100000u;

    while (spins-- != 0u) {
        if ((IWDG_STATR & mask) == 0u) {
            return 0;
        }
    }
    return -1;
}

/*
 * Bring the LSI up. Measured on this board: without this the prescaler and
 * reload writes never take effect (PVU stays set), he36_iwdg_start() returned
 * -1 and the shipping image logged "watchdog did not arm" - the protection of
 * D-040 existed in the source and not on the chip. The RM's IWDG clock is the
 * LSI, and the LSI is a normal RCC oscillator that software has to switch on;
 * nothing in the IWDG gate starts it.
 */
static int lsi_ready(void)
{
    uint32_t spins = 400000u;

    if ((HE36_RCC->RSTSCKR & RCC_LSIRDY) != 0u) {
        return 0;
    }

    HE36_RCC->RSTSCKR |= RCC_LSION;

    while (spins-- != 0u) {
        if ((HE36_RCC->RSTSCKR & RCC_LSIRDY) != 0u) {
            return 0;
        }
    }

    return -1;
}

int he36_iwdg_start(uint32_t timeout_ms)
{
    uint32_t code;
    uint32_t reload = 0u;

    if (timeout_ms == 0u) {
        return -1;
    }

    if (lsi_ready() != 0) {
        return -1;
    }

    /* Smallest prescaler whose reload still fits 12 bits, so the timeout is
     * as close to the request as the divider allows. */
    for (code = 0u; code < 7u; code++) {
        uint32_t const ticks = (uint32_t)(((uint64_t)timeout_ms * HE36_IWDG_LSI_HZ) /
                                          (1000u * k_presc[code]));

        if (ticks >= 1u && ticks <= IWDG_RL_MAX) {
            reload = ticks;
            break;
        }
    }
    if (reload == 0u) {
        return -1;
    }

    IWDG_CTLR = IWDG_KEY_UNLOCK;
    IWDG_PSCR = code;
    if (wait_clear(IWDG_STATR_PVU) != 0) {
        return -1;
    }
    IWDG_RLDR = reload;
    if (wait_clear(IWDG_STATR_RVU) != 0) {
        return -1;
    }

    IWDG_CTLR = IWDG_KEY_FEED;
    IWDG_CTLR = IWDG_KEY_START;

    s_armed = 1;
    s_timeout_ms = (k_presc[code] * reload * 1000u) / HE36_IWDG_LSI_HZ;
    return 0;
}

void he36_iwdg_feed(void)
{
    if (s_armed != 0) {
        IWDG_CTLR = IWDG_KEY_FEED;
    }
}

uint32_t he36_iwdg_reset_flags(void)
{
    s_reset_flags = HE36_RCC->RSTSCKR;
    return s_reset_flags;
}

void he36_iwdg_clear_reset_flags(void)
{
    HE36_RCC->RSTSCKR |= RCC_RMVF;
}

uint32_t he36_iwdg_timeout_ms(void)
{
    return s_timeout_ms;
}