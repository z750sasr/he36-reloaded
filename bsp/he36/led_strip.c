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
#ifdef HE36_RGB_SMOOTH_30FPS
#include <stdbool.h>
#include <string.h>
#endif

static he36_led_rgb_t s_colors[HE36_LED_KEY_COUNT + HE36_LED_BAR_COUNT];
static uint8_t s_key_dma[HE36_LED_SPI_DMA_BYTES] __attribute__((aligned(4)));
static uint8_t s_bar_dma[HE36_LED_DMA_SLOTS(HE36_LED_BAR_PIXELS)] __attribute__((aligned(4)));

#ifdef HE36_RGB_SMOOTH_30FPS
/* One immutable source for both encoding and comparison with valid output.
 * New requests only update s_colors and the pending bit. */
static he36_led_rgb_t s_frozen[HE36_LED_KEY_COUNT + HE36_LED_BAR_COUNT];
volatile he36_rgb_frame_stats_t g_he36_rgb_frames[2];
#endif

typedef struct {
#ifdef HE36_RGB_SMOOTH_30FPS
    uint32_t encode_since;
    uint8_t valid;
    uint8_t retry_used;
#else
    uint32_t generation;
    uint32_t encoding_generation;
#endif
#ifdef HE36_RGB_TRANSPORT_RECOVERY
    uint32_t phase_since;
    bool isolated;
#endif
    uint32_t low_since;
    uint16_t pixel;
    uint8_t pending;
    uint8_t phase;
} led_state_t;
enum { LED_IDLE, LED_ENCODING, LED_DMA, LED_SPI_DRAIN, LED_LATCH
#ifdef HE36_RGB_TRANSPORT_RECOVERY
       , LED_COOLDOWN, LED_QUIESCE
#endif
};
#ifdef HE36_RGB_TRANSPORT_RECOVERY
enum { KEY_DMA_TIMEOUT_US = 5000u, BAR_DMA_TIMEOUT_US = 1000u,
       SPI_DRAIN_TIMEOUT_US = 250u, RETRY_COOLDOWN_US = 100000u };
typedef enum { DMA_TIMEOUT, DMA_ERROR, DRAIN_TIMEOUT, REINIT_FAILURE } led_fault_t;
typedef struct {
    uint32_t dma_timeout, dma_error, drain_timeout, reinit_failure;
    uint32_t recovery_attempts, recovered, quiesce_failure, suppressed, persistent;
    uint32_t max_dma_us, max_drain_us;
} led_recovery_stats_t;
static led_recovery_stats_t s_recovery[2];
#endif
static led_state_t s_state[2];
static uint32_t s_frames;
static uint32_t s_errors;
static uint8_t s_ready;
static uint8_t s_next_zone;
static uint8_t s_power;
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 3
static bool s_caps_indicator;
static he36_led_rgb_t s_caps_color;
#if HE36_COMPAT_STAGE >= 4
static uint8_t s_allowed_zones = (1u << HE36_LED_KEYS) | (1u << HE36_LED_BAR);
/* A completed DMA does not acknowledge what the powered strip latched.
 * Repeat a gated black frame once, after a separate low interval. */
enum { BAR_ACTIVE, BAR_CLEARING, BAR_CLEAR_WAIT, BAR_CLEAR_DONE };
enum { BAR_CLEAR_REPEAT_US = 20000u };
static uint8_t s_bar_clear;
#endif

static void request_output_change(unsigned zone)
{
    led_state_t *s = &s_state[zone];
    if (s->phase == LED_ENCODING) {
        s->phase = LED_IDLE;
        ++g_he36_rgb_frames[zone].encoding_restarts;
    }
    s->pending = 1u;
}

void he36_led_set_caps_indicator(bool enabled, he36_led_rgb_t color)
{
    if (s_caps_indicator != enabled ||
        (enabled && memcmp(&s_caps_color, &color, sizeof(color)) != 0)) {
        s_caps_indicator = enabled;
        s_caps_color = color;
        request_output_change(HE36_LED_KEYS);
    }
}

bool he36_led_zone_allowed(unsigned zone)
{
    if (zone > HE36_LED_BAR || !s_power)
        return false;
#if HE36_COMPAT_STAGE >= 4
    return (s_allowed_zones & (1u << zone)) != 0u;
#else
    return true;
#endif
}

