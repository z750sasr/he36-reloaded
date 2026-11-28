/* HE36 renderers for the effect catalog. All renderer code is linked for slow flash. */
#include "he36_rgb_effects.h"
#include "matrix.h"

#ifdef HE36_TARGET
#define RGB_CODE __attribute__((section(".rgb_effects.text"), noinline, noclone))
#define RGB_DATA __attribute__((section(".rgb_effects.rodata")))
#else
#define RGB_CODE
#define RGB_DATA
#endif

/* The nine donor palette entries, expressed in fractions of the HE36 cap. */
static const RGB_DATA he36_led_rgb_t s_cycle_colors[] = {
    {8, 0, 0}, {8, 4, 0}, {8, 8, 0}, {0, 8, 0}, {0, 8, 8},
    {0, 0, 8}, {4, 0, 8}, {6, 6, 8}, {0, 0, 0},
};

/* Sensor IDs ordered by their visual rows. Esc and Grave aren't contiguous
 * with the keys to their right, so use explicit neighbors rather than wiring order. */
#define NO_NEIGHBOR HE36_LED_KEY_COUNT
static const RGB_DATA uint8_t s_neighbors[HE36_LED_KEY_COUNT][2] = {
    {NO_NEIGHBOR,30}, {29,2}, {1,3}, {2,4}, {3,5}, {4,6}, {5,NO_NEIGHBOR},
    {NO_NEIGHBOR,8}, {7,9}, {8,10}, {9,11}, {10,12}, {11,NO_NEIGHBOR},
    {NO_NEIGHBOR,14}, {13,15}, {14,16}, {15,17}, {16,18}, {17,NO_NEIGHBOR},
    {NO_NEIGHBOR,20}, {19,21}, {20,22}, {21,23}, {22,24}, {23,NO_NEIGHBOR},
    {NO_NEIGHBOR,26}, {25,27}, {26,28}, {27,NO_NEIGHBOR}, {NO_NEIGHBOR,1},
    {0,31}, {30,32}, {31,33}, {32,34}, {33,35}, {34,NO_NEIGHBOR},
};
static const RGB_DATA he36_led_rgb_t s_gauge_colors[] = {
    {0,255,0}, {102,255,0}, {204,255,0}, {255,204,0}, {255,102,0}, {255,0,0},
};

static inline __attribute__((always_inline)) unsigned distance(unsigned a, unsigned b)
{
    return a > b ? a - b : b - a;
}

static inline __attribute__((always_inline)) unsigned triangle(unsigned phase)
{
    phase &= 255u;
    return phase < 128u ? 2u * phase : 2u * (255u - phase);
}

static inline __attribute__((always_inline)) unsigned peak(unsigned delta, unsigned width)
{
    return delta < width ? 255u - delta * 255u / width : 0u;
}

static inline __attribute__((always_inline)) unsigned max(unsigned a, unsigned b)
{
    return a > b ? a : b;
}

static RGB_CODE he36_led_rgb_t hue_color(unsigned phase)
{
    const unsigned hue = (phase & 255u) * 6u;
    const uint8_t rise = (uint8_t)((hue & 255u) * HE36_LED_CHANNEL_CAP / 255u);
    const uint8_t fall = HE36_LED_CHANNEL_CAP - rise;
    switch (hue >> 8u) {
    case 0: return (he36_led_rgb_t){HE36_LED_CHANNEL_CAP, rise, 0u};
    case 1: return (he36_led_rgb_t){fall, HE36_LED_CHANNEL_CAP, 0u};
    case 2: return (he36_led_rgb_t){0u, HE36_LED_CHANNEL_CAP, rise};
    case 3: return (he36_led_rgb_t){0u, fall, HE36_LED_CHANNEL_CAP};
    case 4: return (he36_led_rgb_t){rise, 0u, HE36_LED_CHANNEL_CAP};
    default: return (he36_led_rgb_t){HE36_LED_CHANNEL_CAP, 0u, fall};
    }
}

static RGB_CODE unsigned hash(unsigned value)
{
    value = (value ^ (value >> 16u)) * 0x45d9f3bu;
    value = (value ^ (value >> 16u)) * 0x45d9f3bu;
    return value ^ (value >> 16u);
}

