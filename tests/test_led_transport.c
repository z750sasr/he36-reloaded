/* Drive the real foreground state machine with local registers and a clock. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "he36_regs.h"

static he36_rcc_regs_t rcc;
static he36_gpio_regs_t gpio_a, gpio_b;
static he36_afio_regs_t afio;
static he36_spi_regs_t spi1, spi2;
static he36_tim_regs_t tim3;
static he36_dma_regs_t dma;
static he36_dma_channel_regs_t ch3, ch5;

#undef HE36_RCC
#undef HE36_GPIOA
#undef HE36_GPIOB
#undef HE36_AFIO
#undef HE36_SPI1
#undef HE36_SPI2
#undef HE36_TIM3
#undef HE36_DMA1
#undef HE36_DMA1_CH3
#undef HE36_DMA1_CH5
#define HE36_RCC (&rcc)
#define HE36_GPIOA (&gpio_a)
#define HE36_GPIOB (&gpio_b)
#define HE36_AFIO (&afio)
#define HE36_SPI1 (&spi1)
#define HE36_SPI2 (&spi2)
#define HE36_TIM3 (&tim3)
#define HE36_DMA1 (&dma)
#define HE36_DMA1_CH3 (&ch3)
#define HE36_DMA1_CH5 (&ch5)

#ifdef HE36_RGB_TRANSPORT_RECOVERY
static he36_dma_channel_regs_t *stuck_channel;
static void test_dma_disable(he36_dma_channel_regs_t *ch)
{
    if (ch != stuck_channel)
        ch->CFGR = 0u;
}
#define HE36_LED_DMA_DISABLE(ch) test_dma_disable(ch)
#endif

#include "../bsp/he36/led_strip.c"

uint32_t SystemCoreClock = 144000000u;
static uint32_t now;
static unsigned clock_reads;
uint32_t he36_micros32(void)
{
    ++clock_reads;
    return now;
}

static void poll(uint32_t flags)
{
    now += 50u;
    dma.INTFR = flags;
    he36_led_poll();
    dma.INTFR = 0;
}

static void polls(unsigned count)
{
    for (unsigned i = 0; i < count; ++i)
        poll(0);
}

static void check_pixel(const uint8_t *data, he36_led_rgb_t color)
{
    uint8_t expected[HE36_LED_SPI_BYTES_PER_PIXEL];
    he36_led_encode_spi_pixel(expected, color, HE36_LED_KEY_ORDER);
    assert(memcmp(expected, data, sizeof(expected)) == 0);
}

#ifdef HE36_RGB_BRIGHTNESS_EXPERIMENT
static void test_brightness(void)
{
    const he36_led_rgb_t white = {32, 32, 32};
    he36_led_rgb_t source[HE36_LED_KEY_COUNT] = {{32, 0, 0}};
    he36_led_rgb_t output[HE36_LED_KEY_COUNT] = {{0}};
    const unsigned values[] = {32, 64, 128, 255};
    assert(he36_led_cap_step(HE36_LED_KEYS) == 0);
    assert(he36_led_cap_step(HE36_LED_BAR) == 0);
    assert(!he36_led_set_cap_step(HE36_LED_BAR, 4));
    assert(!he36_led_set_cap_step(2, 0));

    for (unsigned step = 0; step < HE36_LED_CAP_STEPS; ++step) {
        assert(he36_led_finalize(output, source, HE36_LED_KEY_COUNT, step, HE36_LED_KEY_COUNT, (he36_led_rgb_t){0}));
        assert(output[0].r == values[step] && !output[0].g && !output[0].b);
        assert(!he36_led_finalize(output, source, HE36_LED_KEY_COUNT, step, HE36_LED_KEY_COUNT, (he36_led_rgb_t){0}));
    }
    for (unsigned i = 0; i < HE36_LED_KEY_COUNT; ++i)
        source[i] = white;
    for (unsigned step = 0; step < HE36_LED_CAP_STEPS; ++step) {
        he36_led_finalize(output, source, HE36_LED_KEY_COUNT, step, HE36_LED_KEY_COUNT, (he36_led_rgb_t){0});
        assert(memcmp(output, source, sizeof(output)) == 0); /* Dense full white stays at 32. */
    }
    source[0] = (he36_led_rgb_t){32, 16, 0};
    he36_led_finalize(output, source, HE36_LED_BAR_COUNT, 3, HE36_LED_BAR_COUNT, (he36_led_rgb_t){0});
    unsigned duty = 0;
    for (unsigned i = 0; i < HE36_LED_BAR_COUNT; ++i)
        duty += output[i].r + output[i].g + output[i].b;
    assert(duty <= HE36_LED_BAR_COUNT * 3u * 32u && output[0].r > 32u);
    assert(output[0].r >= 2u * output[0].g && output[0].r <= 2u * output[0].g + 1u);

    const he36_led_rgb_t blue = {0, 0, 32};
    const unsigned overlay_index = HE36_LED_KEY_COUNT - 1u;
    he36_led_finalize(output, source, HE36_LED_KEY_COUNT, 3, overlay_index, blue);
    duty = 0;
    for (unsigned i = 0; i < HE36_LED_KEY_COUNT; ++i)
        duty += output[i].r + output[i].g + output[i].b;
    assert(duty <= HE36_LED_KEY_COUNT * 3u * 32u);
    assert(memcmp(&output[overlay_index], &blue, sizeof(blue)) == 0);
    he36_led_finalize(output, NULL, HE36_LED_KEY_COUNT, 3, overlay_index, blue);
    assert(output[overlay_index].b == 0u);

    /* Compare every input byte with the original bit-at-a-time wire encoding. */
    for (unsigned value = 0; value < 256; ++value) {
        uint32_t expected = 0u;
        for (unsigned bit = 0; bit < 8; ++bit)
            expected = (expected << 4) | ((value & (0x80u >> bit)) ? 0xEu : 0x8u);
        uint8_t spi[12];
        for (unsigned order = HE36_LED_RGB; order <= HE36_LED_GRB; ++order) {
            he36_led_encode_final_spi(spi, (he36_led_rgb_t){(uint8_t)value, 0, 0}, order);
            const unsigned red = order == HE36_LED_RGB ? 0u : 4u;
            for (unsigned i = 0; i < sizeof(spi); ++i) {
                const uint8_t byte = i >= red && i < red + 4
                    ? (uint8_t)(expected >> (24u - (i - red) * 8u)) : 0x88u;
                assert(spi[i] == byte);
            }
        }
    }

    /* Set a raw wire limit independently, including 255 rather than overflow to 0. */
    uint8_t pwm[24];
    he36_led_encode_final_pwm(pwm, (he36_led_rgb_t){255, 0, 0}, HE36_LED_RGB, HE36_LED_ONE_TICKS);
    for (unsigned i = 0; i < 24; ++i)
        assert(pwm[i] == (i < 8 ? HE36_LED_ONE_TICKS : HE36_LED_ZERO_TICKS));
    assert(he36_led_set_cap_step(HE36_LED_BAR, 3));
    assert(he36_led_cap_step(HE36_LED_KEYS) == 0);
    assert(he36_led_cap_step(HE36_LED_BAR) == 3);
    assert(he36_led_set_cap_step(HE36_LED_BAR, 0));
}
#endif

