/* HE36 RGB transports: preserve the known key path; PWM/DMA the lightbar only.
 *
 * Keys: SPI2 MOSI/PB15, DMA1 ch5 (WCH RM v2.4 table 11-2), 2.25 MHz,
 * mode 0, MSB first, 0=1000 / 1=1110. This retains the previously operating
 * key-LED electrical route and its 40-pixel frame/padding.
 *
 * Bar: TIM3_CH2/PB5, partial remap, TIM3 update -> DMA1 ch3 (RM 10-17,
 * figure 11-1). Only PB5 is switched to timer AF. ADC1 keeps DMA1 ch1.
 * Timer clock is checked from RCC before use. Waveforms are calculated, not
 * scope-verified. No blocking output waits, interrupt masking, or IRQ handlers.
 */
#include "he36_led_strip.h"
#include "he36_platform.h"
#include "he36_regs.h"

static he36_led_rgb_t s_colors[HE36_LED_KEY_COUNT + HE36_LED_BAR_COUNT];
static uint8_t s_key_dma[HE36_LED_SPI_DMA_BYTES] __attribute__((aligned(4)));
static uint8_t s_bar_dma[HE36_LED_DMA_SLOTS(HE36_LED_BAR_PIXELS)] __attribute__((aligned(4)));

typedef struct {
    uint32_t generation;
    uint32_t encoding_generation;
    uint32_t low_since;
    uint16_t pixel;
    uint8_t pending;
    uint8_t phase;
} led_state_t;
enum { LED_IDLE, LED_ENCODING, LED_DMA, LED_SPI_DRAIN, LED_LATCH };
static led_state_t s_state[2];
static uint32_t s_frames;
static uint32_t s_errors;
static uint8_t s_ready;
static uint8_t s_next_zone;
static uint8_t s_power;

static he36_tim_regs_t *bar_timer(void) { return HE36_TIM3; }
static he36_dma_channel_regs_t *bar_dma(void) { return HE36_DMA1_CH3; }
static volatile uint16_t *bar_compare(void) { return &HE36_TIM3->CH2CVR; }
static unsigned pixels(unsigned z) { return z == HE36_LED_KEYS ? HE36_LED_KEY_PIXELS : HE36_LED_BAR_PIXELS; }

static void bar_timer_init(void)
{
    he36_tim_regs_t *t = bar_timer();
    t->CTLR1 = HE36_TIM_ARPE;
    t->CTLR2 = 0u;
    t->SMCFGR = 0u;
    t->DMAINTENR = 0u;
    t->CCER = 0u;
    t->PSC = 0u;
    t->ATRLR = HE36_LED_PERIOD_TICKS - 1u;
    t->RPTCR = 0u;
    t->CHCTLR1 = HE36_TIM_PWM1_PRELOAD << 8;
    t->CHCTLR2 = 0u;
    *bar_compare() = 0u;
    t->SWEVGR = HE36_TIM_UG;
    t->INTFR = 0u;
    t->CCER = HE36_TIM_CC2E;
}

