/*
 * HE36 Reloaded - independent watchdog (IWDG).
 *
 * Every register, base address and key value below is copied from the WCH
 * SDK that ships with this tree:
 *
 *   deps ch32v307 EVT/EXAM/SRC/Peripheral/inc/ch32v30x.h
 *       IWDG_TypeDef (CTLR, PSCR, RLDR, STATR), IWDG_BASE = APB1 + 0x3000,
 *       RSTSCKR flag bits (IWDGRSTF 0x20000000, RMVF 0x01000000).
 *   .../inc/ch32v30x_iwdg.h
 *       0x5555 write access, 0xAAAA reload, 0xCCCC enable, prescaler codes.
 *   EVT/EXAM/IWDG/IWDG/User/main.c
 *       IWDG_Feed_Init(IWDG_Prescaler_32, 4000) is documented there as a
 *       3.2 s timeout, which is the only vendor statement about the LSI rate
 *       in this tree: 32 * 4000 / 3.2 s = 40 kHz nominal.
 *
 * The LSI is an uncalibrated RC oscillator and has not been measured on this
 * board, so every timeout here is nominal. Nothing correct may depend on the
 * exact number; it is a stall detector, not a clock.
 */
#ifndef HE36_IWDG_H
#define HE36_IWDG_H

#include <stdint.h>

#define HE36_IWDG_LSI_HZ 40000u

/* RCC_RSTSCKR bits, copied from the same header. */
#define HE36_RSTF_PIN 0x04000000u
#define HE36_RSTF_POR 0x08000000u
#define HE36_RSTF_SFT 0x10000000u
#define HE36_RSTF_IWDG 0x20000000u

/* Arm the watchdog with the shortest reachable timeout at or above
 * timeout_ms. Returns 0 when armed, -1 when the request is out of range or a
 * prescaler/reload write did not take effect. Once armed it cannot be stopped
 * except by a chip reset; he36_iwdg_feed() must then be called forever. */
int he36_iwdg_start(uint32_t timeout_ms);

/* Reload the counter. Safe to call before he36_iwdg_start(). */
void he36_iwdg_feed(void);

/* RCC_RSTSCKR as it read when he36_iwdg_reset_flags() was last called: the
 * reset causes of this boot (HE36_RSTF_*). */
uint32_t he36_iwdg_reset_flags(void);

/* Clear the sticky reset flags (RCC_RMVF), including the watchdog one, so the
 * next boot can tell its own cause apart. */
void he36_iwdg_clear_reset_flags(void);

/* The timeout actually programmed, in nominal milliseconds (0 before start). */
uint32_t he36_iwdg_timeout_ms(void);

#endif