#if HE36_COMPAT_STAGE >= 4
void he36_led_set_zone_allowed(unsigned zone, bool allowed)
{
    if (zone > HE36_LED_BAR)
        return;
    const uint8_t bit = (uint8_t)(1u << zone);
    const uint8_t zones = allowed ? s_allowed_zones | bit : s_allowed_zones & (uint8_t)~bit;
    if (zones != s_allowed_zones) {
        s_allowed_zones = zones;
        request_output_change(zone);
    }
}
#endif
#endif

#ifdef HE36_RGB_BRIGHTNESS_EXPERIMENT
static uint8_t s_cap_step[2];

unsigned he36_led_cap_step(unsigned zone) { return s_cap_step[zone]; }

int he36_led_set_cap_step(unsigned zone, unsigned step)
{
    if (zone > HE36_LED_BAR || step >= HE36_LED_CAP_STEPS)
        return 0;
    if (s_cap_step[zone] != step) {
        s_cap_step[zone] = (uint8_t)step;
#ifdef HE36_RGB_TRANSPORT_RECOVERY
        if (s_state[zone].isolated && s_state[zone].phase == LED_ENCODING) {
            s_state[zone].phase = LED_IDLE;
            ++g_he36_rgb_frames[zone].encoding_restarts;
        }
#endif
        s_state[zone].pending = 1u;
    }
    return 1;
}
#endif

static he36_tim_regs_t *bar_timer(void) { return HE36_TIM3; }
static he36_dma_channel_regs_t *bar_dma(void) { return HE36_DMA1_CH3; }
static volatile uint16_t *bar_compare(void) { return &HE36_TIM3->CH2CVR; }
static unsigned pixels(unsigned z) { return z == HE36_LED_KEYS ? HE36_LED_KEY_COUNT : HE36_LED_BAR_PIXELS; }

static const uint16_t key_spi_mode = HE36_SPI_CTLR1_BR_DIV32 | HE36_SPI_CTLR1_MSTR |
    HE36_SPI_CTLR1_SSM | HE36_SPI_CTLR1_SSI | HE36_SPI_CTLR1_SPE;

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
    /* The encoder never touches the explicit black tail. Initialize its
     * waveform even when reinitializing the transport. */
    for (unsigned i = HE36_LED_KEY_COUNT * HE36_LED_SPI_BYTES_PER_PIXEL;
         i < sizeof(s_key_dma); ++i) {
        s_key_dma[i] = 0x88u;
    }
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
    HE36_SPI2->CTLR1 = key_spi_mode;
    HE36_SPI2->CTLR2 = 0u;
    uint32_t const now = he36_micros32();
    s_state[HE36_LED_KEYS] = (led_state_t){.low_since = now, .phase = LED_IDLE};
    s_state[HE36_LED_BAR] = (led_state_t){.low_since = now, .phase = LED_LATCH};
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 4
    s_bar_clear = BAR_ACTIVE;
    s_state[HE36_LED_BAR].pending = 1u; /* No host or gate transition required. */
#endif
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
#ifdef HE36_RGB_TRANSPORT_RECOVERY
    s_state[HE36_LED_BAR].phase_since = he36_micros32();
#endif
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
#ifdef HE36_RGB_TRANSPORT_RECOVERY
    s_state[HE36_LED_KEYS].phase_since = he36_micros32();
#endif
    s_state[HE36_LED_KEYS].phase = LED_DMA;
}

#ifdef HE36_RGB_SMOOTH_30FPS
static unsigned first_color(unsigned zone)
{
    return zone == HE36_LED_KEYS ? 0u : HE36_LED_KEY_COUNT;
}

static unsigned color_count(unsigned zone)
{
    return zone == HE36_LED_KEYS ? HE36_LED_KEY_COUNT : HE36_LED_BAR_COUNT;
}

#ifndef HE36_RGB_BRIGHTNESS_EXPERIMENT
static bool output_matches(unsigned z)
{
    const unsigned first = first_color(z);
    const unsigned n = color_count(z);
    if (s_power && memcmp(&s_frozen[first], &s_colors[first],
                         n * sizeof(s_colors[0])) == 0)
        return true;
    for (unsigned i = first; i < first + n; ++i) {
        const he36_led_rgb_t old = s_frozen[i];
        const he36_led_rgb_t next = s_power ? s_colors[i] : (he36_led_rgb_t){0};
        if (he36_led_output_channel(old.r) != he36_led_output_channel(next.r) ||
            he36_led_output_channel(old.g) != he36_led_output_channel(next.g) ||
            he36_led_output_channel(old.b) != he36_led_output_channel(next.b))
            return false;
    }
    return true;
}

