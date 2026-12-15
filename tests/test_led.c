#include "test_framework.h"
#include "he36_led_strip.h"
#include "he36_regs.h"
#include <string.h>

static he36_tim_regs_t test_tim3;
static he36_dma_regs_t test_dma;
static he36_dma_channel_regs_t test_ch3, test_ch5;
static he36_gpio_regs_t test_gpioa, test_gpiob;
static he36_rcc_regs_t test_rcc;
static he36_afio_regs_t test_afio;
static he36_spi_regs_t test_spi1, test_spi2;
#undef HE36_TIM3
#undef HE36_DMA1
#undef HE36_DMA1_CH3
#undef HE36_DMA1_CH5
#undef HE36_GPIOA
#undef HE36_GPIOB
#undef HE36_RCC
#undef HE36_AFIO
#undef HE36_SPI1
#undef HE36_SPI2
#define HE36_TIM3 (&test_tim3)
#define HE36_DMA1 (&test_dma)
#define HE36_DMA1_CH3 (&test_ch3)
#define HE36_DMA1_CH5 (&test_ch5)
#define HE36_GPIOA (&test_gpioa)
#define HE36_GPIOB (&test_gpiob)
#define HE36_RCC (&test_rcc)
#define HE36_AFIO (&test_afio)
#define HE36_SPI1 (&test_spi1)
#define HE36_SPI2 (&test_spi2)
uint32_t SystemCoreClock = 144000000u;
static uint32_t test_us;
uint32_t he36_micros32(void);
uint32_t he36_micros32(void) { return test_us; }
#include "../bsp/he36/led_strip.c"

static uint8_t decode_pwm(const uint8_t *p, uint8_t one)
{
    uint8_t result = 0u;
    for (unsigned b = 0u; b < 8u; b++) {
        HE36_CHECK(p[b] == one || p[b] == HE36_LED_ZERO_TICKS);
        result = (uint8_t)((result << 1) | (p[b] == one));
    }
    return result;
}

static uint32_t decode_spi_byte(const uint8_t *p)
{
    uint32_t nibs = 0u;
    for (unsigned i = 0u; i < 8u; i++) {
        uint8_t hi = p[i / 2u];
        uint8_t n = (i & 1u) ? (hi & 0xFu) : (hi >> 4);
        HE36_CHECK(n == 8u || n == 14u);
        nibs = (nibs << 1) | (n == 14u);
    }
    return nibs;
}