void he36_led_init(void)
{
    s_ready = 0u;
    s_power = 0u;
    HE36_RCC->APB2PCENR |= HE36_RCC_APB2_AFIOEN | HE36_RCC_APB2_GPIOAEN |
        HE36_RCC_APB2_GPIOBEN | HE36_RCC_APB2_SPI1EN;
    HE36_RCC->APB1PCENR |= HE36_RCC_APB1_TIM3EN | HE36_RCC_APB1_SPI2EN;
    HE36_RCC->AHBPCENR |= HE36_RCC_AHB_DMA1EN;
    HE36_SPI1->CTLR1 = 0u; HE36_SPI1->CTLR2 = 0u;
    HE36_SPI2->CTLR1 = 0u; HE36_SPI2->CTLR2 = 0u;
    HE36_TIM3->CTLR1 = 0u; HE36_TIM3->CCER = 0u;
    HE36_DMA1_CH3->CFGR = 0u; HE36_DMA1_CH5->CFGR = 0u;
    he36_gpio_write(HE36_GPIOB, 1u << 5, 0u);
    he36_gpio_config(HE36_GPIOB, 5u, HE36_GPIO_OUT_PP_50);
    he36_gpio_config(HE36_GPIOB, 15u, HE36_GPIO_AF_PP_50);
    uint32_t cfgr = HE36_RCC->CFGR0;
    /* Fail closed without changing bus clocks (ADC and USB timing depend on them). */
    if (SystemCoreClock != 144000000u || (cfgr & HE36_RCC_CFGR0_HPRE_MASK) != 0u ||
        (cfgr & HE36_RCC_CFGR0_SWS_MASK) != HE36_RCC_CFGR0_SWS_PLL ||
        he36_led_timer_hz(SystemCoreClock, cfgr, 0u) != 144000000u) {
        s_errors++;
        return;
    }
    /* Existing PA9/PA10 power-enable policy; no pin-role change. */
    he36_gpio_write(HE36_GPIOA, (1u << 9) | (1u << 10), (1u << 9) | (1u << 10));
    he36_gpio_config(HE36_GPIOA, 9u, HE36_GPIO_OUT_PP_50);
    he36_gpio_config(HE36_GPIOA, 10u, HE36_GPIO_OUT_PP_50);
    uint32_t remap = HE36_AFIO->PCFR1;
    remap = (remap & ~HE36_AFIO_TIM3_MASK) | HE36_AFIO_TIM3_PARTIAL;
    HE36_AFIO->PCFR1 = remap;
    bar_timer_init();
    /* SPI2 remains on its established pins; only the PB5 bar pin changes AF. */
    he36_gpio_config(HE36_GPIOB, 5u, HE36_GPIO_AF_PP_50);
    HE36_SPI2->CTLR1 = HE36_SPI_CTLR1_BR_DIV32 | HE36_SPI_CTLR1_MSTR |
        HE36_SPI_CTLR1_SSM | HE36_SPI_CTLR1_SSI | HE36_SPI_CTLR1_SPE;
    HE36_SPI2->CTLR2 = 0u;
    uint32_t const now = (uint32_t)he36_micros();
    s_state[HE36_LED_KEYS] = (led_state_t){.low_since = now, .phase = LED_IDLE};
    s_state[HE36_LED_BAR] = (led_state_t){.low_since = now, .phase = LED_LATCH};
    s_ready = 1u;
}

static void start_bar(void)
{
    he36_tim_regs_t *t = bar_timer();
    he36_dma_channel_regs_t *ch = bar_dma();
    uint8_t *data = s_bar_dma;
    unsigned const n = HE36_LED_DMA_SLOTS(HE36_LED_BAR_PIXELS);
    t->CTLR1 = HE36_TIM_ARPE;
    t->DMAINTENR = 0u;
    ch->CFGR = 0u;
    HE36_DMA1->INTFCR = 0xF00u;
    /* ARR/CMP preload pipeline: initialize active low, preload bit 0; update
     * latches it before DMA supplies the next compare. Two zero tail slots
     * leave both active and preload compares low when DMA completes. */
    *bar_compare() = 0u;
    t->SWEVGR = HE36_TIM_UG;
    *bar_compare() = data[0];
    t->CNT = 0u;
    t->INTFR = 0u;
    ch->PADDR = (uint32_t)(uintptr_t)bar_compare();
    ch->MADDR = (uint32_t)(uintptr_t)&data[1];
    ch->CNTR = n - 1u;
    ch->CFGR = HE36_DMA_CFGR_DIR | HE36_DMA_CFGR_MINC |
        HE36_DMA_CFGR_PSIZE_HW | HE36_DMA_CFGR_PL_LOW;
#if defined(__riscv)
    __asm__ volatile("fence rw,rw" ::: "memory");
#endif
    ch->CFGR |= HE36_DMA_CFGR_EN;
    t->DMAINTENR = HE36_TIM_UDE;
    t->CTLR1 = HE36_TIM_ARPE | HE36_TIM_CEN;
    s_state[HE36_LED_BAR].phase = LED_DMA;
}

