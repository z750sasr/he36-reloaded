/* HE36 per-profile color palettes and raw-HID service. */
#include "he36_led_config.h"

#include <stddef.h>
#include <string.h>

#include "he36_led_map.h"

#ifdef HE36_RGB_EFFECTS
#include "he36_platform.h"
#include "matrix.h"
#endif

#ifdef HE36_PERSISTENT_SETTINGS
#include "he36_settings.h"
#endif

#define HE36_LED_REPORT_SIZE 64u
#define HE36_LED_STATUS_OK 0u
#define HE36_LED_STATUS_BAD_REQUEST 1u
#define HE36_LED_STATUS_BAD_RANGE 2u
#define HE36_LED_STATUS_DISABLED 3u
#ifdef HE36_RGB_EFFECTS
#define HE36_BAR_FN_LAYERS HE36_FN_LAYERS
#else
#define HE36_BAR_FN_LAYERS 0u
#endif

#define PALETTE_FIELDS(profiles) \
    he36_led_rgb_t keys[profiles][HE36_LED_KEY_COUNT]; \
    he36_led_rgb_t bar[profiles][HE36_LED_BAR_COUNT]; \
    he36_led_rgb_t fn_keys[profiles][HE36_FN_LAYERS][HE36_LED_KEY_COUNT]; \
    uint8_t fn_mask[profiles][HE36_FN_LAYERS][HE36_FN_MASK_BYTES]; \
    uint8_t mouse_speed[profiles];

static struct {
    PALETTE_FIELDS(HE36_LED_CONFIG_PROFILES)
#ifdef HE36_RGB_EFFECTS
    he36_rgb_settings_t effects[HE36_LED_CONFIG_PROFILES][2];
    he36_led_rgb_t fn_bar[HE36_LED_CONFIG_PROFILES][HE36_FN_LAYERS][HE36_LED_BAR_COUNT];
    uint8_t fn_bar_mask[HE36_LED_CONFIG_PROFILES][HE36_FN_LAYERS];
    uint8_t names[HE36_LED_CONFIG_PROFILES][HE36_PROFILE_NAME_BYTES + 1u];
    uint8_t fx[HE36_LED_CONFIG_PROFILES][HE36_RGB_KEY_PRESETS];
#endif
} s_palette;
_Static_assert(sizeof(s_palette) == HE36_LED_PALETTE_SIZE, "palette layout changed");
_Static_assert(offsetof(__typeof__(s_palette), fn_keys) == HE36_LED_CONFIG_PROFILES * HE36_LED_BASE_BYTES,
               "base palette prefix changed");
#ifdef HE36_RGB_EFFECTS
_Static_assert(offsetof(__typeof__(s_palette), effects) == HE36_LED_CONFIG_PROFILES * HE36_LED_LAYER_BYTES,
               "Foundation palette prefix changed");
_Static_assert(sizeof(he36_rgb_settings_t) == 7u, "saved effect layout changed");
_Static_assert(offsetof(__typeof__(s_palette), fx) == HE36_LED_NAMED_PALETTE_SIZE,
               "previous named palette prefix changed");

void he36_led_config_migrate_palette(void)
{
    struct {
        PALETTE_FIELDS(HE36_LED_LEGACY_PROFILES)
        he36_rgb_settings_t effects[HE36_LED_LEGACY_PROFILES][2];
        he36_led_rgb_t fn_bar[HE36_LED_LEGACY_PROFILES][HE36_FN_LAYERS][HE36_LED_BAR_COUNT];
        uint8_t fn_bar_mask[HE36_LED_LEGACY_PROFILES][HE36_FN_LAYERS];
    } old;
    _Static_assert(sizeof(old) == HE36_LED_RGB_PALETTE_SIZE, "legacy RGB layout changed");
    memcpy(&old, &s_palette, sizeof(old));
    memset(&s_palette, 0, sizeof(s_palette));
#define RESTORE(field) memcpy(s_palette.field, old.field, sizeof(old.field))
    RESTORE(keys);
    RESTORE(bar);
    RESTORE(fn_keys);
    RESTORE(fn_mask);
    RESTORE(mouse_speed);
    RESTORE(effects);
    RESTORE(fn_bar);
    RESTORE(fn_bar_mask);
#undef RESTORE
    for (unsigned key = 0; key < HE36_LED_KEY_COUNT; ++key) {
        s_palette.keys[HE36_LED_LEGACY_PROFILES][key] = (he36_led_rgb_t){24u, 24u, 24u};
    }
    for (unsigned led = 0; led < HE36_LED_BAR_COUNT; ++led) {
        s_palette.bar[HE36_LED_LEGACY_PROFILES][led] = (he36_led_rgb_t){HE36_LED_CHANNEL_CAP, 0u, 0u};
    }
}
#endif
#undef PALETTE_FIELDS

