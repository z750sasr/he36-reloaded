/*
 * HE36 Reloaded - clock plan calculation (no hardware access).
 */
#include "he36_clock_plan.h"

typedef struct {
    uint32_t mult_x10;
    uint32_t code;
} he36_mult_entry_t;

/* D8C extended multiplier table. Codes come from RCC_PLLMULL*_EXTEN. */
static const he36_mult_entry_t k_mult_table[] = {
    { 180u, 0u },  /* 18x  (code 0)  */
    { 30u,  1u },  /* 3x             */
    { 40u,  2u },  /* 4x             */
    { 50u,  3u },  /* 5x             */
    { 60u,  4u },  /* 6x             */
    { 70u,  5u },  /* 7x             */
    { 80u,  6u },  /* 8x             */
    { 90u,  7u },  /* 9x             */
    { 100u, 8u },  /* 10x            */
    { 110u, 9u },  /* 11x            */
    { 120u, 10u }, /* 12x            */
    { 130u, 11u }, /* 13x            */
    { 140u, 12u }, /* 14x            */
    { 65u,  13u }, /* 6.5x           */
    { 150u, 14u }, /* 15x            */
    { 160u, 15u }, /* 16x            */
};

int he36_clock_plan_mult_code(uint32_t mult_x10, uint32_t *code)
{
    for (uint32_t i = 0; i < (uint32_t)(sizeof(k_mult_table) / sizeof(k_mult_table[0])); i++) {
        if (k_mult_table[i].mult_x10 == mult_x10) {
            *code = k_mult_table[i].code;
            return 0;
        }
    }
    return -1;
}

static uint32_t bus_div(uint32_t hz, uint32_t max_hz)
{
    uint32_t div = 1u;
    while (div < 16u && (hz / div) > max_hz) {
        div *= 2u;
    }
    return div;
}

int he36_clock_plan_make(uint32_t source_hz, uint32_t target_hz, he36_clock_plan_t *plan)
{
    if (plan == 0 || source_hz == 0u || target_hz == 0u) {
        return HE36_CLOCK_PLAN_ERR_RANGE;
    }
    if (target_hz > HE36_SYSCLK_MAX_HZ || target_hz < source_hz) {
        return HE36_CLOCK_PLAN_ERR_RANGE;
    }
    if (target_hz % source_hz != 0u) {
        return HE36_CLOCK_PLAN_ERR_MULT;
    }

    uint32_t mult = target_hz / source_hz;
    uint32_t code = 0u;
    if (he36_clock_plan_mult_code(mult * 10u, &code) != 0) {
        return HE36_CLOCK_PLAN_ERR_MULT;
    }

    plan->source_hz = source_hz;
    plan->sysclk_hz = target_hz;
    plan->mult_x10 = mult * 10u;
    plan->mult_code = code;
    plan->ahb_div = 1u;
    plan->apb1_div = bus_div(target_hz, HE36_APB1_MAX_HZ);
    plan->apb2_div = 1u;
    return HE36_CLOCK_PLAN_OK;
}
