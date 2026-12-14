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
#ifdef HE36_RGB_SMOOTH_30FPS
    return he36_led_output_channel(v);
#else
    unsigned capped = v > HE36_LED_CHANNEL_CAP ? HE36_LED_CHANNEL_CAP : v;
    return (uint8_t)(capped * HE36_LED_LEVEL / 100u);
#endif
}

#ifdef HE36_RGB_BRIGHTNESS_EXPERIMENT
void he36_led_encode_final_pwm(uint8_t out[24], he36_led_rgb_t color, unsigned order,
                               uint8_t one_ticks)
{
    uint8_t const channels[3] = {
        order == HE36_LED_RGB ? color.r : color.g,
        order == HE36_LED_RGB ? color.g : color.r, color.b
    };
#else
void he36_led_encode_pixel(uint8_t out[24], he36_led_rgb_t color,
                           unsigned order, uint8_t one_ticks)
{
    uint8_t const channels[3] = {
        limit(order == HE36_LED_RGB ? color.r : color.g),
        limit(order == HE36_LED_RGB ? color.g : color.r), limit(color.b)
    };
#endif
    for (unsigned c = 0u; c < 3u; c++) {
        for (unsigned bit = 0u; bit < 8u; bit++) {
            out[c * 8u + bit] = (channels[c] & (0x80u >> bit)) != 0u
                ? one_ticks : HE36_LED_ZERO_TICKS;
        }
    }
}

#ifdef HE36_RGB_BRIGHTNESS_EXPERIMENT
void he36_led_encode_pixel(uint8_t out[24], he36_led_rgb_t color,
                           unsigned order, uint8_t one_ticks)
{
    he36_led_encode_final_pwm(out, (he36_led_rgb_t){limit(color.r), limit(color.g), limit(color.b)},
                              order, one_ticks);
}

_Static_assert(HE36_LED_CHANNEL_CAP == 32, "brightness experiment expects the saved 0..32 palette");

static unsigned palette_channel(uint8_t channel)
{
    return channel > HE36_LED_CHANNEL_CAP ? HE36_LED_CHANNEL_CAP : channel;
}

int he36_led_finalize(he36_led_rgb_t *out, const he36_led_rgb_t *colors,
                      unsigned count, unsigned step, unsigned overlay_index,
                      he36_led_rgb_t overlay_color)
{
    static const uint8_t caps[] = {32u, 64u, 128u, 255u};
    if (step >= HE36_LED_CAP_STEPS || !out)
        return 0;
    unsigned numerator = caps[step] * HE36_LED_LEVEL;
    unsigned denominator = 32u * 100u;
    const bool overlay = colors && overlay_index < count;
    if (overlay) {
        overlay_color = (he36_led_rgb_t){
            limit(overlay_color.r), limit(overlay_color.g), limit(overlay_color.b),
        };
    }
    unsigned total = 0u;
    /* Each chain keeps its legacy full-white duty budget independently.
     * Even when the chains are updating at different times their sum is bounded. */
    if (step && colors) {
        for (unsigned i = 0; i < count; ++i) {
            if (!overlay || i != overlay_index)
                total += palette_channel(colors[i].r) + palette_channel(colors[i].g) +
                         palette_channel(colors[i].b);
        }
        const unsigned reserve = overlay ? overlay_color.r + overlay_color.g + overlay_color.b : 0u;
        const unsigned budget = count * 3u * HE36_LED_CHANNEL_CAP - reserve;
        if (total * numerator > budget * denominator) {
            numerator = budget;
            denominator = total;
        }
    }
    /* Floor the common multiplier and each output to honor the duty budget. */
    const uint32_t scale = ((uint32_t)numerator << 16) / denominator;
    int changed = 0;
    for (unsigned i = 0; i < count; ++i) {
        const he36_led_rgb_t c = colors ? colors[i] : (he36_led_rgb_t){0};
        const he36_led_rgb_t next = overlay && i == overlay_index
            ? overlay_color : (he36_led_rgb_t){
            (uint8_t)((palette_channel(c.r) * scale) >> 16),
            (uint8_t)((palette_channel(c.g) * scale) >> 16),
            (uint8_t)((palette_channel(c.b) * scale) >> 16),
        };
        changed |= out[i].r != next.r || out[i].g != next.g || out[i].b != next.b;
        out[i] = next;
    }
    return changed;
}
#endif

static void encode_spi_byte(uint8_t out[4], uint8_t value)
{
    static const uint16_t symbols[16] = {
        0x8888u, 0x888Eu, 0x88E8u, 0x88EEu,
        0x8E88u, 0x8E8Eu, 0x8EE8u, 0x8EEEu,
        0xE888u, 0xE88Eu, 0xE8E8u, 0xE8EEu,
        0xEE88u, 0xEE8Eu, 0xEEE8u, 0xEEEEu
    };
    const uint16_t upper = symbols[value >> 4];
    const uint16_t lower = symbols[value & 0x0Fu];
    out[0] = (uint8_t)(upper >> 8);
    out[1] = (uint8_t)upper;
    out[2] = (uint8_t)(lower >> 8);
    out[3] = (uint8_t)lower;
}

#ifdef HE36_RGB_BRIGHTNESS_EXPERIMENT
void he36_led_encode_final_spi(uint8_t out[12], he36_led_rgb_t color, unsigned order)
{
    encode_spi_byte(&out[0], order == HE36_LED_RGB ? color.r : color.g);
    encode_spi_byte(&out[4], order == HE36_LED_RGB ? color.g : color.r);
    encode_spi_byte(&out[8], color.b);
}
#endif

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