#ifdef HE36_PERSISTENT_SETTINGS
static int s_palette_loaded;

void *he36_led_config_palette(void) { return &s_palette; }
void he36_led_config_palette_loaded(void) { s_palette_loaded = 1; }
#endif
static uint8_t s_active_profile;
static uint8_t s_active_layer;
static uint8_t s_initialized;

static uint8_t clamp_channel(uint8_t value)
{
    return value > HE36_LED_CHANNEL_CAP ? HE36_LED_CHANNEL_CAP : value;
}

static void set_color(he36_led_rgb_t *slot, const uint8_t *rgb)
{
    const he36_led_rgb_t color = {
        clamp_channel(rgb[0]), clamp_channel(rgb[1]), clamp_channel(rgb[2]),
    };
#ifdef HE36_PERSISTENT_SETTINGS
    if (color.r != slot->r || color.g != slot->g || color.b != slot->b) {
        he36_settings_changed();
    }
#endif
    *slot = color;
}

static int range_ok(uint8_t offset, uint8_t count, uint8_t limit)
{
    return count != 0u && offset < limit && count <= (uint8_t)(limit - offset);
}

static he36_led_rgb_t key_color(uint8_t profile, uint8_t layer, uint8_t key)
{
    if (layer && (s_palette.fn_mask[profile][layer - 1u][key / 8u] & (1u << (key % 8u)))) {
        return s_palette.fn_keys[profile][layer - 1u][key];
    }
    return s_palette.keys[profile][key];
}

uint8_t he36_mouse_speed(uint8_t profile)
{
    const uint8_t speed = profile < HE36_LED_CONFIG_PROFILES ? s_palette.mouse_speed[profile] : 0u;
    return speed && speed <= HE36_MOUSE_SPEED_MAX ? speed : 4u;
}

#ifdef HE36_RGB_EFFECTS
enum { RGB_KEYS, RGB_BAR, RGB_IDLE };
#define RGB_FRAME_MS 25u
#define RGB_PRESS_TIMEOUT_MS 12000u

/* Approximate key centres in the same six-row layout as hmkconf. The sensor
 * index is only for lookup; chain order belongs to the LED transport. */
static const uint8_t s_positions[HE36_LED_KEY_COUNT][2] = {
    {17, 0},   {52, 51},  {87, 51},  {122, 51}, {157, 51}, {192, 51},
    {227, 51}, {26, 102}, {70, 102}, {105, 102},{140, 102},{175, 102},
    {210, 102},{31, 153}, {79, 153}, {114, 153},{149, 153},{184, 153},
    {219, 153},{39, 204}, {96, 204}, {131, 204},{166, 204},{201, 204},
    {236, 204},{22, 255}, {66, 255}, {109, 255},{179, 255},{17, 51},
    {52, 0},   {87, 0},   {122, 0},  {157, 0},  {192, 0},  {227, 0},
};
static he36_led_rgb_t s_frame[HE36_LED_KEY_COUNT];
static uint8_t s_render_zone = RGB_IDLE;
static uint8_t s_render_index;
static uint8_t s_pending;
static uint32_t s_frame_ms;
static uint32_t s_frame_schedule_ms;
static uint32_t s_reactive_ms;
static uint32_t s_pressed_ms[HE36_LED_KEY_COUNT];
static uint8_t s_pressed[HE36_LED_KEY_COUNT];
static uint8_t s_press_valid[HE36_LED_KEY_COUNT];
static uint8_t s_last_key = HE36_LED_KEY_COUNT;
static uint8_t s_effects_ready;
static uint8_t s_active_fx;
static uint8_t s_gauge_key;
static uint16_t s_gauge_peak;

static unsigned preset_slot(uint8_t mode)
{
    return mode == HE36_RGB_OFF ? HE36_RGB_KEY_PRESETS - 1u : mode;
}

static int mode_valid(uint8_t zone, uint8_t mode)
{
    return mode == HE36_RGB_CUSTOM || mode == HE36_RGB_OFF ||
        (zone == RGB_KEYS ? mode <= HE36_RGB_WAVEBAND :
         mode == HE36_RGB_STATIC || mode == HE36_RGB_BREATHING ||
         mode == HE36_RGB_SPECTRUM || mode == HE36_RGB_WAVES ||
         mode == HE36_RGB_PALETTE_CYCLE);
}