static void start_keys(void)
{
    he36_dma_channel_regs_t *ch = HE36_DMA1_CH5;
    ch->CFGR = 0u;
    HE36_DMA1->INTFCR = 0xF0000u;
    ch->PADDR = (uint32_t)(uintptr_t)&HE36_SPI2->DATAR;
    ch->MADDR = (uint32_t)(uintptr_t)s_key_dma;
    ch->CNTR = HE36_LED_SPI_DMA_BYTES;
    ch->CFGR = HE36_DMA_CFGR_DIR | HE36_DMA_CFGR_MINC |
        HE36_DMA_CFGR_PL_LOW;
#if defined(__riscv)
    __asm__ volatile("fence rw,rw" ::: "memory");
#endif
    HE36_SPI2->CTLR2 = HE36_SPI_CTLR2_TXDMAEN;
    ch->CFGR |= HE36_DMA_CFGR_EN;
    s_state[HE36_LED_KEYS].phase = LED_DMA;
}

void he36_led_poll(void)
{
    if (!s_ready) { return; }
    uint32_t const now = (uint32_t)he36_micros();
    for (unsigned z = 0u; z < 2u; z++) {
        led_state_t *s = &s_state[z];
        if (s->phase == LED_DMA) {
            uint32_t flags = z == HE36_LED_BAR ? (HE36_DMA1->INTFR >> 8) & 0xFu
                                               : (HE36_DMA1->INTFR >> 16) & 0xFu;
            if ((flags & 0xAu) != 0u) {
                if (z == HE36_LED_BAR) {
                    bar_timer()->DMAINTENR = 0u;
                    bar_dma()->CFGR = 0u;
                    if ((flags & 8u) != 0u) {
                        *bar_compare() = 0u;
                        bar_timer()->SWEVGR = HE36_TIM_UG;
                        s_errors++;
                    }
                    HE36_DMA1->INTFCR = 0xF00u;
                    s->low_since = (uint32_t)he36_micros();
                    s->phase = LED_LATCH;
                    if ((flags & 8u) == 0u) { s_frames++; }
                } else {
                    HE36_SPI2->CTLR2 = 0u;
                    HE36_DMA1_CH5->CFGR = 0u;
                    HE36_DMA1->INTFCR = 0xF0000u;
                    if ((flags & 8u) != 0u) {
                        HE36_SPI2->CTLR1 &= ~HE36_SPI_CTLR1_SPE;
                        HE36_SPI2->CTLR1 |= HE36_SPI_CTLR1_SPE;
                        s_errors++;
                        s->phase = LED_LATCH;
                    } else {
                        s->phase = LED_SPI_DRAIN;
                    }
                }
            }
        }
        if (z == HE36_LED_KEYS && s->phase == LED_SPI_DRAIN &&
            (HE36_SPI2->STATR & HE36_SPI_STATR_BSY) == 0u) {
            s->low_since = (uint32_t)he36_micros();
            s->phase = LED_LATCH;
            s_frames++;
        }
        if (s->phase == LED_LATCH &&
            (int32_t)(now - s->low_since) >= (int32_t)HE36_LED_RESET_US) {
            s->phase = LED_IDLE;
        }
        if (s->phase == LED_IDLE && s->pending) {
            s->pending = 0u;
            s->pixel = 0u;
            s->encoding_generation = s->generation;
            s->phase = LED_ENCODING;
        }
    }

    /* Incrementally build immutable DMA frames, alternating zones. */
    for (unsigned i = 0u; i < 2u; i++) {
        unsigned const z = (s_next_zone + i) & 1u;
        led_state_t *s = &s_state[z];
        if (s->phase != LED_ENCODING) { continue; }
        if (s->encoding_generation != s->generation) {
            s->pixel = 0u;
            s->encoding_generation = s->generation;
        }
        unsigned const p = s->pixel;
        he36_led_rgb_t color = {0u, 0u, 0u};
        if (s_power && (z == HE36_LED_BAR || p < HE36_LED_KEY_COUNT)) {
            color = s_colors[p + (z == HE36_LED_BAR ? HE36_LED_KEY_COUNT : 0u)];
        }
        if (z == HE36_LED_KEYS) {
            he36_led_encode_spi_pixel(&s_key_dma[p * HE36_LED_SPI_BYTES_PER_PIXEL],
                                      color, HE36_LED_KEY_ORDER);
        } else {
            he36_led_encode_pixel(&s_bar_dma[p * 24u], color,
                                  HE36_LED_BAR_ORDER, HE36_LED_ONE_TICKS);
        }
        s->pixel++;
        if (s->pixel == pixels(z)) {
            if (z == HE36_LED_KEYS) {
                /* Four explicit black pixels protect against unverified tail LEDs. */
                for (unsigned b = 0u; b < 4u * HE36_LED_SPI_BYTES_PER_PIXEL; b++) {
                    s_key_dma[HE36_LED_KEY_COUNT * HE36_LED_SPI_BYTES_PER_PIXEL + b] = 0x88u;
                }
                start_keys();
            } else {
                s_bar_dma[HE36_LED_BAR_PIXELS * 24u] = 0u;
                s_bar_dma[HE36_LED_BAR_PIXELS * 24u + 1u] = 0u;
                start_bar();
            }
        }
        s_next_zone = (uint8_t)(z ^ 1u);
        break;
    }
}