#ifndef HE36_RGB_TRANSPORT_RECOVERY
static void test_unbounded_baseline(void)
{
    const uint32_t before = he36_led_errors();
    s_state[HE36_LED_BAR].phase = LED_DMA;
    s_state[HE36_LED_KEYS].phase = LED_SPI_DRAIN;
    spi2.STATR = HE36_SPI_STATR_BSY;
    now += 1000000u;
    poll(0);
    assert(s_state[HE36_LED_BAR].phase == LED_DMA);
    assert(s_state[HE36_LED_KEYS].phase == LED_SPI_DRAIN);
    assert(he36_led_errors() == before && !he36_led_clock_change_safe());
}

int main(void)
{
    const he36_led_rgb_t red = {32, 0, 0}, green = {0, 32, 0}, blue = {0, 0, 32};
    const he36_led_rgb_t black = {0};
    const uint32_t keys_done = 2u << 16u, bar_done = 2u << 8u, bar_error = 8u << 8u;
    rcc.CFGR0 = HE36_RCC_CFGR0_SWS_PLL | HE36_RCC_CFGR0_PPRE1_DIV2;
    he36_led_init();
    assert(s_ready);
#ifdef HE36_RGB_BRIGHTNESS_EXPERIMENT
    test_brightness();
#endif
    he36_led_fill(red);
    he36_led_set_power(1);
    poll(0);
    assert(s_state[HE36_LED_KEYS].pixel == 1);

    /* Frequent requests cannot repeatedly restart the first frozen frame. */
    for (unsigned i = 0; i < 48; ++i) {
        he36_led_fill(i % 2u == 0u ? green : blue);
        he36_led_show();
        poll(0);
    }
    assert(s_state[HE36_LED_KEYS].phase == LED_DMA && s_state[HE36_LED_BAR].phase == LED_DMA);
    check_pixel(s_key_dma, red);
    check_pixel(&s_key_dma[(HE36_LED_KEY_COUNT - 1u) * HE36_LED_SPI_BYTES_PER_PIXEL], red);
    check_pixel(&s_key_dma[HE36_LED_KEY_COUNT * HE36_LED_SPI_BYTES_PER_PIXEL], black);
    assert(g_he36_rgb_frames[HE36_LED_KEYS].encoding_restarts == 0);

    uint8_t snapshot[sizeof(s_key_dma)];
    memcpy(snapshot, s_key_dma, sizeof(snapshot));
    he36_led_fill(green);
    he36_led_show();
    polls(10);
    assert(memcmp(snapshot, s_key_dma, sizeof(snapshot)) == 0);
    poll(keys_done | bar_done);
    polls(60);
    assert(g_he36_rgb_frames[HE36_LED_KEYS].started == 2);
    check_pixel(s_key_dma, green);
    poll(keys_done | bar_done);

    he36_led_show();
    polls(60);
    assert(g_he36_rgb_frames[HE36_LED_KEYS].started == 2);
    assert(g_he36_rgb_frames[HE36_LED_KEYS].unchanged == 1);
    assert(g_he36_rgb_frames[HE36_LED_BAR].unchanged == 1);
    assert(g_he36_rgb_frames[HE36_LED_KEYS].interval_us > 0);

    he36_led_fill(blue);
    he36_led_show();
    polls(1); /* Suspend during an unarmed encode. */
    he36_led_set_power(0);
    polls(60);
    assert(g_he36_rgb_frames[HE36_LED_KEYS].encoding_restarts == 1);
    check_pixel(s_key_dma, black);
    poll(keys_done | bar_done);
    he36_led_set_power(1);
    polls(60);
    check_pixel(s_key_dma, blue);
    poll(keys_done | bar_error);
    polls(15);
    assert(s_state[HE36_LED_BAR].phase == LED_DMA);
    poll(bar_error);
    polls(60);
    assert(g_he36_rgb_frames[HE36_LED_BAR].errors == 2);
    assert(s_state[HE36_LED_BAR].phase == LED_IDLE);
    assert(!s_state[HE36_LED_BAR].pending);
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 3
    he36_led_fill(red);
    he36_led_show_keys();
    polls(60);
    memcpy(snapshot, s_key_dma, sizeof(snapshot));
    he36_led_set_caps_indicator(true, (he36_led_rgb_t){32u, 32u, 32u});
    polls(20);
    assert(memcmp(snapshot, s_key_dma, sizeof(snapshot)) == 0);
    poll(keys_done);
    polls(60);
    const unsigned caps_offset = HE36_CAPS_LED_CHAIN_INDEX * HE36_LED_SPI_BYTES_PER_PIXEL;
    check_pixel(s_key_dma + caps_offset, (he36_led_rgb_t){32u, 32u, 32u});
    check_pixel(s_key_dma, red);

    memcpy(snapshot, s_key_dma, sizeof(snapshot));
    he36_led_set_caps_indicator(true, blue);
    polls(20);
    assert(memcmp(snapshot, s_key_dma, sizeof(snapshot)) == 0);
    poll(keys_done);
    polls(60);
    check_pixel(s_key_dma + caps_offset, blue);
    check_pixel(s_key_dma, red);

    poll(keys_done);
    he36_led_set_caps_indicator(false, (he36_led_rgb_t){0});
    polls(60);
    check_pixel(s_key_dma + caps_offset, red);
#if HE36_COMPAT_STAGE >= 4
    poll(keys_done);
    const unsigned bar_started = g_he36_rgb_frames[HE36_LED_BAR].started;
    he36_led_set_zone_allowed(HE36_LED_KEYS, false);
    polls(60);
    check_pixel(s_key_dma, black);
    assert(g_he36_rgb_frames[HE36_LED_BAR].started == bar_started);
    poll(keys_done);
    he36_led_set_zone_allowed(HE36_LED_KEYS, true);
    polls(60);
    check_pixel(s_key_dma, red);
#endif
#endif
    test_unbounded_baseline();
    puts("RGB transport freezing, deduplication, suspend, resume and DMA error retry passed");
    return 0;
}
#else
static const he36_led_rgb_t red = {32u, 0u, 0u}, blue = {0u, 0u, 32u}, black = {0};
enum { KEY_TC = 2u << 16, BAR_TC = 2u << 8, KEY_TE = 8u << 16, BAR_TE = 8u << 8 };