static int rainbow_allowed(uint8_t zone, uint8_t mode)
{
    return zone == RGB_KEYS && mode >= HE36_RGB_STAIRS && mode <= HE36_RGB_WAVEBAND &&
        mode != HE36_RGB_STATIC && mode != HE36_RGB_FLOWERS;
}

static int settings_valid(uint8_t zone, const he36_rgb_settings_t *effect)
{
    const unsigned max_speed = zone == RGB_BAR ? HE36_RGB_SPEED_HALF_STEP : 5u;
    return mode_valid(zone, effect->mode) && effect->speed >= 1u && effect->speed <= max_speed &&
        effect->flags <= (rainbow_allowed(zone, effect->mode) ? 3u : HE36_RGB_REVERSE) &&
        effect->dim <= 100u &&
        effect->color.r <= HE36_LED_CHANNEL_CAP && effect->color.g <= HE36_LED_CHANNEL_CAP &&
        effect->color.b <= HE36_LED_CHANNEL_CAP;
}

static uint8_t current_mode(uint8_t zone)
{
    const he36_rgb_settings_t *effect = &s_palette.effects[s_active_profile][zone];
    /* Fn always uses stored colors. Skip rendering fully dimmed effects. */
    if (s_active_layer || !s_effects_ready) {
        return HE36_RGB_CUSTOM;
    }
    return effect->dim == 100u ? HE36_RGB_OFF : effect->mode;
}

static he36_led_rgb_t set_brightness(he36_led_rgb_t color, unsigned dim)
{
    const unsigned level = 100u - dim;
    return (he36_led_rgb_t){
        (uint8_t)((color.r * level + 50u) / 100u),
        (uint8_t)((color.g * level + 50u) / 100u),
        (uint8_t)((color.b * level + 50u) / 100u),
    };
}

static he36_led_rgb_t bar_color(uint8_t profile, uint8_t layer, uint8_t index)
{
    if (layer && (s_palette.fn_bar_mask[profile][layer - 1u] & (1u << index))) {
        return s_palette.fn_bar[profile][layer - 1u][index];
    }
    return s_palette.bar[profile][index];
}

static void set_bar_color(uint8_t profile, uint8_t layer, uint8_t index, const uint8_t *rgb)
{
    if (!layer) {
        set_color(&s_palette.bar[profile][index], rgb);
        return;
    }
    uint8_t *mask = &s_palette.fn_bar_mask[profile][layer - 1u];
    const uint8_t bit = (uint8_t)(1u << index);
#ifdef HE36_PERSISTENT_SETTINGS
    if (!(*mask & bit)) {
        he36_settings_changed();
    }
#endif
    *mask |= bit;
    set_color(&s_palette.fn_bar[profile][layer - 1u][index], rgb);
}

/* Discard work started under an older profile, layer or effect setting. */
static uint8_t refresh_zone(uint8_t zone)
{
    if (s_render_zone == zone) {
        s_render_zone = RGB_IDLE;
    }
    const uint8_t mode = current_mode(zone);
    const uint8_t bit = (uint8_t)(1u << zone);
    s_pending &= (uint8_t)~bit;
    if (mode != HE36_RGB_CUSTOM && mode != HE36_RGB_OFF) {
        s_pending |= bit;
    }
    return mode;
}

static unsigned reactive_mode(uint8_t mode)
{
    return mode == HE36_RGB_RIPPLES || mode == HE36_RGB_LIT_RIPPLES ||
        mode == HE36_RGB_SINGLE_POINT || mode == HE36_RGB_PIANO;
}

static void sample_presses(uint32_t now)
{
    if (now == s_reactive_ms) {
        return;
    }
    s_reactive_ms = now;
    for (unsigned key = 0u; key < HE36_LED_KEY_COUNT; ++key) {
        const uint8_t down = key_matrix[key].is_pressed;
        if (down && !s_pressed[key]) {
            s_pressed_ms[key] = now;
            s_press_valid[key] = 1u;
            s_last_key = (uint8_t)key;
        } else if ((uint32_t)(now - s_pressed_ms[key]) >= RGB_PRESS_TIMEOUT_MS) {
            s_press_valid[key] = 0u;
        }
        s_pressed[key] = down;
    }
}

static uint16_t press_age(uint8_t key, uint32_t frame)
{
    if (key < HE36_LED_KEY_COUNT && s_press_valid[key]) {
        const uint32_t age = frame - s_pressed_ms[key];
        if (age < RGB_PRESS_TIMEOUT_MS) {
            return (uint16_t)age;
        }
    }
    return UINT16_MAX;
}