int he36_led_clock_change_safe(void)
{
    return s_state[HE36_LED_BAR].phase != LED_DMA &&
           s_state[HE36_LED_KEYS].phase != LED_DMA &&
           s_state[HE36_LED_KEYS].phase != LED_SPI_DRAIN;
}

static void set(unsigned z, const he36_led_rgb_t *colors, unsigned count)
{
    unsigned const n = z == HE36_LED_KEYS ? HE36_LED_KEY_COUNT : HE36_LED_BAR_COUNT;
    unsigned const base = z == HE36_LED_KEYS ? 0u : HE36_LED_KEY_COUNT;
    for (unsigned i = 0u; i < n; i++) {
        s_colors[base + i] = colors != 0 && i < count ? colors[i] : (he36_led_rgb_t){0u, 0u, 0u};
    }
    s_state[z].generation++;
}
void he36_led_set_keys(const he36_led_rgb_t *c, unsigned n) { set(HE36_LED_KEYS, c, n); }
void he36_led_set_bar(const he36_led_rgb_t *c, unsigned n) { set(HE36_LED_BAR, c, n); }
void he36_led_fill(he36_led_rgb_t c)
{
    for (unsigned i = 0u; i < HE36_LED_KEY_COUNT + HE36_LED_BAR_COUNT; i++) { s_colors[i] = c; }
    s_state[0].generation++; s_state[1].generation++;
}
void he36_led_set_power(unsigned enabled)
{
    uint8_t const power = enabled != 0u;
    if (s_power != power) {
        s_power = power;
        s_state[0].generation++; s_state[1].generation++;
        he36_led_show();
    }
}
void he36_led_show_keys(void) { s_state[HE36_LED_KEYS].pending = 1u; }
void he36_led_show_bar(void) { s_state[HE36_LED_BAR].pending = 1u; }
void he36_led_show(void) { he36_led_show_keys(); he36_led_show_bar(); }
void he36_led_bar_gpio_init(void) { /* legacy alias; PB5 is TIM3_CH2 */ }
void he36_led_show_bar_gpio(void) { he36_led_show_bar(); }
uint32_t he36_led_frames(void) { return s_frames; }
uint32_t he36_led_errors(void) { return s_errors; }