#endif

static void begin_encoding(unsigned z, uint32_t now)
{
    led_state_t *s = &s_state[z];
    s->pending = 0u;
#ifdef HE36_RGB_BRIGHTNESS_EXPERIMENT
    const unsigned first = first_color(z);
    const unsigned count = color_count(z);
    bool allowed = s_power;
    unsigned overlay_index = count;
    he36_led_rgb_t overlay_color = {0};
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 3
    allowed = he36_led_zone_allowed(z);
#if HE36_COMPAT_STAGE >= 4
    if (z == HE36_LED_BAR) {
        if (allowed) {
            s_bar_clear = BAR_ACTIVE;
        } else if (s_bar_clear == BAR_ACTIVE) {
            /* Force a real clear even if the last scene ended on black. */
            s_bar_clear = BAR_CLEARING;
            s->valid = 0u;
        }
    }
#endif
    if (z == HE36_LED_KEYS && s_caps_indicator) {
        overlay_index = HE36_CAPS_LED_CHAIN_INDEX;
        overlay_color = s_caps_color;
    }
#endif
    const int changed = he36_led_finalize(&s_frozen[first],
        allowed ? &s_colors[first] : NULL, count, s_cap_step[z], overlay_index, overlay_color);
    if (s->valid && !changed) {
        ++g_he36_rgb_frames[z].unchanged;
        return;
    }
#else
    if (s->valid && output_matches(z)) {
        ++g_he36_rgb_frames[z].unchanged;
        return;
    }

    const unsigned first = first_color(z);
    const unsigned bytes = color_count(z) * sizeof(s_frozen[0]);
    if (s_power)
        memcpy(&s_frozen[first], &s_colors[first], bytes);
    else
        memset(&s_frozen[first], 0, bytes);
#endif
    if (s->valid || !s->retry_used)
        ++g_he36_rgb_frames[z].changed;
    s->valid = 0u;
    s->encode_since = now;
    s->pixel = 0u;
    s->phase = LED_ENCODING;
}

#ifndef HE36_RGB_TRANSPORT_RECOVERY
static void note_error(unsigned z)
{
    led_state_t *s = &s_state[z];
    ++g_he36_rgb_frames[z].errors;
    s->valid = 0u;
    /* A static scene also gets one recovery transmission. A persistent
     * failure cannot turn that static scene into a fast retry loop. */
    if (!s->retry_used) {
        s->retry_used = 1u;
        s->pending = 1u;
    }
}

#endif

static void note_complete(unsigned z, uint32_t now)
{
    led_state_t *s = &s_state[z];
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 4
    if (z == HE36_LED_BAR && s_bar_clear == BAR_CLEARING)
        s_bar_clear = BAR_CLEAR_WAIT;
#endif
    volatile he36_rgb_frame_stats_t *stats = &g_he36_rgb_frames[z];
    s->valid = 1u;
#ifdef HE36_RGB_TRANSPORT_RECOVERY
    s_recovery[z].recovered += s->retry_used != 0u;
#endif
    s->retry_used = 0u;
    if (stats->completed) {
        const uint32_t interval = now - stats->last_complete_us;
        stats->interval_us = interval;
        stats->completed_millifps = interval ? 1000000000u / interval : 0u;
        if (interval > stats->max_interval_us)
            stats->max_interval_us = interval;
    }
    stats->last_complete_us = now;
    ++stats->completed;
}
#endif

#ifdef HE36_RGB_TRANSPORT_RECOVERY
static unsigned data_pin(unsigned z) { return z == HE36_LED_KEYS ? 15u : 5u; }

static he36_dma_channel_regs_t *zone_dma(unsigned z)
{
    return z == HE36_LED_KEYS ? HE36_DMA1_CH5 : HE36_DMA1_CH3;
}

static unsigned flags_shift(unsigned z) { return z == HE36_LED_KEYS ? 16u : 8u; }

#ifndef HE36_LED_DMA_DISABLE
#define HE36_LED_DMA_DISABLE(ch) ((ch)->CFGR = 0u)
#endif