void test_led(void)
{
    uint8_t out[24], spi[12];
    HE36_CHECK_EQ(he36_led_timer_hz(144000000u, 4u << 8, 0u), 144000000u);
    HE36_CHECK_EQ(he36_led_timer_hz(144000000u, 4u << 8, 1u), 144000000u);
    for (unsigned c = 0u; c < 8u; c++) {
        unsigned div = c < 4u ? 1u : 1u << (c - 3u);
        uint32_t want = 144000000u / div * (div == 1u ? 1u : 2u);
        HE36_CHECK_EQ(he36_led_timer_hz(144000000u, c << 8, 0u), want);
        HE36_CHECK_EQ(he36_led_timer_hz(144000000u, c << 11, 1u), want);
    }
    for (unsigned v = 0u; v < 256u; v++) {
        he36_led_encode_pixel(out, (he36_led_rgb_t){(uint8_t)v, 7u, 19u}, HE36_LED_GRB, HE36_LED_ONE_TICKS);
        HE36_CHECK_EQ(decode_pwm(out, HE36_LED_ONE_TICKS), 7u);
        HE36_CHECK_EQ(decode_pwm(out + 8, HE36_LED_ONE_TICKS), v > 32u ? 32u : v);
        HE36_CHECK_EQ(decode_pwm(out + 16, HE36_LED_ONE_TICKS), 19u);
        he36_led_encode_spi_pixel(spi, (he36_led_rgb_t){(uint8_t)v, 7u, 19u}, HE36_LED_GRB);
        HE36_CHECK_EQ(decode_spi_byte(spi), 7u);
        HE36_CHECK_EQ(decode_spi_byte(spi + 4), v > 32u ? 32u : v);
        HE36_CHECK_EQ(decode_spi_byte(spi + 8), 19u);
    }
    HE36_CHECK_EQ(HE36_LED_PERIOD_TICKS * 1000000u / 144u, 1250000u);
    HE36_CHECK_EQ(HE36_LED_ZERO_TICKS * 10000u / 144u, 3125u);
    HE36_CHECK_EQ(HE36_LED_ONE_TICKS * 10000u / 144u, 7986u);
    HE36_CHECK_EQ(HE36_LED_SPI_HZ, 2250000u);
    he36_led_rgb_t keys[36], bar[5];
    for (unsigned step = 0u; step < 83u; step++) {
        he36_led_diagnostic_frame(step, keys, bar);
        unsigned key_lit = 0u, bar_lit = 0u;
        for (unsigned i = 0u; i < 36u; i++) { key_lit += (keys[i].r | keys[i].g | keys[i].b) != 0u; }
        for (unsigned i = 0u; i < 5u; i++) { bar_lit += (bar[i].r | bar[i].g | bar[i].b) != 0u; }
        HE36_CHECK_EQ(key_lit, step < 3u || step >= 80u ? 36u : step < 39u || step >= 44u ? 1u : 0u);
        HE36_CHECK_EQ(bar_lit, step < 3u || step >= 80u ? 5u : step < 39u ? 0u : 1u);
    }

    test_rcc.CFGR0 = HE36_RCC_CFGR0_SWS_PLL | (4u << 8);
    he36_led_init();
    HE36_CHECK_EQ(s_ready, 1u);
    HE36_CHECK_EQ(offsetof(he36_afio_regs_t, PCFR1), 4u);
    HE36_CHECK_EQ(test_afio.PCFR1 & HE36_AFIO_TIM3_MASK, HE36_AFIO_TIM3_PARTIAL);
    HE36_CHECK_EQ(test_tim3.CCER, HE36_TIM_CC2E);
    HE36_CHECK_EQ((test_gpiob.CFGHR >> 28) & 0xFu, HE36_GPIO_AF_PP_50); /* PB15 SPI2 */
    HE36_CHECK_EQ((test_gpiob.CFGLR >> 20) & 0xFu, HE36_GPIO_AF_PP_50); /* PB5 TIM3 */
    HE36_CHECK_EQ(test_tim3.ATRLR, 179u);
    HE36_CHECK_EQ(test_tim3.PSC, 0u);
    HE36_CHECK_EQ(test_spi2.CTLR1 & 0x38u, HE36_SPI_CTLR1_BR_DIV32);
    test_us = 320u; /* initial bar reset-low interval */

    he36_led_set_power(1u);
    he36_led_fill((he36_led_rgb_t){16u, 0u, 0u});
    he36_led_show();
    for (unsigned i = 0u; i < 100u; i++) { he36_led_poll(); }
    HE36_CHECK_EQ(s_state[HE36_LED_KEYS].phase, LED_DMA);
    HE36_CHECK_EQ(s_state[HE36_LED_BAR].phase, LED_DMA);
    HE36_CHECK_EQ(test_ch5.PADDR, (uint32_t)(uintptr_t)&test_spi2.DATAR);
    HE36_CHECK_EQ(test_ch5.CNTR, HE36_LED_SPI_DMA_BYTES);
    HE36_CHECK_EQ(test_spi2.CTLR2, HE36_SPI_CTLR2_TXDMAEN);
    HE36_CHECK_EQ(test_ch5.CFGR & HE36_DMA_CFGR_DIR, HE36_DMA_CFGR_DIR);
    HE36_CHECK_EQ(test_ch5.CFGR & HE36_DMA_CFGR_PSIZE_HW, 0u); /* byte transfers */
    HE36_CHECK_EQ(test_ch5.CFGR & (3u << 12), HE36_DMA_CFGR_PL_LOW);
    HE36_CHECK_EQ(test_ch3.CFGR & HE36_DMA_CFGR_PSIZE_HW, HE36_DMA_CFGR_PSIZE_HW);
    HE36_CHECK_EQ(test_ch3.CFGR & (3u << 12), HE36_DMA_CFGR_PL_LOW);
    HE36_CHECK_EQ(decode_pwm(s_bar_dma, HE36_LED_ONE_TICKS), 0u);
    HE36_CHECK_EQ(decode_pwm(s_bar_dma + 8, HE36_LED_ONE_TICKS), 16u);
    for (unsigned p = 36u; p < 40u; p++) {
        for (unsigned b = 0u; b < 12u; b++) { HE36_CHECK_EQ(s_key_dma[p * 12u + b], 0x88u); }
    }

    uint8_t saved[sizeof(s_bar_dma)];
    memcpy(saved, s_bar_dma, sizeof(saved));
    he36_led_set_bar((he36_led_rgb_t[]){{0u, 0u, 16u}}, 1u);
    he36_led_show_bar();
    for (unsigned i = 0u; i < 10u; i++) { he36_led_poll(); }
    HE36_CHECK_EQ(memcmp(saved, s_bar_dma, sizeof(saved)), 0); /* DMA frame immutable */

    /* DMA TC on both paths; SPI waits for BSY to clear before reset latch. */
    test_dma.INTFR |= (2u << 16) | (2u << 8);
    test_spi2.STATR = 0u;
    he36_led_poll();
    HE36_CHECK_EQ(s_state[HE36_LED_KEYS].phase, LED_LATCH);
    HE36_CHECK_EQ(s_state[HE36_LED_BAR].phase, LED_LATCH);
    test_dma.INTFR = 0u;
    HE36_CHECK_EQ(he36_led_frames(), 2u);
    test_us += 319u;
    he36_led_poll();
    HE36_CHECK_EQ(s_state[HE36_LED_BAR].phase, LED_LATCH);
    test_us++;
    for (unsigned i = 0u; i < 20u; i++) { he36_led_poll(); }
    HE36_CHECK_EQ(s_state[HE36_LED_BAR].phase, LED_DMA);

    test_dma.INTFR = 8u << 8;
    he36_led_poll();
    test_dma.INTFR = 0u;
    HE36_CHECK_EQ(he36_led_errors(), 1u);
    HE36_CHECK_EQ(test_tim3.CH2CVR, 0u);
    HE36_CHECK_EQ(test_ch3.CFGR, 0u);
    he36_led_set_power(0u);
    test_us += 320u;
    for (unsigned i = 0u; i < 20u; i++) { he36_led_poll(); }
    for (unsigned b = 0u; b < 5u * 24u; b++) { HE36_CHECK_EQ(s_bar_dma[b], 45u); }
    HE36_CHECK_EQ(s_colors[36].b, 16u); /* blanking retains desired colors */

    SystemCoreClock = 8000000u;
    he36_led_init();
    HE36_CHECK_EQ(s_ready, 0u);
    HE36_CHECK_EQ(test_tim3.CCER, 0u);
    SystemCoreClock = 144000000u;
}