static void render_task(uint32_t now)
{
    const uint8_t keys = current_mode(RGB_KEYS);
    const uint8_t bar = current_mode(RGB_BAR);
    if (reactive_mode(keys)) {
        sample_presses(now);
    }

    if (s_render_zone == RGB_IDLE && !s_pending &&
        (uint32_t)(now - s_frame_schedule_ms) >= RGB_FRAME_MS) {
        s_frame_schedule_ms = now;
        if (s_active_fx ||
            (keys != HE36_RGB_CUSTOM && keys != HE36_RGB_OFF && keys != HE36_RGB_STATIC &&
            (keys != HE36_RGB_STAIRS ||
             (s_palette.effects[s_active_profile][RGB_KEYS].flags & HE36_RGB_RAINBOW)))) {
            s_pending |= 1u << RGB_KEYS;
        }
        if (bar != HE36_RGB_CUSTOM && bar != HE36_RGB_OFF && bar != HE36_RGB_STATIC) {
            s_pending |= 1u << RGB_BAR;
        }
    }
    if (s_render_zone == RGB_IDLE) {
        if (!s_pending) {
            return;
        }
        s_render_zone = (s_pending & (1u << RGB_KEYS)) ? RGB_KEYS : RGB_BAR;
        s_pending &= (uint8_t)~(1u << s_render_zone);
        s_frame_ms = now;
        s_render_index = 0u;
        if (s_render_zone == RGB_KEYS && s_active_fx == HE36_RGB_FX_GAUGE) {
            s_gauge_key = 0u;
            s_gauge_peak = 0u;
        }
    }

    const uint8_t zone = s_render_zone;
    if (zone == RGB_KEYS && s_active_fx == HE36_RGB_FX_GAUGE &&
        s_gauge_key < HE36_LED_KEY_COUNT) {
        /* Spread the peak search across polls just like pixel rendering. */
        s_gauge_peak = he36_rgb_fx_peak(s_gauge_peak, s_gauge_key++);
        return;
    }
    const unsigned i = s_render_index;
    const he36_rgb_settings_t *effect = &s_palette.effects[s_active_profile][zone];
    he36_rgb_pixel_t pixel = {
        .index = (uint8_t)i,
        .age = UINT16_MAX,
        .origin_age = UINT16_MAX,
    };
    if (zone == RGB_KEYS) {
        const uint8_t key = he36_led_key_order[i];
        pixel.x = s_positions[key][0];
        pixel.y = s_positions[key][1];
        if (reactive_mode(keys)) {
            pixel.held = s_pressed[key];
            pixel.age = press_age(key, s_frame_ms);
            pixel.origin_age = press_age(s_last_key, s_frame_ms);
            if (pixel.origin_age != UINT16_MAX) {
                pixel.origin_x = s_positions[s_last_key][0];
                pixel.origin_y = s_positions[s_last_key][1];
            }
        }
    } else {
        pixel.x = (uint8_t)(255u * i / (HE36_LED_BAR_COUNT - 1u));
    }
    he36_led_rgb_t base = {0u, 0u, 0u};
    if (zone == RGB_KEYS && keys == HE36_RGB_CUSTOM) {
        base = key_color(s_active_profile, s_active_layer, he36_led_key_order[i]);
    } else if (zone != RGB_KEYS || keys != HE36_RGB_OFF) {
        base = he36_rgb_effect(effect, &pixel, s_frame_ms);
    }
    if (zone == RGB_KEYS && s_active_fx) {
        base = he36_rgb_fx(s_active_fx, he36_led_key_order[i], s_gauge_peak, base);
    }
    s_frame[i] = set_brightness(base, effect->dim);

    /* One pixel per call. DMA encoding also yields between pixels. */
    if (++s_render_index == (zone == RGB_KEYS ? HE36_LED_KEY_COUNT : HE36_LED_BAR_COUNT)) {
        if (zone == RGB_KEYS) {
            he36_led_set_keys(s_frame, HE36_LED_KEY_COUNT);
            he36_led_show_keys();
        } else {
            he36_led_set_bar(s_frame, HE36_LED_BAR_COUNT);
            he36_led_show_bar();
        }
        s_render_zone = RGB_IDLE;
    }
}
#endif