static bool stop_dma(unsigned z)
{
    if (z == HE36_LED_KEYS)
        HE36_SPI2->CTLR2 = 0u;
    else
        HE36_TIM3->DMAINTENR = 0u;
    he36_dma_channel_regs_t *const ch = zone_dma(z);
    HE36_LED_DMA_DISABLE(ch);
#if defined(__riscv)
    __asm__ volatile("fence iorw,iorw" ::: "memory");
#endif
    if (ch->CFGR & HE36_DMA_CFGR_EN)
        return false;
    HE36_DMA1->INTFCR = 0xFu << flags_shift(z);
    return true;
}

/* Set the GPIO latch before taking over the pin. Leave it in GPIO mode
 * through the entire reset interval, also if a peripheral stays broken. */
static void quiesce(unsigned z, uint32_t now, bool cooldown)
{
    led_state_t *const s = &s_state[z];
    const bool released = stop_dma(z);
    const unsigned pin = data_pin(z);
    he36_gpio_write(HE36_GPIOB, 1u << pin, 0u);
    he36_gpio_config(HE36_GPIOB, pin, HE36_GPIO_OUT_PP_50);
    const uint32_t mode = pin < 8u ? HE36_GPIOB->CFGLR : HE36_GPIOB->CFGHR;
    s->isolated = ((mode >> ((pin & 7u) * 4u)) & 15u) == HE36_GPIO_OUT_PP_50;
    bool peripheral_stopped;
    if (z == HE36_LED_KEYS) {
        HE36_SPI2->CTLR1 &= ~HE36_SPI_CTLR1_SPE;
        const uint32_t reset = HE36_RCC_APB1_SPI2RST;
        HE36_RCC->APB1PRSTR |= reset;
        HE36_RCC->APB1PRSTR &= ~reset;
        peripheral_stopped = !(HE36_SPI2->CTLR1 & HE36_SPI_CTLR1_SPE) &&
            !(HE36_SPI2->CTLR2 & HE36_SPI_CTLR2_TXDMAEN);
    } else {
        HE36_TIM3->CTLR1 = 0u;
        HE36_TIM3->CCER = 0u;
        *bar_compare() = 0u;
        HE36_TIM3->SWEVGR = HE36_TIM_UG;
        const uint32_t reset = HE36_RCC_APB1_TIM3RST;
        HE36_RCC->APB1PRSTR |= reset;
        HE36_RCC->APB1PRSTR &= ~reset;
        peripheral_stopped = !(HE36_TIM3->CTLR1 & HE36_TIM_CEN) &&
            HE36_TIM3->DMAINTENR == 0u && *bar_compare() == 0u;
    }
    s->low_since = he36_micros32();
    if (released && peripheral_stopped && s->isolated) {
        s->phase = cooldown ? LED_COOLDOWN : LED_LATCH;
    } else {
        /* Do not permit flash or reuse the waveform until stop is verified. */
        ++s_recovery[z].quiesce_failure;
        s->phase_since = now;
        s->phase = LED_QUIESCE;
    }
}

static void recover(unsigned z, uint32_t now, led_fault_t reason)
{
    led_state_t *const s = &s_state[z];
    led_recovery_stats_t *const stats = &s_recovery[z];
    switch (reason) {
    case DMA_TIMEOUT: ++stats->dma_timeout; break;
    case DMA_ERROR: ++stats->dma_error; break;
    case DRAIN_TIMEOUT: ++stats->drain_timeout; break;
    case REINIT_FAILURE: ++stats->reinit_failure; break;
    }
    ++s_errors;
    ++g_he36_rgb_frames[z].errors;
    s->valid = 0u;
    s->pending = 1u;
    const bool cooldown = s->retry_used;
    stats->persistent += cooldown;
    s->retry_used = 1u;
    quiesce(z, now, cooldown);
}

/* Reinitialize only at launch. The unarmed encode and any flash page work
 * run with the failed pin still driven low. */