static void poll_at(uint32_t time, uint32_t flags)
{
    now = time - 50u;
    poll(flags);
}

static void start_zone(unsigned zone)
{
    s_state[zone].pending = 1u;
    for (unsigned i = 0; i < 100u && s_state[zone].phase != LED_DMA; ++i)
        poll(0);
    assert(s_state[zone].phase == LED_DMA);
    assert(!he36_led_clock_change_safe());
}

static void fixture(void)
{
    memset(s_recovery, 0, sizeof(s_recovery));
    memset((void *)g_he36_rgb_frames, 0, sizeof(g_he36_rgb_frames));
    stuck_channel = NULL;
    spi2.STATR = 0;
    rcc.CFGR0 = HE36_RCC_CFGR0_SWS_PLL | HE36_RCC_CFGR0_PPRE1_DIV2;
    he36_led_init();
    s_power = 1u;
    s_state[HE36_LED_BAR].pending = 0u; /* Other tests start after the boot request. */
    s_allowed_zones = (1u << HE36_LED_KEYS) | (1u << HE36_LED_BAR);
    s_next_zone = 0u;
    s_cap_step[HE36_LED_KEYS] = 0u;
    s_caps_indicator = false;
    he36_led_fill(red);
}

static void check_frozen_waveforms(void)
{
    for (unsigned i = 0u; i < HE36_LED_KEY_PIXELS; ++i) {
        uint8_t expected[HE36_LED_SPI_BYTES_PER_PIXEL];
        const he36_led_rgb_t color = i < HE36_LED_KEY_COUNT ? s_frozen[i] : black;
        he36_led_encode_final_spi(expected, color, HE36_LED_KEY_ORDER);
        assert(memcmp(expected, &s_key_dma[i * sizeof(expected)], sizeof(expected)) == 0);
    }
    for (unsigned i = 0u; i < HE36_LED_BAR_PIXELS; ++i) {
        uint8_t expected[24];
        he36_led_encode_final_pwm(expected, s_frozen[HE36_LED_KEY_COUNT + i],
                                  HE36_LED_BAR_ORDER, HE36_LED_ONE_TICKS);
        assert(memcmp(expected, &s_bar_dma[i * sizeof(expected)], sizeof(expected)) == 0);
    }
    assert(!s_bar_dma[HE36_LED_BAR_PIXELS * 24u]);
    assert(!s_bar_dma[HE36_LED_BAR_PIXELS * 24u + 1u]);
}