static void apply_keys(void)
{
    he36_led_rgb_t chain[HE36_LED_KEY_COUNT];
#ifdef HE36_RGB_EFFECTS
    const uint8_t mode = refresh_zone(RGB_KEYS);
    s_active_fx = HE36_RGB_FX_OFF;
    if (s_effects_ready && !s_active_layer &&
        s_palette.effects[s_active_profile][RGB_KEYS].dim < 100u) {
        s_active_fx = s_palette.fx[s_active_profile][preset_slot(mode)];
    }
    if (s_active_fx) {
        s_pending |= 1u << RGB_KEYS;
        return;
    }
    if (mode != HE36_RGB_CUSTOM && mode != HE36_RGB_OFF) {
        return;
    }
    const unsigned dim = mode == HE36_RGB_OFF ? 100u : s_palette.effects[s_active_profile][RGB_KEYS].dim;
#endif

    for (unsigned i = 0; i < HE36_LED_KEY_COUNT; i++) {
        const uint8_t key = he36_led_key_order[i];
        chain[i] = key < HE36_LED_KEY_COUNT
            ? key_color(s_active_profile, s_active_layer, key)
            : (he36_led_rgb_t){0u, 0u, 0u};
#ifdef HE36_RGB_EFFECTS
        chain[i] = set_brightness(chain[i], dim);
#endif
    }
    he36_led_set_keys(chain, HE36_LED_KEY_COUNT);
    he36_led_show_keys();
}

static void apply_bar(void)
{
#ifdef HE36_RGB_EFFECTS
    const uint8_t mode = refresh_zone(RGB_BAR);
    if (mode != HE36_RGB_CUSTOM && mode != HE36_RGB_OFF) {
        return;
    }
    const unsigned dim = mode == HE36_RGB_OFF ? 100u : s_palette.effects[s_active_profile][RGB_BAR].dim;
    he36_led_rgb_t chain[HE36_LED_BAR_COUNT];
    for (uint8_t i = 0u; i < HE36_LED_BAR_COUNT; ++i) {
        chain[i] = set_brightness(bar_color(s_active_profile, s_active_layer, i), dim);
    }
    he36_led_set_bar(chain, HE36_LED_BAR_COUNT);
#else
    he36_led_set_bar(s_palette.bar[s_active_profile], HE36_LED_BAR_COUNT);
#endif
    he36_led_show_bar();
}

void he36_led_config_init(uint8_t initial_profile)
{
    const he36_led_rgb_t key_default = {24u, 24u, 24u};
    const he36_led_rgb_t bar_default = {HE36_LED_CHANNEL_CAP, 0u, 0u};

#ifdef HE36_PERSISTENT_SETTINGS
    if (!s_palette_loaded)
#endif
    {
        memset(&s_palette, 0, sizeof(s_palette));
        for (unsigned p = 0; p < HE36_LED_CONFIG_PROFILES; p++) {
            for (unsigned key = 0; key < HE36_LED_KEY_COUNT; key++) {
                s_palette.keys[p][key] = key_default;
            }
            for (unsigned led = 0; led < HE36_LED_BAR_COUNT; led++) {
                s_palette.bar[p][led] = bar_default;
            }
        }
    }
#ifdef HE36_RGB_EFFECTS
    s_effects_ready = he36_rgb_ready() != 0;
    s_render_zone = RGB_IDLE;
    s_pending = 0u;
    s_last_key = HE36_LED_KEY_COUNT;
    s_active_layer = 0u;
    memset(s_pressed, 0, sizeof(s_pressed));
    memset(s_press_valid, 0, sizeof(s_press_valid));
    for (unsigned p = 0; p < HE36_LED_CONFIG_PROFILES; ++p) {
        for (unsigned i = 0; i < HE36_RGB_KEY_PRESETS; ++i) {
            if (s_palette.fx[p][i] >= HE36_RGB_FX_COUNT) {
                s_palette.fx[p][i] = HE36_RGB_FX_OFF;
            }
        }
        for (uint8_t zone = RGB_KEYS; zone < RGB_IDLE; ++zone) {
            he36_rgb_settings_t *effect = &s_palette.effects[p][zone];
            if (!settings_valid(zone, effect)) {
                *effect = (he36_rgb_settings_t){
                    .speed = 3u,
                    .color = {HE36_LED_CHANNEL_CAP, HE36_LED_CHANNEL_CAP, HE36_LED_CHANNEL_CAP},
                };
            }
        }
    }
#endif
    s_active_profile = initial_profile < HE36_LED_CONFIG_PROFILES
        ? initial_profile : 0u;
    s_initialized = 1u;
    apply_keys();
    apply_bar();
}