static bool restore_output(unsigned z, uint32_t now)
{
    led_state_t *const s = &s_state[z];
    if (!s->isolated)
        return true;
    ++s_recovery[z].recovery_attempts;
    bool ready;
    if (z == HE36_LED_KEYS) {
        HE36_SPI2->CTLR2 = 0u;
        HE36_SPI2->CTLR1 = key_spi_mode;
        ready = HE36_SPI2->CTLR1 == key_spi_mode &&
            !(HE36_SPI2->STATR & HE36_SPI_STATR_BSY);
    } else {
        bar_timer_init();
        ready = HE36_TIM3->CTLR1 == HE36_TIM_ARPE && HE36_TIM3->DMAINTENR == 0u &&
            HE36_TIM3->CCER == HE36_TIM_CC2E && *bar_compare() == 0u;
    }
    if (!ready || (zone_dma(z)->CFGR & HE36_DMA_CFGR_EN)) {
        recover(z, now, REINIT_FAILURE);
        return false;
    }
    he36_gpio_config(HE36_GPIOB, data_pin(z), HE36_GPIO_AF_PP_50);
    s->isolated = false;
    return true;
}

static void service_transport(unsigned z, uint32_t now)
{
    led_state_t *const s = &s_state[z];
    led_recovery_stats_t *const stats = &s_recovery[z];
    if (s->phase == LED_DMA) {
        const uint32_t flags = (HE36_DMA1->INTFR >> flags_shift(z)) & 0xFu;
        const uint32_t duration = now - s->phase_since;
        const bool timed_out = duration >= (z == HE36_LED_KEYS ? KEY_DMA_TIMEOUT_US : BAR_DMA_TIMEOUT_US);
        if (!(flags & 0xAu) && !timed_out)
            return;
        if (duration > stats->max_dma_us)
            stats->max_dma_us = duration;
        if (flags & 8u) {
            recover(z, now, DMA_ERROR);
        } else if (!(flags & 2u)) {
            recover(z, now, DMA_TIMEOUT);
        } else if (!stop_dma(z)) {
            recover(z, now, DMA_ERROR);
        } else if (z == HE36_LED_KEYS) {
            s->phase_since = now;
            s->phase = LED_SPI_DRAIN;
        } else {
            s->low_since = he36_micros32();
            s->phase = LED_LATCH;
            ++s_frames;
            note_complete(z, s->low_since);
        }
    }
    if (s->phase == LED_SPI_DRAIN) {
        const uint32_t duration = now - s->phase_since;
        const bool busy = (HE36_SPI2->STATR & HE36_SPI_STATR_BSY) != 0u;
        if (!busy || duration >= SPI_DRAIN_TIMEOUT_US) {
            if (duration > stats->max_drain_us)
                stats->max_drain_us = duration;
            if (busy) {
                recover(z, now, DRAIN_TIMEOUT);
            } else {
                s->low_since = he36_micros32();
                s->phase = LED_LATCH;
                ++s_frames;
                note_complete(z, s->low_since);
            }
        }
    }
    if (s->phase == LED_QUIESCE && now - s->phase_since >= RETRY_COOLDOWN_US)
        quiesce(z, now, true);
    if (s->phase == LED_COOLDOWN && (int32_t)(now - s->low_since) >= (int32_t)RETRY_COOLDOWN_US)
        s->phase = LED_IDLE;
}

void he36_led_recovery_status(unsigned zone, uint32_t words[15])
{
    if (zone > HE36_LED_BAR)
        return;
    const led_recovery_stats_t *const stats = &s_recovery[zone];
    const uint32_t page[] = {
        stats->dma_timeout, stats->dma_error, stats->drain_timeout, stats->recovery_attempts,
        stats->recovered, stats->reinit_failure, stats->quiesce_failure, stats->suppressed,
        stats->persistent, stats->max_dma_us, stats->max_drain_us,
        s_state[zone].phase, s_state[zone].isolated,
    };
    memcpy(words, page, sizeof(page));
}
#endif

#ifdef HE36_RGB_BRIGHTNESS_EXPERIMENT
static inline bool rgb_equal(he36_led_rgb_t a, he36_led_rgb_t b)
{
    return a.r == b.r && a.g == b.g && a.b == b.b;
}
#endif