static void frozen_waveforms(void)
{
    fixture();
    he36_led_rgb_t colors[HE36_LED_KEY_COUNT];
    for (unsigned i = 0u; i < HE36_LED_KEY_COUNT; ++i)
        colors[i] = i % 3u == 2u ? blue : red;
    he36_led_set_keys(colors, HE36_LED_KEY_COUNT);
    he36_led_set_bar(colors, HE36_LED_BAR_COUNT);
    he36_led_set_cap_step(HE36_LED_KEYS, 2u);
    he36_led_set_cap_step(HE36_LED_BAR, 3u);
    he36_led_set_caps_indicator(true, blue);
    start_zone(HE36_LED_KEYS);
    start_zone(HE36_LED_BAR);
    check_frozen_waveforms();

    poll(KEY_TE | BAR_TC);
    assert(s_recovery[0].dma_error == 1u);
    he36_led_set_caps_indicator(false, black);
    he36_led_set_cap_step(HE36_LED_KEYS, 0u);
    start_zone(HE36_LED_KEYS);
    check_frozen_waveforms();
    poll(KEY_TC);
    assert(s_recovery[0].recovered == 1u);
}

static void idle_poll(void)
{
    static void (*const request[])(void) = {he36_led_show_keys, he36_led_show_bar};
    for (unsigned zone = HE36_LED_KEYS; zone <= HE36_LED_BAR; ++zone) {
        fixture();
        polls(10); /* Release the initial latch without requesting output. */
        for (unsigned idle = HE36_LED_KEYS; idle <= HE36_LED_BAR; ++idle) {
            assert(s_state[idle].phase == LED_IDLE && !s_state[idle].pending);
        }
        const unsigned before = clock_reads;
        poll(0);
        assert(clock_reads == before);

        request[zone]();
        assert(s_state[zone].pending);
        poll(0);
        assert(clock_reads > before);
        assert(!s_state[zone].pending && s_state[zone].phase == LED_ENCODING);
    }
}