void he36_led_config_task(uint8_t profile, uint8_t layer)
{
    if (!s_initialized || profile >= HE36_LED_CONFIG_PROFILES || layer > HE36_FN_LAYERS) {
        return;
    }
    if (profile != s_active_profile || layer != s_active_layer) {
        const int profile_changed = profile != s_active_profile;
        s_active_profile = profile;
        s_active_layer = layer;
        apply_keys();
#ifdef HE36_RGB_EFFECTS
        if (profile_changed) {
            s_last_key = HE36_LED_KEY_COUNT;
            memset(s_pressed, 0, sizeof(s_pressed));
            memset(s_press_valid, 0, sizeof(s_press_valid));
        }
        apply_bar();
#else
        if (profile_changed) {
            apply_bar();
        }
#endif
    }
#ifdef HE36_RGB_EFFECTS
    render_task(he36_millis());
#endif
}

int he36_led_config_get_keys(uint8_t profile, uint8_t layer, uint8_t offset, uint8_t count,
                             uint8_t *rgb)
{
    if (!s_initialized || rgb == NULL || profile >= HE36_LED_CONFIG_PROFILES || layer > HE36_FN_LAYERS ||
        !range_ok(offset, count, HE36_LED_KEY_COUNT)) {
        return 0;
    }
    for (unsigned i = 0; i < count; i++) {
        const he36_led_rgb_t color = key_color(profile, layer, offset + i);
        rgb[3u * i] = color.r;
        rgb[3u * i + 1u] = color.g;
        rgb[3u * i + 2u] = color.b;
    }
    return 1;
}

int he36_led_config_set_keys(uint8_t profile, uint8_t layer, uint8_t offset, uint8_t count,
                             const uint8_t *rgb)
{
    if (!s_initialized || rgb == NULL || profile >= HE36_LED_CONFIG_PROFILES || layer > HE36_FN_LAYERS ||
        !range_ok(offset, count, HE36_LED_KEY_COUNT)) {
        return 0;
    }
    for (unsigned i = 0; i < count; i++) {
        const uint8_t key = offset + i;
        if (layer == 0u) {
            set_color(&s_palette.keys[profile][key], &rgb[3u * i]);
        } else {
            uint8_t *mask = &s_palette.fn_mask[profile][layer - 1u][key / 8u];
            const uint8_t bit = (uint8_t)(1u << (key % 8u));
#ifdef HE36_PERSISTENT_SETTINGS
            if (!(*mask & bit)) {
                he36_settings_changed();
            }
#endif
            *mask |= bit;
            set_color(&s_palette.fn_keys[profile][layer - 1u][key], &rgb[3u * i]);
        }
    }
    if (profile == s_active_profile && (layer == 0u || layer == s_active_layer)) {
        apply_keys();
    }
    return 1;
}

int he36_led_config_get_bar(uint8_t profile, uint8_t layer, uint8_t offset, uint8_t count,
                            uint8_t *rgb)
{
    if (!s_initialized || rgb == NULL || profile >= HE36_LED_CONFIG_PROFILES ||
        layer > HE36_BAR_FN_LAYERS || !range_ok(offset, count, HE36_LED_BAR_COUNT)) {
        return 0;
    }
    for (unsigned i = 0; i < count; i++) {
#ifdef HE36_RGB_EFFECTS
        const he36_led_rgb_t color = bar_color(profile, layer, offset + i);
#else
        const he36_led_rgb_t color = s_palette.bar[profile][offset + i];
#endif
        rgb[3u * i] = color.r;
        rgb[3u * i + 1u] = color.g;
        rgb[3u * i + 2u] = color.b;
    }
    return 1;
}

int he36_led_config_set_bar(uint8_t profile, uint8_t layer, uint8_t offset, uint8_t count,
                            const uint8_t *rgb)
{
    if (!s_initialized || rgb == NULL || profile >= HE36_LED_CONFIG_PROFILES ||
        layer > HE36_BAR_FN_LAYERS || !range_ok(offset, count, HE36_LED_BAR_COUNT)) {
        return 0;
    }
    for (unsigned i = 0; i < count; i++) {
#ifdef HE36_RGB_EFFECTS
        set_bar_color(profile, layer, offset + i, &rgb[3u * i]);
#else
        set_color(&s_palette.bar[profile][offset + i], &rgb[3u * i]);
#endif
    }
    if (profile == s_active_profile && (!layer || layer == s_active_layer)) {
        apply_bar();
    }
    return 1;
}

