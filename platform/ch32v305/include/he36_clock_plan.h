/*
 * HE36 Reloaded - pure clock planning logic.
 *
 * Kept free of hardware access so it can be exercised by host unit tests.
 * The PLL multiplier encoding is the CH32V305/307 ("D8C") extended table,
 * whose codes are not linear: 18x is 0, then 3x..14x follow 1..12, 6.5x is 13,
 * 15x is 14 and 16x is 15 (WCH SDK ch32v30x.h, RCC_PLLMULL*_EXTEN).
 */
#ifndef HE36_CLOCK_PLAN_H
#define HE36_CLOCK_PLAN_H

#include <stdint.h>

#define HE36_CLOCK_SRC_HSI 0u
#define HE36_CLOCK_SRC_HSE 1u

#define HE36_APB1_MAX_HZ 72000000u
#define HE36_SYSCLK_MAX_HZ 144000000u

typedef struct {
    uint32_t source_hz;     /* PLL reference clock, after the /2 tap      */
    uint32_t sysclk_hz;     /* resulting SYSCLK                           */
    uint32_t mult_x10;      /* PLL multiplier in tenths (180 = 18x)        */
    uint32_t mult_code;     /* value for RCC->CFGR0[21:18]                 */
    uint32_t ahb_div;       /* 1..512                                      */
    uint32_t apb1_div;      /* 1,2,4,8,16                                  */
    uint32_t apb2_div;      /* 1,2,4,8,16                                  */
} he36_clock_plan_t;

typedef enum {
    HE36_CLOCK_PLAN_OK = 0,
    HE36_CLOCK_PLAN_ERR_RANGE = -1,
    HE36_CLOCK_PLAN_ERR_MULT = -2
} he36_clock_plan_status_t;

/* Computes a plan for target_hz from a PLL reference of source_hz.
 * Returns HE36_CLOCK_PLAN_OK and fills *plan on success. */
int he36_clock_plan_make(uint32_t source_hz, uint32_t target_hz, he36_clock_plan_t *plan);

/* Maps a multiplier in tenths onto the D8C PLL code. Returns 0 on success. */
int he36_clock_plan_mult_code(uint32_t mult_x10, uint32_t *code);

#endif /* HE36_CLOCK_PLAN_H */