static void deadlines(void)
{
    fixture();
    start_zone(HE36_LED_KEYS);
    poll_at(s_state[0].phase_since + KEY_DMA_TIMEOUT_US, KEY_TC);
    assert(g_he36_rgb_frames[0].completed == 1u && !s_recovery[0].dma_timeout);

    start_zone(HE36_LED_BAR);
    poll_at(s_state[1].phase_since + BAR_DMA_TIMEOUT_US + 300u, BAR_TC);
    assert(g_he36_rgb_frames[1].completed == 1u && !s_recovery[1].dma_timeout);
    assert(s_recovery[1].max_dma_us == BAR_DMA_TIMEOUT_US + 300u);
    assert(he36_led_clock_change_safe());

    now = UINT32_MAX - 3000u;
    fixture();
    start_zone(HE36_LED_KEYS);
    const uint32_t start = s_state[0].phase_since;
    assert(start > UINT32_MAX - KEY_DMA_TIMEOUT_US);
    poll_at(start + KEY_DMA_TIMEOUT_US - 1u, 0u);
    assert(s_state[0].phase == LED_DMA);
    poll_at(start + KEY_DMA_TIMEOUT_US, 0u);
    assert(s_state[0].phase == LED_LATCH && s_state[0].isolated);
    assert(s_recovery[0].dma_timeout == 1u && !g_he36_rgb_frames[0].completed);
    assert(dma.INTFCR == 0xF0000u && gpio_b.BSHR == (1u << 31));
    assert((gpio_b.CFGHR >> 28) == HE36_GPIO_OUT_PP_50 && !ch5.CFGR && !spi2.CTLR2);
    assert(!s_state[0].valid && he36_led_clock_change_safe());
    const uint32_t low = s_state[0].low_since;
    poll_at(low + HE36_LED_RESET_US - 1u, 0);
    assert(!ch5.CFGR && s_state[0].phase == LED_LATCH);

    he36_led_fill(blue);
    he36_led_set_cap_step(HE36_LED_KEYS, 1u);
    he36_led_set_caps_indicator(true, red);
    start_zone(HE36_LED_KEYS);
    assert(s_state[0].phase_since - low >= HE36_LED_RESET_US);
    assert(s_frozen[0].b == 64u && s_frozen[HE36_CAPS_LED_CHAIN_INDEX].r == 32u);
    poll(KEY_TC);
    assert(s_recovery[0].recovered == 1u && g_he36_rgb_frames[0].completed == 1u);

    fixture();
    start_zone(HE36_LED_BAR);
    poll_at(s_state[1].phase_since + BAR_DMA_TIMEOUT_US, 0u);
    assert(s_state[1].isolated && s_recovery[1].dma_timeout == 1u);
    assert(dma.INTFCR == 0xF00u && gpio_b.BSHR == (1u << 21));
    assert((gpio_b.CFGLR >> 20 & 15u) == HE36_GPIO_OUT_PP_50);
    assert(!tim3.CTLR1 && !tim3.CH2CVR && !tim3.DMAINTENR && !ch3.CFGR);
    assert(he36_led_clock_change_safe());
}