/* Heading around the centre, with a linear approximation inside each octant. */
static RGB_CODE unsigned heading(unsigned x, unsigned y)
{
    const unsigned dx = distance(x, 128u);
    const unsigned dy = distance(y, 128u);
    if (!(dx || dy)) {
        return 0u;
    }
    const unsigned angle = dx >= dy ? (32u * dy / dx) : (64u - 32u * dx / dy);
    if (y < 128u) {
        return x < 128u ? 128u + angle : 256u - angle;
    }
    return x < 128u ? 128u - angle : angle;
}

RGB_CODE he36_led_rgb_t he36_rgb_effect(const he36_rgb_settings_t *settings,
                                       const he36_rgb_pixel_t *pixel, uint32_t ms)
{
    /* Quarter phase units per 25 ms. The original minimum was 12. */
    static const RGB_DATA uint8_t rates[] = {3, 16, 24, 32, 44, 10};
    const unsigned tick = ms / 25u;
    const unsigned rate = rates[settings->speed - 1u];
    const unsigned time = tick / 4u * rate + tick % 4u * rate / 4u;
    const unsigned reverse = settings->flags & HE36_RGB_REVERSE;
    const unsigned motion = reverse ? 0u - time : time;
    const unsigned x = pixel->x;
    const unsigned y = pixel->y;
    he36_led_rgb_t color = settings->color;
    unsigned light = 255u;

    switch (settings->mode) {
    case HE36_RGB_SPECTRUM:
        color = hue_color(motion);
        break;
    case HE36_RGB_STAIRS:
        light = 63u + ((x >> 6u) * 64u);
        break;
    case HE36_RGB_STATIC:
        break;
    case HE36_RGB_BREATHING:
        light = triangle(time / 2u);
        light = (light * light + 127u) / 255u;
        break;
    case HE36_RGB_FLOWERS:
        color = hue_color(hash(pixel->index + (time >> 8u)) + time);
        light = 96u + (triangle(time + pixel->index * 37u) >> 1u);
        break;
    case HE36_RGB_WAVES:
        light = triangle(motion - x);
        break;
    case HE36_RGB_VERTICAL_WAVES:
        light = triangle(motion - y);
        break;
    case HE36_RGB_FOUNTAIN:
        light = triangle(motion - (distance(x, 128u) + 255u - y));
        break;
    case HE36_RGB_GALAXY:
        light = triangle(motion - 2u * heading(x, y) - distance(x, 128u));
        break;
    case HE36_RGB_ROTATION:
        light = peak(distance((motion - heading(x, y) + 128u) & 255u, 128u), 70u);
        break;
    case HE36_RGB_TIDE:
        light = peak(distance(y, triangle(motion / 2u + x / 3u)), 120u);
        break;
    case HE36_RGB_OCEAN:
        light = (triangle(motion - x + y / 2u) + triangle(time / 2u + y * 2u)) / 2u;
        break;
    case HE36_RGB_RIPPLES:
    case HE36_RGB_LIT_RIPPLES: {
        const unsigned delta = distance(x, pixel->origin_x) + distance(y, pixel->origin_y);
        const unsigned radius = (unsigned)pixel->origin_age * rate / 56u;
        light = peak(distance(delta, radius), 72u);
        if (settings->mode == HE36_RGB_LIT_RIPPLES) {
            light = max(light, 58u);
        }
        break;
    }
    case HE36_RGB_SINGLE_POINT:
        light = pixel->held ? 255u : 0u;
        break;
    case HE36_RGB_GRID:
        light = max(peak(distance((x + motion) & 127u, 64u), 26u),
                    peak(distance((y - motion) & 127u, 64u), 26u));
        break;
    case HE36_RGB_PIANO:
        light = pixel->held ? 255u : peak((unsigned)pixel->age * rate / 24u, 240u);
        break;
    case HE36_RGB_FLOW:
        light = peak(distance((motion - 18u * pixel->index) & 255u, 128u), 75u);
        break;
    case HE36_RGB_RAINDROPS: {
        const unsigned streak = motion + y;
        const unsigned drop = hash((x >> 5u) + (streak >> 8u) * 11u);
        light = peak(distance(streak & 255u, drop & 255u), 44u);
        break;
    }
    case HE36_RGB_STARLIGHT: {
        const unsigned cycle = time + pixel->index * 47u;
        const unsigned seed = hash((cycle >> 8u) * 53u + pixel->index);
        light = (seed & 3u) ? 0u : peak(distance(cycle & 255u, 128u), 116u);
        break;
    }
    case HE36_RGB_FIREWORKS: {
        const unsigned cycle = time >> 9u;
        const unsigned seed = hash(cycle);
        const unsigned delta = distance(x, seed & 255u) +
            distance(y, (seed >> 8u) & 255u);
        const unsigned radius = time & 511u;
        light = peak(distance(delta, reverse ? 511u - radius : radius), 60u);
        break;
    }
    case HE36_RGB_WAVEBAND:
        light = peak(distance((motion - x - y / 2u) & 255u, 128u), 86u);
        break;
    case HE36_RGB_PALETTE_CYCLE: {
        const unsigned index = (time / 64u) % 9u;
        const he36_led_rgb_t entry = s_cycle_colors[reverse ? 8u - index : index];
        color = (he36_led_rgb_t){
            entry.r * HE36_LED_CHANNEL_CAP / 8u,
            entry.g * HE36_LED_CHANNEL_CAP / 8u,
            entry.b * HE36_LED_CHANNEL_CAP / 8u,
        };
        break;
    }
    default:
        light = 0u;
        break;
    }

    if (settings->flags & HE36_RGB_RAINBOW) {
        color = hue_color(motion + x + y / 2u);
    }
    return (he36_led_rgb_t){
        (uint8_t)((color.r * light + 127u) / 255u),
        (uint8_t)((color.g * light + 127u) / 255u),
        (uint8_t)((color.b * light + 127u) / 255u),
    };
}