void he36_led_poll(void)
{
    if (!s_ready) { return; }
    if (s_state[HE36_LED_KEYS].phase == LED_IDLE &&
        !s_state[HE36_LED_KEYS].pending &&
        s_state[HE36_LED_BAR].phase == LED_IDLE &&
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 4
        s_bar_clear != BAR_CLEAR_WAIT &&
#endif
        !s_state[HE36_LED_BAR].pending)
        return;
    uint32_t const now = he36_micros32();
    for (unsigned z = 0u; z < 2u; z++) {
        led_state_t *s = &s_state[z];
#ifdef HE36_RGB_TRANSPORT_RECOVERY
        service_transport(z, now);
#else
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
#ifdef HE36_RGB_SMOOTH_30FPS
                        note_error(z);
#endif
                    }
                    HE36_DMA1->INTFCR = 0xF00u;
                    s->low_since = he36_micros32();
                    s->phase = LED_LATCH;
                    if ((flags & 8u) == 0u) {
                        s_frames++;
#ifdef HE36_RGB_SMOOTH_30FPS
                        note_complete(z, s->low_since);
#endif
                    }
                } else {
                    HE36_SPI2->CTLR2 = 0u;
                    HE36_DMA1_CH5->CFGR = 0u;
                    HE36_DMA1->INTFCR = 0xF0000u;
                    if ((flags & 8u) != 0u) {
                        HE36_SPI2->CTLR1 &= ~HE36_SPI_CTLR1_SPE;
                        HE36_SPI2->CTLR1 |= HE36_SPI_CTLR1_SPE;
                        s_errors++;
#ifdef HE36_RGB_SMOOTH_30FPS
                        note_error(z);
                        s->low_since = he36_micros32();
#endif
                        s->phase = LED_LATCH;
                    } else {
                        s->phase = LED_SPI_DRAIN;
                    }
                }
            }
        }
        if (z == HE36_LED_KEYS && s->phase == LED_SPI_DRAIN &&
            (HE36_SPI2->STATR & HE36_SPI_STATR_BSY) == 0u) {
            s->low_since = he36_micros32();
            s->phase = LED_LATCH;
            s_frames++;
#ifdef HE36_RGB_SMOOTH_30FPS
            note_complete(z, s->low_since);
#endif
        }
#endif
        if (s->phase == LED_LATCH &&
            (int32_t)(now - s->low_since) >= (int32_t)HE36_LED_RESET_US) {
            s->phase = LED_IDLE;
        }
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 4
        if (z == HE36_LED_BAR && s->phase == LED_IDLE && s_bar_clear == BAR_CLEAR_WAIT &&
            now - s->low_since >= BAR_CLEAR_REPEAT_US) {
            /* Use normal encoding so a wake request always takes precedence. */
            s_bar_clear = BAR_CLEAR_DONE;
            s->valid = 0u;
            s->pending = 1u;
        }
