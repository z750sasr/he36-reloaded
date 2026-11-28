/* Pure RGB timing/encoding and low-current diagnostic patterns. */
#include "he36_led_strip.h"

_Static_assert(HE36_LED_LEVEL >= 0 && HE36_LED_LEVEL <= 100, "RGB level 0..100");
_Static_assert(HE36_LED_CHANNEL_CAP >= 0 && HE36_LED_CHANNEL_CAP <= 32, "RGB current duty cap");
_Static_assert(HE36_LED_KEY_ORDER <= HE36_LED_GRB, "key channel order");
_Static_assert(HE36_LED_BAR_ORDER <= HE36_LED_GRB, "bar channel order");

uint32_t he36_led_timer_hz(uint32_t hclk, uint32_t cfgr0, unsigned apb2)
{
    unsigned code = (cfgr0 >> (apb2 ? 11u : 8u)) & 7u;
    /* RM clock tree: timers get PCLK if APB /1, otherwise 2*PCLK. */
    unsigned div = code < 4u ? 1u : (1u << (code - 3u));
    return (hclk / div) * (div == 1u ? 1u : 2u);
}

static uint8_t limit(uint8_t v)
{
    unsigned capped = v > HE36_LED_CHANNEL_CAP ? HE36_LED_CHANNEL_CAP : v;
    return (uint8_t)(capped * HE36_LED_LEVEL / 100u);
}

void he36_led_encode_pixel(uint8_t out[24], he36_led_rgb_t color,
                           unsigned order, uint8_t one_ticks)
{
    uint8_t const channels[3] = {
        limit(order == HE36_LED_RGB ? color.r : color.g),
        limit(order == HE36_LED_RGB ? color.g : color.r), limit(color.b)
    };
    for (unsigned c = 0u; c < 3u; c++) {
        for (unsigned bit = 0u; bit < 8u; bit++) {
            out[c * 8u + bit] = (channels[c] & (0x80u >> bit)) != 0u
                ? one_ticks : HE36_LED_ZERO_TICKS;
        }
    }
}

static void encode_spi_byte(uint8_t out[4], uint8_t value)
{
    uint32_t acc = 0u;
    for (int bit = 7; bit >= 0; bit--) {
        acc = (acc << 4) | ((value & (1u << bit)) ? 0xEu : 0x8u);
    }
    out[0] = (uint8_t)(acc >> 24); out[1] = (uint8_t)(acc >> 16);
    out[2] = (uint8_t)(acc >> 8); out[3] = (uint8_t)acc;
}

void he36_led_encode_spi_pixel(uint8_t out[12], he36_led_rgb_t color, unsigned order)
{
    encode_spi_byte(&out[0], order == HE36_LED_RGB ? limit(color.r) : limit(color.g));
    encode_spi_byte(&out[4], order == HE36_LED_RGB ? limit(color.g) : limit(color.r));
    encode_spi_byte(&out[8], limit(color.b));
}

void he36_led_diagnostic_frame(uint32_t step, he36_led_rgb_t keys[HE36_LED_KEY_COUNT],
                                he36_led_rgb_t bar[HE36_LED_BAR_COUNT])
{
    he36_led_rgb_t const black = {0u, 0u, 0u};
    he36_led_rgb_t const colors[3] = {{16u, 0u, 0u}, {0u, 16u, 0u}, {0u, 0u, 16u}};
    /* 3 solid colors; 36 individual keys; 5 individual bar LEDs;
     * 36 simultaneous chase steps; 3 bar-only colors, then repeat. */
    step %= 83u;
    for (unsigned i = 0u; i < HE36_LED_KEY_COUNT; i++) { keys[i] = black; }
    for (unsigned i = 0u; i < HE36_LED_BAR_COUNT; i++) { bar[i] = black; }
    if (step < 3u) {
        for (unsigned i = 0u; i < HE36_LED_KEY_COUNT; i++) { keys[i] = colors[step]; }
        for (unsigned i = 0u; i < HE36_LED_BAR_COUNT; i++) { bar[i] = colors[step]; }
    } else if (step < 39u) {
        keys[step - 3u] = colors[0];
    } else if (step < 44u) {
        bar[step - 39u] = colors[1];
    } else if (step < 80u) {
        keys[step - 44u] = colors[2];
        bar[(step - 44u) % HE36_LED_BAR_COUNT] = colors[0];
    } else {
        for (unsigned i = 0u; i < HE36_LED_KEY_COUNT; i++) { keys[i] = colors[0]; }
        for (unsigned i = 0u; i < HE36_LED_BAR_COUNT; i++) { bar[i] = colors[step - 80u]; }
    }
}