static void persistent_fault(void)
{
    fixture();
    rcc.APB1PRSTR = 0x110u; /* unrelated timer reset bits must not be changed */
    start_zone(HE36_LED_KEYS);
    spi2.STATR = HE36_SPI_STATR_BSY;
    poll(KEY_TC);
    assert(s_state[0].phase == LED_SPI_DRAIN && !he36_led_clock_change_safe());
    poll_at(s_state[0].phase_since + SPI_DRAIN_TIMEOUT_US, 0u);
    assert(s_recovery[0].drain_timeout == 1u);
    assert(s_recovery[0].max_drain_us == SPI_DRAIN_TIMEOUT_US);
    assert(!g_he36_rgb_frames[0].completed && he36_led_clock_change_safe());
    assert(rcc.APB1PRSTR == 0x110u);
    /* A mock stuck SPI cannot be re-armed even after its peripheral reset. */
    polls(60);
    assert(s_recovery[0].reinit_failure == 1u && s_state[0].phase == LED_COOLDOWN);
    const uint32_t retry = s_state[0].low_since + RETRY_COOLDOWN_US;
    for (unsigned i = 0; i < 20u; ++i) {
        he36_led_show_keys();
        poll(0);
    }
    assert(he36_led_clock_change_safe());
    assert(s_recovery[0].suppressed == 20u && s_recovery[0].recovery_attempts == 1u);
    start_zone(HE36_LED_BAR);
    poll(BAR_TC);
    assert(g_he36_rgb_frames[1].completed == 1u && he36_led_clock_change_safe());
    poll_at(retry - 1u, 0);
    assert(s_state[0].phase == LED_COOLDOWN);
    spi2.STATR = 0;
    start_zone(HE36_LED_KEYS);
    poll(KEY_TC);
    assert(s_recovery[0].recovered == 1u);

    fixture();
    start_zone(HE36_LED_KEYS);
    stuck_channel = &ch5;
    poll(KEY_TE);
    assert(s_state[0].phase == LED_QUIESCE);
    assert(s_recovery[0].quiesce_failure == 1u && !he36_led_clock_change_safe());
    const unsigned started = g_he36_rgb_frames[0].started;
    polls(40);
    assert(g_he36_rgb_frames[0].started == started);
    const uint32_t next = s_state[0].phase_since + RETRY_COOLDOWN_US;
    stuck_channel = NULL;
    poll_at(next, 0);
    assert(s_state[0].phase == LED_COOLDOWN && he36_led_clock_change_safe());
}

static void channel_isolation(void)
{
    fixture();
    start_zone(HE36_LED_KEYS);
    start_zone(HE36_LED_BAR);
    const uint32_t bar_cfgr = ch3.CFGR;
    poll(KEY_TE | 1u); /* An unrelated DMA1 ch1 flag is latched. */
    assert(dma.INTFCR == 0xF0000u && ch3.CFGR == bar_cfgr);
    assert(s_state[1].phase == LED_DMA && tim3.DMAINTENR == HE36_TIM_UDE);
    poll(BAR_TC);
    assert(g_he36_rgb_frames[1].completed == 1u);

    fixture();
    start_zone(HE36_LED_KEYS);
    start_zone(HE36_LED_BAR);
    const uint32_t key_cfgr = ch5.CFGR;
    poll(BAR_TE | 1u);
    assert(dma.INTFCR == 0xF00u && ch5.CFGR == key_cfgr);
    assert(s_recovery[1].dma_error == 1u && s_state[1].isolated);
    assert(s_state[0].phase == LED_DMA && spi2.CTLR2 == HE36_SPI_CTLR2_TXDMAEN);
    poll(KEY_TC);
    assert(g_he36_rgb_frames[0].completed == 1u);
    assert(he36_led_clock_change_safe());
}

static void expect_black_bar(void)
{
    for (unsigned i = 0u; i < 16u && s_state[HE36_LED_BAR].phase != LED_DMA; ++i)
        poll(0);
    assert(s_state[HE36_LED_BAR].phase == LED_DMA);
    for (unsigned i = 0; i < 5u * 24u; ++i)
        assert(s_bar_dma[i] == HE36_LED_ZERO_TICKS);
    assert(s_bar_dma[120] == 0u && s_bar_dma[121] == 0u);
    poll(BAR_TC);
}