#ifdef HE36_RGB_EFFECTS
static void effect_command(const uint8_t *request, uint8_t *response)
{
    const uint8_t profile = request[1];
    const uint8_t zone = request[2];
    const uint8_t operation = request[3];
    response[1] = HE36_LED_STATUS_BAD_RANGE;
    if (profile >= HE36_LED_CONFIG_PROFILES || zone >= RGB_IDLE || operation > 1u) {
        return;
    }
    he36_rgb_settings_t *target = &s_palette.effects[profile][zone];
    if (operation == 1u) {
        const uint8_t fx_command = request[12];
        if (request[6] > 1u || request[7] > 100u || request[11] > 1u ||
            fx_command > HE36_RGB_FX_COUNT || (zone == RGB_BAR && fx_command)) {
            return;
        }
        const he36_rgb_settings_t next = {
            .mode = request[4], .speed = request[5],
            .flags = request[6] | (request[11] ? HE36_RGB_RAINBOW : 0u),
            .dim = (uint8_t)(100u - request[7]),
            .color = {request[8], request[9], request[10]},
        };
        if (!settings_valid(zone, &next)) {
            return;
        }
        uint8_t *fx = zone == RGB_KEYS ? &s_palette.fx[profile][preset_slot(next.mode)] : NULL;
        /* A zero command is padding from earlier configurators. */
        if (memcmp(target, &next, sizeof(next)) != 0 ||
            (fx_command && *fx != fx_command - 1u)) {
            *target = next;
            if (fx_command) {
                *fx = fx_command - 1u;
            }
#ifdef HE36_PERSISTENT_SETTINGS
            he36_settings_changed();
#endif
            if (profile == s_active_profile) {
                if (zone == RGB_KEYS) {
                    apply_keys();
                } else {
                    apply_bar();
                }
            }
        }
    }
    response[1] = HE36_LED_STATUS_OK;
    response[2] = profile;
    response[3] = zone;
    response[4] = target->mode;
    response[5] = target->speed;
    response[6] = target->flags & HE36_RGB_REVERSE;
    response[7] = 100u - target->dim;
    response[8] = target->color.r;
    response[9] = target->color.g;
    response[10] = target->color.b;
    response[11] = s_effects_ready;
    response[12] = (target->flags & HE36_RGB_RAINBOW) != 0u;
    if (zone == RGB_KEYS) {
        memcpy(response + 13u, s_palette.fx[profile], HE36_RGB_KEY_PRESETS);
    }
}

static int valid_name(const uint8_t *data, unsigned length)
{
    for (unsigned i = 0; i < length;) {
        const uint8_t lead = data[i++];
        if (lead >= 0x20u && lead < 0x7fu) {
            continue;
        }
        if (lead < 0xc2u || lead > 0xf4u) {
            return 0;
        }
        unsigned extra = lead < 0xe0u ? 1u : lead < 0xf0u ? 2u : 3u;
        if (extra > length - i) {
            return 0;
        }
        const uint8_t next = data[i];
        if ((lead == 0xe0u && next < 0xa0u) || (lead == 0xedu && next >= 0xa0u) ||
            (lead == 0xf0u && next < 0x90u) || (lead == 0xf4u && next >= 0x90u)) {
            return 0;
        }
        for (; extra; --extra) {
            if ((data[i++] & 0xc0u) != 0x80u) {
                return 0;
            }
        }
    }
    return 1;
}

void he36_profile_name_command(const uint8_t request[64], uint8_t response[64])
{
    const uint8_t profile = request[1];
    const uint8_t operation = request[2];
    unsigned length = request[3];
    memset(response, 0, 64u);
    response[0] = HE36_COMMAND_PROFILE_NAME;
    response[1] = HE36_LED_STATUS_BAD_RANGE;
    if (profile >= HE36_LED_CONFIG_PROFILES || operation > 1u ||
        (operation && (length > HE36_PROFILE_NAME_BYTES || !valid_name(request + 4, length)))) {
        return;
    }
    uint8_t *name = s_palette.names[profile];
    if (operation && (memcmp(name, request + 4, length) != 0 || name[length])) {
        memset(name, 0, HE36_PROFILE_NAME_BYTES + 1u);
        memcpy(name, request + 4, length);
#ifdef HE36_PERSISTENT_SETTINGS
        he36_settings_changed();
#endif
    }
    for (length = 0; length < HE36_PROFILE_NAME_BYTES && name[length]; ++length) {}
    response[1] = HE36_LED_STATUS_OK;
    response[2] = profile;
    response[3] = (uint8_t)length;
    memcpy(response + 4, name, length);
}

