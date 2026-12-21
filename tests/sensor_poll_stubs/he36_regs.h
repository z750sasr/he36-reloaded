#ifndef HE36_TEST_REGS_H
#define HE36_TEST_REGS_H

#include <stdint.h>

typedef struct {
    volatile uint32_t CFGLR;
    volatile uint32_t CFGHR;
    volatile uint32_t INDR;
    volatile uint32_t OUTDR;
    volatile uint32_t BSHR;
    volatile uint32_t BCR;
    volatile uint32_t LCKR;
} he36_gpio_regs_t;

#define HE36_GPIOA (&g_test_gpio[0])
#define HE36_GPIOB (&g_test_gpio[1])
#define HE36_GPIOC (&g_test_gpio[2])
#define HE36_GPIOD (&g_test_gpio[3])
extern he36_gpio_regs_t g_test_gpio[4];

#define HE36_GPIO_OUT_PP_50 3u
#define HE36_DMA_INTFR_HT1 (1u << 2)
#define HE36_DMA_INTFR_TC1 (1u << 1)
#define HE36_DMA_INTFR_GIF1 (1u << 0)
#define HE36_DMA_INTFR_TE1 (1u << 3)

static inline void he36_gpio_clock(he36_gpio_regs_t *port) { (void)port; }
static inline void he36_gpio_config(he36_gpio_regs_t *port, unsigned pin, uint32_t cfg)
{ (void)port; (void)pin; (void)cfg; }
#ifdef HE36_ADC_EARLY_BANK_SELECT
void he36_gpio_write(he36_gpio_regs_t *port, uint32_t mask, uint32_t value);
#else
static inline void he36_gpio_write(he36_gpio_regs_t *port, uint32_t mask, uint32_t value)
{ (void)port; (void)mask; (void)value; }
#endif

#endif