static void black_bar_repeat(void)
{
    now = UINT32_MAX - 5000u;
    fixture();
    he36_led_init(); /* Cold start with no host and no explicit show request. */
    expect_black_bar();
    const uint32_t due = now + BAR_CLEAR_REPEAT_US;
    poll_at(due - 1u, 0);
    assert(s_state[HE36_LED_BAR].phase == LED_IDLE);
    poll_at(due, 0);
    assert(s_state[HE36_LED_BAR].phase == LED_ENCODING);
    expect_black_bar();
    assert(g_he36_rgb_frames[HE36_LED_BAR].completed == 2u);
    he36_led_show_bar();
    polls(10);
    const unsigned reads = clock_reads;
    poll_at(now + 1000000u, 0);
    assert(clock_reads == reads && g_he36_rgb_frames[HE36_LED_BAR].started == 2u);

    fixture();
    start_zone(HE36_LED_BAR);
    uint8_t active[sizeof(s_bar_dma)];
    memcpy(active, s_bar_dma, sizeof(active));
    he36_led_set_zone_allowed(HE36_LED_BAR, false); /* Timeout during DMA. */
    poll(0);
    assert(!memcmp(active, s_bar_dma, sizeof(active)));
    poll(BAR_TC);
    expect_black_bar();
    poll_at(now + BAR_CLEAR_REPEAT_US, 0);
    expect_black_bar();
    assert(g_he36_rgb_frames[HE36_LED_BAR].completed == 3u);
    assert(!g_he36_rgb_frames[HE36_LED_KEYS].started);

    he36_led_set_zone_allowed(HE36_LED_BAR, true);
    start_zone(HE36_LED_BAR);
    assert(!memcmp(active, s_bar_dma, sizeof(active)));
    poll(BAR_TC);
    he36_led_set_zone_allowed(HE36_LED_BAR, false);
    expect_black_bar();
    he36_led_set_zone_allowed(HE36_LED_BAR, true); /* Wake cancels the repeat. */
    polls(13);
    assert(s_state[HE36_LED_BAR].phase == LED_DMA);
    assert(!memcmp(active, s_bar_dma, sizeof(active)));
    poll(BAR_TC);
    poll_at(now + BAR_CLEAR_REPEAT_US, 0);
    polls(20);
    assert(s_state[HE36_LED_BAR].phase == LED_IDLE);
    assert(g_he36_rgb_frames[HE36_LED_BAR].started == 6u);
    assert(g_he36_rgb_frames[HE36_LED_BAR].errors == 0u);
}

static void suspend_and_resume(void)
{
    fixture();
    start_zone(HE36_LED_KEYS);
    he36_led_set_power(0);
    poll(KEY_TE);
    assert(s_state[0].isolated && s_recovery[0].dma_error == 1u);
    he36_led_fill(blue);
    he36_led_set_power(1);
    he36_led_set_power(0); /* Latest gate wins while the pin is isolated. */
    for (unsigned i = 0; i < 80u && s_state[0].phase != LED_DMA; ++i) {
        poll(s_state[1].phase == LED_DMA ? BAR_TC : 0u);
    }
    assert(s_state[0].phase == LED_DMA);
    check_pixel(s_key_dma, black);
    poll(KEY_TC);
    he36_led_set_power(1);
    for (unsigned i = 0; i < 80u && s_state[0].phase != LED_DMA; ++i)
        poll(s_state[1].phase == LED_DMA ? BAR_TC : 0u);
    assert(s_state[0].phase == LED_DMA);
    check_pixel(s_key_dma, blue);
    poll(KEY_TC);
    uint32_t words[15] = {0};
    he36_led_recovery_status(0, words);
    assert(words[1] == 1u && words[4] == 1u && words[11] == LED_LATCH);
}

int main(void)
{
    fixture();
    test_brightness();
    black_bar_repeat();
    idle_poll();
    frozen_waveforms();
    deadlines();
    persistent_fault();
    channel_isolation();
    suspend_and_resume();
    puts("RGB bounded fault recovery, DMA ownership, flash gating and suspend checks passed");
}
#endif