void he36_profile_clear_name(uint8_t profile)
{
    if (profile < HE36_LED_CONFIG_PROFILES && s_palette.names[profile][0]) {
        memset(s_palette.names[profile], 0, sizeof(s_palette.names[profile]));
#ifdef HE36_PERSISTENT_SETTINGS
        he36_settings_changed();
#endif
    }
}
#endif

int he36_led_config_process(const uint8_t request[HE36_LED_REPORT_SIZE],
                            uint8_t response[HE36_LED_REPORT_SIZE])
{
    if (request == NULL || response == NULL) {
        return 0;
    }
    const uint8_t command = request[0];
    const uint8_t profile = request[1] & 0x0Fu;
    const uint8_t layer = request[1] >> 4;
    const uint8_t offset = request[2];
    const uint8_t count = request[3];
    uint8_t status = HE36_LED_STATUS_BAD_REQUEST;

    memset(response, 0, HE36_LED_REPORT_SIZE);
    response[0] = command;
#ifdef HE36_RGB_EFFECTS
    if (command == HE36_COMMAND_RGB_EFFECT) {
        if (s_initialized) {
            effect_command(request, response);
        } else {
            response[1] = HE36_LED_STATUS_DISABLED;
        }
        return 1;
    }
#endif
    if (!s_initialized) {
        status = HE36_LED_STATUS_DISABLED;
    } else if (command == HE36_COMMAND_MOUSE_SPEED) {
        if (profile >= HE36_LED_CONFIG_PROFILES || layer || offset > 1u ||
            (offset == 1u && (!count || count > HE36_MOUSE_SPEED_MAX))) {
            response[1] = HE36_LED_STATUS_BAD_RANGE;
            return 1;
        }
        if (offset == 1u && count != he36_mouse_speed(profile)) {
            s_palette.mouse_speed[profile] = count;
#ifdef HE36_PERSISTENT_SETTINGS
            he36_settings_changed();
#endif
        }
        response[1] = HE36_LED_STATUS_OK;
        response[2] = profile;
        response[3] = he36_mouse_speed(profile);
        return 1;
    } else if (command == HE36_COMMAND_GET_LED_KEYS ||
               command == HE36_COMMAND_GET_LED_BAR) {
        const uint8_t limit = command == HE36_COMMAND_GET_LED_KEYS
            ? HE36_LED_KEY_COUNT : HE36_LED_BAR_COUNT;
        if (profile >= HE36_LED_CONFIG_PROFILES || layer > HE36_FN_LAYERS ||
            (command == HE36_COMMAND_GET_LED_BAR && layer > HE36_BAR_FN_LAYERS) ||
            !range_ok(offset, count, limit) || count > HE36_LED_CONFIG_GET_MAX) {
            status = HE36_LED_STATUS_BAD_RANGE;
        } else {
            int const ok = command == HE36_COMMAND_GET_LED_KEYS
                ? he36_led_config_get_keys(profile, layer, offset, count, &response[5])
                : he36_led_config_get_bar(profile, layer, offset, count, &response[5]);
            status = ok ? HE36_LED_STATUS_OK : HE36_LED_STATUS_BAD_RANGE;
        }
    } else if (command == HE36_COMMAND_SET_LED_KEYS ||
               command == HE36_COMMAND_SET_LED_BAR) {
        const uint8_t limit = command == HE36_COMMAND_SET_LED_KEYS
            ? HE36_LED_KEY_COUNT : HE36_LED_BAR_COUNT;
        if (profile >= HE36_LED_CONFIG_PROFILES || layer > HE36_FN_LAYERS ||
            (command == HE36_COMMAND_SET_LED_BAR && layer > HE36_BAR_FN_LAYERS) ||
            !range_ok(offset, count, limit) || count > HE36_LED_CONFIG_SET_MAX) {
            status = HE36_LED_STATUS_BAD_RANGE;
        } else {
            int const ok = command == HE36_COMMAND_SET_LED_KEYS
                ? he36_led_config_set_keys(profile, layer, offset, count, &request[4])
                : he36_led_config_set_bar(profile, layer, offset, count, &request[4]);
            status = ok ? HE36_LED_STATUS_OK : HE36_LED_STATUS_BAD_RANGE;
        }
    }

    response[1] = status;
    response[2] = request[1];
    response[3] = offset;
    response[4] = count;
    return command >= HE36_COMMAND_GET_LED_KEYS &&
           command <= HE36_COMMAND_SET_LED_BAR;
}