#endif
        if (s->phase == LED_IDLE && s->pending) {
#ifdef HE36_RGB_SMOOTH_30FPS
            begin_encoding(z, now);
#else
            s->pending = 0u;
            s->pixel = 0u;
            s->encoding_generation = s->generation;
            s->phase = LED_ENCODING;
#endif
        }
    }

    /* Incrementally build immutable DMA frames, alternating zones. */
    for (unsigned i = 0u; i < 2u; i++) {
        unsigned const z = (s_next_zone + i) & 1u;
        led_state_t *s = &s_state[z];
        if (s->phase != LED_ENCODING) { continue; }
#ifndef HE36_RGB_SMOOTH_30FPS
        if (s->encoding_generation != s->generation) {
            s->pixel = 0u;
            s->encoding_generation = s->generation;
        }
#endif
        unsigned const p = s->pixel;
        he36_led_rgb_t color = {0u, 0u, 0u};
#ifdef HE36_RGB_SMOOTH_30FPS
#ifdef HE36_RGB_BRIGHTNESS_EXPERIMENT
        bool reuse = false;
#endif
        if (p < color_count(z)) {
            const he36_led_rgb_t *pixel = &s_frozen[first_color(z) + p];
            color = *pixel;
#ifdef HE36_RGB_BRIGHTNESS_EXPERIMENT
            /* The previous real pixel belongs to this same frozen frame. */
            reuse = p > 0u && rgb_equal(color, pixel[-1]);
#endif
        }
#else
        if (s_power && (z == HE36_LED_BAR || p < HE36_LED_KEY_COUNT)) {
            color = s_colors[p + (z == HE36_LED_BAR ? HE36_LED_KEY_COUNT : 0u)];
        }
#endif
#ifdef HE36_RGB_BRIGHTNESS_EXPERIMENT
        if (z == HE36_LED_KEYS) {
            uint8_t *const dst = &s_key_dma[p * HE36_LED_SPI_BYTES_PER_PIXEL];
            if (reuse)
                __builtin_memcpy(dst, dst - HE36_LED_SPI_BYTES_PER_PIXEL,
                                 HE36_LED_SPI_BYTES_PER_PIXEL);
            else
                he36_led_encode_final_spi(dst, color, HE36_LED_KEY_ORDER);
        } else {
            uint8_t *const dst = &s_bar_dma[p * 24u];
            if (reuse)
                __builtin_memcpy(dst, dst - 24u, 24u);
            else
                he36_led_encode_final_pwm(dst, color, HE36_LED_BAR_ORDER, HE36_LED_ONE_TICKS);
        }
#else
        if (z == HE36_LED_KEYS) {
            he36_led_encode_spi_pixel(&s_key_dma[p * HE36_LED_SPI_BYTES_PER_PIXEL],
                                      color, HE36_LED_KEY_ORDER);
        } else {
            he36_led_encode_pixel(&s_bar_dma[p * 24u], color,
                                  HE36_LED_BAR_ORDER, HE36_LED_ONE_TICKS);
        }
#endif
        s->pixel++;
        if (s->pixel == pixels(z)) {
#ifdef HE36_RGB_TRANSPORT_RECOVERY
            if (!restore_output(z, now)) {
                s_next_zone = (uint8_t)(z ^ 1u);
                break;
            }
#endif
#ifdef HE36_RGB_SMOOTH_30FPS
            volatile he36_rgb_frame_stats_t *stats = &g_he36_rgb_frames[z];
            const uint32_t duration = now - s->encode_since;
            if (duration > stats->max_encode_us)
                stats->max_encode_us = duration;
            ++stats->started;
#endif
            if (z == HE36_LED_KEYS) {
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
#ifdef HE36_RGB_TRANSPORT_RECOVERY
    if (s_state[HE36_LED_KEYS].phase == LED_QUIESCE ||
        s_state[HE36_LED_BAR].phase == LED_QUIESCE ||
        ((HE36_DMA1_CH5->CFGR | HE36_DMA1_CH3->CFGR) & HE36_DMA_CFGR_EN))
        return 0;
#endif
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
#ifndef HE36_RGB_SMOOTH_30FPS
    s_state[z].generation++;
#endif
}
void he36_led_set_keys(const he36_led_rgb_t *c, unsigned n) { set(HE36_LED_KEYS, c, n); }
void he36_led_set_bar(const he36_led_rgb_t *c, unsigned n) { set(HE36_LED_BAR, c, n); }
void he36_led_fill(he36_led_rgb_t c)
{
    for (unsigned i = 0u; i < HE36_LED_KEY_COUNT + HE36_LED_BAR_COUNT; i++) { s_colors[i] = c; }
#ifndef HE36_RGB_SMOOTH_30FPS
    s_state[0].generation++; s_state[1].generation++;
#endif
}
void he36_led_set_power(unsigned enabled)
{
    uint8_t const power = enabled != 0u;
    if (s_power != power) {
        s_power = power;
#ifdef HE36_RGB_SMOOTH_30FPS
        for (unsigned z = HE36_LED_KEYS; z <= HE36_LED_BAR; ++z) {
            led_state_t *s = &s_state[z];
#ifndef HE36_RGB_TRANSPORT_RECOVERY
            s->retry_used = 0u;
#endif
            /* Power gating takes precedence over an unarmed old encoding. */
            if (s->phase == LED_ENCODING) {
                s->phase = LED_IDLE;
                ++g_he36_rgb_frames[z].encoding_restarts;
            }
        }
#else
        s_state[0].generation++; s_state[1].generation++;
#endif
        he36_led_show();
    }
}
static void show_zone(unsigned z)
{
#ifdef HE36_RGB_TRANSPORT_RECOVERY
    if (s_state[z].phase == LED_COOLDOWN || s_state[z].phase == LED_QUIESCE)
        ++s_recovery[z].suppressed;
#endif
    s_state[z].pending = 1u;
}
void he36_led_show_keys(void) { show_zone(HE36_LED_KEYS); }
void he36_led_show_bar(void) { show_zone(HE36_LED_BAR); }
void he36_led_show(void) { he36_led_show_keys(); he36_led_show_bar(); }
void he36_led_bar_gpio_init(void) { /* legacy alias; PB5 is TIM3_CH2 */ }
void he36_led_show_bar_gpio(void) { he36_led_show_bar(); }
uint32_t he36_led_frames(void) { return s_frames; }
uint32_t he36_led_errors(void) { return s_errors; }