RGB_CODE uint16_t he36_rgb_fx_peak(uint16_t peak, uint8_t key)
{
    const key_state_t *state = &key_matrix[key];
    const unsigned rest = state->adc_rest_value;
    const unsigned bottom = state->adc_bottom_out_value;
    const unsigned sample = state->adc_filtered;
    if (sample <= rest || bottom <= rest) {
        return peak;
    }
    /* Keep 8 bits of fill per segment before applying the LED current cap. */
    const unsigned travel = (sample < bottom ? sample : bottom) - rest;
    const unsigned span = bottom - rest;
    return (uint16_t)max(peak, (travel * (6u * 255u) + span / 2u) / span);
}

RGB_CODE he36_led_rgb_t he36_rgb_fx(uint8_t mode, uint8_t key, uint16_t peak, he36_led_rgb_t base)
{
    if (mode == HE36_RGB_FX_OFF) {
        return base;
    }
    if (mode == HE36_RGB_FX_GAUGE) {
        if (key < 30u || key > 35u) {
            return base;
        }
        const unsigned segment = key - 30u;
        const int level = (int)peak - (int)segment * 255;
        const unsigned fill = level <= 0 ? 0u : level >= 255 ? 255u : (unsigned)level;
        const he36_led_rgb_t color = s_gauge_colors[segment];
        return (he36_led_rgb_t){
            (uint8_t)((color.r * HE36_LED_CHANNEL_CAP * fill + 32512u) / 65025u),
            (uint8_t)((color.g * HE36_LED_CHANNEL_CAP * fill + 32512u) / 65025u),
            (uint8_t)((color.b * HE36_LED_CHANNEL_CAP * fill + 32512u) / 65025u),
        };
    }

    unsigned depth = key_matrix[key].distance;
    if (mode == HE36_RGB_FX_NEIGHBORS) {
        for (unsigned side = 0; side < 2u; ++side) {
            const unsigned neighbor = s_neighbors[key][side];
            if (neighbor != NO_NEIGHBOR) {
                depth = max(depth, key_matrix[neighbor].distance / 2u);
            }
        }
    }
    if (!depth) {
        return base;
    }
    const unsigned original = max(base.r, max(base.g, base.b));
    const unsigned brightened = original +
        ((HE36_LED_CHANNEL_CAP - original) * depth + 127u) / 255u;
    if (!original) {
        return (he36_led_rgb_t){brightened, brightened, brightened};
    }
    return (he36_led_rgb_t){
        (uint8_t)((base.r * brightened + original / 2u) / original),
        (uint8_t)((base.g * brightened + original / 2u) / original),
        (uint8_t)((base.b * brightened + original / 2u) / original),
    };
}
