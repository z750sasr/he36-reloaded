/* HE36 per-profile color palettes and raw-HID service. */
#include "he36_led_config.h"

#include <stddef.h>
#include <string.h>

#include "he36_led_map.h"
#include "he36_sensor.h"
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 3
#include "hid.h"
#endif
#ifdef HE36_PERSISTENT_SETTINGS
#include "he36_settings.h"
#endif
#if defined(HE36_RGB_EFFECTS) && defined(HE36_PERSISTENT_SETTINGS)
#include "eeconfig.h"
#endif

#ifdef HE36_RGB_EFFECTS
#include "he36_platform.h"
#include "he36_rgb_geometry.h"
#include "matrix.h"
#ifdef HE36_PER_KEY_CALIBRATION
#include "he36_calibration.h"
#endif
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

#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 3
typedef struct {
    uint8_t version;
    uint8_t flags;
    uint8_t zone;
    uint8_t lamp; /* Formerly reserved and zero. Explicit opt-in only. */
    uint8_t seconds_le[4];
} lighting_policy_t;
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
#if defined(HE36_RGB_EFFECTS) && defined(HE36_PERSISTENT_SETTINGS)
#ifdef HE36_RGB_BRIGHTNESS_EXPERIMENT
    uint8_t rgb_cap_steps; /* Previously the zero-filled ADC alignment byte. */
#else
    uint8_t adc_tuning_padding[HE36_LED_PRE_TUNING_PALETTE_PADDING];
#endif
    he36_adc_tuning_t adc_tuning;
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 5
    lighting_policy_t lighting_policy;
    uint8_t caps_color_version;
    he36_led_rgb_t caps_color;
#endif
#endif
} s_palette;
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 5
_Static_assert(sizeof(lighting_policy_t) == HE36_LIGHTING_POLICY_SIZE &&
    offsetof(lighting_policy_t, seconds_le) == 4u &&
    offsetof(__typeof__(s_palette), lighting_policy) == HE36_LED_ADC_TUNING_PREFIX_SIZE,
    "lighting policy must extend the existing palette");
_Static_assert(sizeof(he36_led_rgb_t) + sizeof(uint8_t) == HE36_LED_CAPS_COLOR_SIZE &&
    offsetof(__typeof__(s_palette), caps_color_version) == HE36_LED_LIGHTING_PREFIX_SIZE &&
    offsetof(__typeof__(s_palette), caps_color) == HE36_LED_LIGHTING_PREFIX_SIZE + 1u,
    "Caps Lock color must extend the lighting policy");
#endif
#ifdef HE36_RGB_BRIGHTNESS_EXPERIMENT
_Static_assert(HE36_LED_PRE_TUNING_PALETTE_PADDING == 1u &&
    offsetof(__typeof__(s_palette), rgb_cap_steps) == HE36_LED_PRE_TUNING_PALETTE_SIZE,
    "brightness must occupy the existing palette alignment byte");
#define RGB_CAPS_TAG 0xA0u
#endif
_Static_assert(sizeof(s_palette) == HE36_LED_PALETTE_SIZE, "palette layout changed");
_Static_assert(offsetof(__typeof__(s_palette), fn_keys) == HE36_LED_CONFIG_PROFILES * HE36_LED_BASE_BYTES,
               "base palette prefix changed");
#ifdef HE36_RGB_EFFECTS
_Static_assert(offsetof(__typeof__(s_palette), effects) == HE36_LED_CONFIG_PROFILES * HE36_LED_LAYER_BYTES,
               "Foundation palette prefix changed");
#if defined(HE36_RGB_EFFECTS) && defined(HE36_PERSISTENT_SETTINGS)
_Static_assert(offsetof(__typeof__(s_palette), adc_tuning) == HE36_LED_ADC_TUNING_OFFSET,
               "previous palette prefix changed");
#endif
_Static_assert(sizeof(he36_rgb_settings_t) == 7u, "saved effect layout changed");
_Static_assert(offsetof(__typeof__(s_palette), fx) == HE36_LED_NAMED_PALETTE_SIZE,
               "previous named palette prefix changed");

/* The journal has already zero-filled any missing suffix. Expand the
 * structure-of-arrays in reverse order so unread source bytes survive each
 * move. No full palette need ever live on the stack. */
static void expand_palette(unsigned old_count)
{
    uint8_t *const base = (uint8_t *)&s_palette;
    const unsigned count = HE36_LED_CONFIG_PROFILES;
    const unsigned tail = HE36_LED_PRE_TUNING_PALETTE_SIZE;
    if (old_count == HE36_LED_FIVE_PROFILES) {
        /* Includes the brightness byte, ADC, lighting policy and Caps color
         * when present. Both odd profile counts have one alignment byte. */
        memmove(base + tail, base + HE36_LED_FIVE_PRE_TUNING_SIZE,
                sizeof(s_palette) - tail);
    } else {
        memset(base + tail, 0, sizeof(s_palette) - tail);
    }

#define EXPAND(field) do { \
        const unsigned start = offsetof(__typeof__(s_palette), field); \
        const unsigned bytes = old_count * sizeof(s_palette.field[0]); \
        memmove(base + start, base + start / count * old_count, bytes); \
        memset(base + start + bytes, 0, sizeof(s_palette.field) - bytes); \
    } while (0)
    if (old_count == HE36_LED_FIVE_PROFILES) {
        EXPAND(fx);
        EXPAND(names);
    } else {
        memset(s_palette.fx, 0, sizeof(s_palette.fx));
        memset(s_palette.names, 0, sizeof(s_palette.names));
    }
    EXPAND(fn_bar_mask);
    EXPAND(fn_bar);
    EXPAND(effects);
    EXPAND(mouse_speed);
    EXPAND(fn_mask);
    EXPAND(fn_keys);
    EXPAND(bar);
    EXPAND(keys);
#undef EXPAND

    for (unsigned p = old_count; p < count; ++p) {
        for (unsigned key = 0; key < HE36_LED_KEY_COUNT; ++key)
            s_palette.keys[p][key] = (he36_led_rgb_t){24u, 24u, 24u};
        for (unsigned led = 0; led < HE36_LED_BAR_COUNT; ++led)
            s_palette.bar[p][led] = (he36_led_rgb_t){HE36_LED_CHANNEL_CAP, 0u, 0u};
    }
}

void he36_led_config_migrate_palette(void)
{
    expand_palette(HE36_LED_LEGACY_PROFILES);
}

#ifdef HE36_SEVEN_PROFILES
void he36_led_config_migrate_five(void)
{
    expand_palette(HE36_LED_FIVE_PROFILES);
}
#endif
#endif
#undef PALETTE_FIELDS

he36_adc_tuning_t he36_adc_tuning_fixed_diagnostic(void)
{
    return (he36_adc_tuning_t){
        .sample_code = 1u,
        .reserved = 0u,
        .settle_us = 12u,
    };
}

he36_adc_tuning_t he36_adc_tuning_get(void)
{
#if defined(HE36_RGB_EFFECTS) && defined(HE36_PERSISTENT_SETTINGS)
    const he36_adc_tuning_t tuning = s_palette.adc_tuning;
    if (tuning.sample_code <= HE36_ADC_TUNING_MAX_SAMPLE_CODE &&
        tuning.settle_us >= HE36_ADC_TUNING_MIN_SETTLE_US &&
        tuning.settle_us <= HE36_ADC_TUNING_MAX_SETTLE_US) {
        return tuning;
    }
#endif
    return (he36_adc_tuning_t){
        .sample_code = HE36_SENSOR_ADC_SAMPLE_CODE,
        .reserved = 0u,
        .settle_us = HE36_SENSOR_SETTLE_US,
    };
}

#if defined(HE36_RGB_EFFECTS) && defined(HE36_PERSISTENT_SETTINGS)
void he36_adc_tuning_init(void)
{
    const he36_adc_tuning_t tuning = s_palette.adc_tuning;
    if (tuning.sample_code > HE36_ADC_TUNING_MAX_SAMPLE_CODE ||
        tuning.settle_us < HE36_ADC_TUNING_MIN_SETTLE_US ||
        tuning.settle_us > HE36_ADC_TUNING_MAX_SETTLE_US) {
        s_palette.adc_tuning = (he36_adc_tuning_t){
            .sample_code = HE36_SENSOR_ADC_SAMPLE_CODE,
            .reserved = 0u,
            .settle_us = HE36_SENSOR_SETTLE_US,
        };
        he36_settings_changed();
    }
}
#endif

int he36_adc_tuning_set(uint8_t sample_code, uint16_t settle_us)
{
#if defined(HE36_RGB_EFFECTS) && defined(HE36_PERSISTENT_SETTINGS)
    if (sample_code > HE36_ADC_TUNING_MAX_SAMPLE_CODE ||
        settle_us < HE36_ADC_TUNING_MIN_SETTLE_US ||
        settle_us > HE36_ADC_TUNING_MAX_SETTLE_US) {
        return 0;
    }
    const he36_adc_tuning_t next = {
        .sample_code = sample_code,
        .reserved = 0u,
        .settle_us = settle_us,
    };
    if (s_palette.adc_tuning.sample_code != next.sample_code ||
        s_palette.adc_tuning.settle_us != next.settle_us) {
        s_palette.adc_tuning = next;
        he36_settings_changed();
    }
    return 1;
#else
    (void)sample_code;
    (void)settle_us;
    return 0;
#endif
}

int he36_adc_tuning_process(const uint8_t request[64], uint8_t response[64])
{
    if (request == NULL || response == NULL || request[0] != HE36_COMMAND_ADC_TUNING) {
        return 0;
    }
    memset(response, 0, 64u);
    response[0] = HE36_COMMAND_ADC_TUNING;
    const uint8_t operation = request[1];
    if (operation > 1u) {
        response[1] = 1u;
        return 1;
    }
    if (operation == 0u &&
        (request[2] != 0u || request[3] != 0u || request[4] != 0u)) {
        response[1] = 1u;
        return 1;
    }
    if (operation == 1u) {
        const uint16_t settle_us = (uint16_t)request[3] | ((uint16_t)request[4] << 8);
        if (!he36_adc_tuning_set(request[2], settle_us)) {
            response[1] = 1u;
            return 1;
        }
    }
    const he36_adc_tuning_t tuning = he36_adc_tuning_get();
    response[1] = HE36_LED_STATUS_OK;
    response[2] = operation;
    response[3] = tuning.sample_code;
    response[4] = (uint8_t)tuning.settle_us;
    response[5] = (uint8_t)(tuning.settle_us >> 8);
    return 1;
}

#ifdef HE36_PERSISTENT_SETTINGS
static int s_palette_loaded;

void *he36_led_config_palette(void) { return &s_palette; }
void he36_led_config_palette_loaded(void) { s_palette_loaded = 1; }
#endif

static uint8_t s_active_profile;
static uint8_t s_active_layer;
static uint8_t s_initialized;
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 3
enum {
    LIGHTING_VERSION = 1u,
    LIGHTING_APPLY = 1u,
    LIGHTING_APPLY_COLOR = 2u,
    LIGHTING_APPLY_LAMP = 3u,
    LIGHTING_COLOR_AVAILABLE = 0x10u,
    LIGHTING_LAMP_AVAILABLE = 0x20u,
    LIGHTING_COLOR_VERSION = 1u,
    LIGHTING_CAPS_ENABLED = 1u,
    LIGHTING_KEYS_ONLY = 0u,
    LIGHTING_BOTH_ZONES = 1u,
    LIGHTING_TIMEOUT_MAX = 86400u,
};
#if HE36_COMPAT_STAGE >= 5
#define s_lighting (s_palette.lighting_policy)
#define LIGHTING_MAX_OPERATION LIGHTING_APPLY_LAMP
static bool s_lamp_only;

bool he36_lighting_lamp_enabled(void)
{
    return s_initialized && s_lighting.lamp == 1u;
}

bool he36_lighting_update_power(bool usb_active)
{
    /* The HID layer retains the last Caps report for resume. It should
     * not overwrite an effect while only the lamp is active. */
    s_lamp_only = !usb_active && he36_lighting_lamp_enabled();
    return usb_active || s_lamp_only;
}

static bool caps_color_valid(he36_led_rgb_t color)
{
    return color.r <= HE36_LED_CHANNEL_CAP && color.g <= HE36_LED_CHANNEL_CAP &&
           color.b <= HE36_LED_CHANNEL_CAP;
}
#else
#define LIGHTING_MAX_OPERATION LIGHTING_APPLY
static lighting_policy_t s_lighting = {.version = LIGHTING_VERSION};
#endif

static const he36_led_rgb_t default_caps_color = {
    HE36_LED_CHANNEL_CAP, HE36_LED_CHANNEL_CAP, HE36_LED_CHANNEL_CAP,
};

static bool s_caps_enabled, s_caps_color_changed;

static he36_led_rgb_t caps_indicator_color(void)
{
#if HE36_COMPAT_STAGE >= 5
    return s_palette.caps_color;
#else
    return default_caps_color;
#endif
}

/* USB validity and zone power can change between foreground passes. Keep
 * sampling them, but submit the overlay only on a visible transition. */
static void update_caps(bool enabled)
{
    if (enabled != s_caps_enabled || (enabled && s_caps_color_changed)) {
        he36_led_set_caps_indicator(enabled, caps_indicator_color());
        s_caps_enabled = enabled;
        s_caps_color_changed = false;
    }
}

#if HE36_COMPAT_STAGE >= 4
enum { LIGHTING_ALL_ZONES = (1u << HE36_LED_KEYS) | (1u << HE36_LED_BAR) };
static uint32_t s_last_activity, s_timeout_ms;
static uint32_t s_held_keys[(HE36_LED_KEY_COUNT + 31u) / 32u];
static uint8_t s_lighting_zones = LIGHTING_ALL_ZONES;
static bool s_activity, s_lighting_idle, s_was_guided;

void he36_lighting_physical_edge(unsigned key, bool pressed, uint8_t distance)
{
    const uint32_t mask = 1u << (key % 32u);
    uint32_t *keys = &s_held_keys[key / 32u];
    if (pressed || distance >= HE36_LIGHTING_MOTION_ON)
        *keys |= mask;
    else if (distance <= HE36_LIGHTING_MOTION_OFF)
        *keys &= ~mask;
    s_activity = true;
}

void he36_lighting_clear_held(void)
{
    memset(s_held_keys, 0, sizeof(s_held_keys));
}
#endif

static uint32_t lighting_seconds(const uint8_t le[4])
{
    return (uint32_t)le[0] | ((uint32_t)le[1] << 8u) |
           ((uint32_t)le[2] << 16u) | ((uint32_t)le[3] << 24u);
}

static unsigned lighting_runtime(uint8_t *host_leds)
{
    unsigned flags = hid_keyboard_host_leds(host_leds) ? 1u : 0u;
#if HE36_COMPAT_STAGE >= 4
    if (s_lighting_idle)
        flags |= 2u;
#endif
    if (he36_led_zone_allowed(HE36_LED_KEYS))
        flags |= 4u;
    if (he36_led_zone_allowed(HE36_LED_BAR))
        flags |= 8u;
    return flags;
}
#endif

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
#ifndef HE36_RGB_SMOOTH_30FPS
#define RGB_FRAME_MS 25u
#endif
#define RGB_PRESS_TIMEOUT_MS 12000u
#ifdef HE36_RGB_SMOOTH_30FPS
#define HE36_RGB_UNIFORM_BATCH 6u
#endif

static he36_led_rgb_t s_frame[HE36_LED_KEY_COUNT];
static uint8_t s_render_zone = RGB_IDLE;
static uint8_t s_render_index;
static uint8_t s_pending;
static uint32_t s_frame_ms;
#ifdef HE36_RGB_SMOOTH_30FPS
static he36_rgb_clock_t s_clock[RGB_BAR + 1u];
static uint32_t s_pending_ms[RGB_BAR + 1u];
static uint32_t s_elapsed_at, s_render_start_ticks;
static uint64_t s_elapsed_ms;
static he36_rgb_frame_t s_prepared;
static he36_led_rgb_t s_uniform_color;
static uint8_t s_scheduled_pending, s_preferred_zone;
static bool s_clock_running, s_uniform;
#else
static uint32_t s_frame_schedule_ms;
#endif
static uint32_t s_reactive_ms;
static uint32_t s_pressed_ms[HE36_LED_KEY_COUNT];
static uint8_t s_pressed[HE36_LED_KEY_COUNT];
static uint8_t s_press_valid[HE36_LED_KEY_COUNT];
static uint8_t s_last_key = HE36_LED_KEY_COUNT;
static uint8_t s_effects_ready;
static uint8_t s_active_fx;
/* refresh_zone runs on every profile, layer and active effect change. */
static uint8_t s_mode[RGB_IDLE];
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
#ifdef HE36_RGB_SMOOTH_30FPS
        ++g_he36_rgb_frames[zone].obsolete;
#endif
        s_render_zone = RGB_IDLE;
    }
    const uint8_t mode = current_mode(zone);
    s_mode[zone] = mode;
    const uint8_t bit = (uint8_t)(1u << zone);
    s_pending &= (uint8_t)~bit;
#ifdef HE36_RGB_SMOOTH_30FPS
    if (s_scheduled_pending & bit)
        ++g_he36_rgb_frames[zone].obsolete;
    s_scheduled_pending &= (uint8_t)~bit;
#endif
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 4
    if (!(s_lighting_zones & bit))
        return HE36_RGB_OFF;
#endif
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
#ifdef HE36_RGB_SMOOTH_30FPS
        if ((int32_t)age < 0)
            return 0;
#endif
        if (age < RGB_PRESS_TIMEOUT_MS) {
            return (uint16_t)age;
        }
    }
    return UINT16_MAX;
}

#ifdef HE36_RGB_SMOOTH_30FPS
static void schedule_frame(uint32_t now, uint8_t animated)
{
    if (!animated) {
        s_clock_running = false;
        return;
    }
    if (!s_clock_running) {
        s_clock[RGB_KEYS] = (he36_rgb_clock_t){.deadline = now};
        s_clock[RGB_BAR] = s_clock[RGB_KEYS];
        s_clock_running = true;
    }
    for (unsigned zone = RGB_KEYS; zone <= RGB_BAR; ++zone) {
        const uint8_t bit = (uint8_t)(1u << zone);
        uint32_t frame;
#ifdef HE36_RGB_LIGHTBAR_60FPS
        const unsigned fps = zone == RGB_BAR ? 60u : 30u;
#else
        const unsigned fps = 30u;
#endif
        const uint32_t due = he36_rgb_clock_poll(&s_clock[zone], now, &frame, fps);
        if (!due || !(animated & bit))
            continue;
        volatile he36_rgb_frame_stats_t *stats = &g_he36_rgb_frames[zone];
        const unsigned waiting = (s_scheduled_pending & bit) != 0u;
        stats->scheduled += due;
        stats->missed += due - 1u + waiting + (s_render_zone == zone);
        stats->obsolete += due - 1u + waiting;
        s_pending_ms[zone] = frame;
        s_scheduled_pending |= bit;
        s_pending |= bit;
    }
}

static void begin_render(uint32_t now, uint8_t keys, uint8_t bar)
{
    /* A completed pair naturally starts at the bar again. Under backlog the
     * preference rotates instead of repeatedly displacing the key zone. */
    s_render_zone = (s_pending & (1u << s_preferred_zone))
        ? s_preferred_zone : s_preferred_zone ^ 1u;
    s_preferred_zone = s_render_zone ^ 1u;
    s_frame_ms = (s_scheduled_pending & (1u << s_render_zone))
        ? s_pending_ms[s_render_zone] : now;
    s_scheduled_pending &= (uint8_t)~(1u << s_render_zone);
    s_render_start_ticks = (uint32_t)he36_ticks();

    const he36_rgb_settings_t *effect = &s_palette.effects[s_active_profile][s_render_zone];
    const uint8_t mode = s_render_zone == RGB_KEYS ? keys : bar;
    s_uniform = (s_render_zone == RGB_BAR || !s_active_fx) &&
        !(effect->flags & HE36_RGB_RAINBOW) &&
        (mode == HE36_RGB_STATIC || mode == HE36_RGB_BREATHING ||
         mode == HE36_RGB_SPECTRUM || mode == HE36_RGB_PALETTE_CYCLE);
    if (mode != HE36_RGB_CUSTOM && mode != HE36_RGB_OFF) {
        s_prepared = he36_rgb_prepare(effect, s_elapsed_ms - (uint32_t)(now - s_frame_ms));
        if (s_uniform) {
            const he36_rgb_pixel_t origin = {0};
            s_uniform_color = he36_rgb_effect(effect, &origin, &s_prepared,
                                                          100u - effect->dim);
        }
    }
}
#endif

static void render_task(uint32_t now)
{
    const uint8_t keys = s_mode[RGB_KEYS];
    const uint8_t bar = s_mode[RGB_BAR];
    if (reactive_mode(keys)) {
        sample_presses(now);
    }

#ifdef HE36_RGB_SMOOTH_30FPS
    if (now != s_elapsed_at) {
        s_elapsed_ms += (uint32_t)(now - s_elapsed_at);
        s_elapsed_at = now;
    }
    uint8_t animated = 0u;
    if (s_active_fx ||
        (keys != HE36_RGB_CUSTOM && keys != HE36_RGB_OFF && keys != HE36_RGB_STATIC &&
         (keys != HE36_RGB_STAIRS ||
          (s_palette.effects[s_active_profile][RGB_KEYS].flags & HE36_RGB_RAINBOW))))
        animated |= 1u << RGB_KEYS;
    if (bar != HE36_RGB_CUSTOM && bar != HE36_RGB_OFF && bar != HE36_RGB_STATIC)
        animated |= 1u << RGB_BAR;
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 4
    animated &= s_lighting_zones;
#endif
    schedule_frame(now, animated);
#else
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
#endif
    if (s_render_zone == RGB_IDLE) {
        if (!s_pending) {
            return;
        }
#ifdef HE36_RGB_SMOOTH_30FPS
        begin_render(now, keys, bar);
#else
        s_render_zone = (s_pending & (1u << RGB_KEYS)) ? RGB_KEYS : RGB_BAR;
#endif
        s_pending &= (uint8_t)~(1u << s_render_zone);
#ifndef HE36_RGB_SMOOTH_30FPS
        s_frame_ms = now;
#endif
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
    const unsigned count = zone == RGB_KEYS ? HE36_LED_KEY_COUNT : HE36_LED_BAR_COUNT;
    const he36_rgb_settings_t *effect = &s_palette.effects[s_active_profile][zone];
    unsigned produced = 1u;
#ifdef HE36_RGB_SMOOTH_30FPS
    if (s_uniform) {
        const unsigned remaining = count - i;
        produced = remaining < HE36_RGB_UNIFORM_BATCH ? remaining : HE36_RGB_UNIFORM_BATCH;
        for (unsigned j = 0u; j < produced; ++j)
            s_frame[i + j] = s_uniform_color;
    } else
#endif
    {
        he36_rgb_pixel_t pixel = {
            .index = (uint8_t)i,
            .age = UINT16_MAX,
            .origin_age = UINT16_MAX,
            .heading_valid = true,
        };
        if (zone == RGB_KEYS) {
            const uint8_t key = he36_led_key_order[i];
            const he36_rgb_position_t *position = &he36_rgb_key_positions[key];
            pixel.x = position->x;
            pixel.y = position->y;
            pixel.heading = position->heading;
            if (reactive_mode(keys)) {
                pixel.held = s_pressed[key];
                pixel.age = press_age(key, s_frame_ms);
                pixel.origin_age = press_age(s_last_key, s_frame_ms);
                if (pixel.origin_age != UINT16_MAX) {
                    pixel.origin_x = he36_rgb_key_positions[s_last_key].x;
                    pixel.origin_y = he36_rgb_key_positions[s_last_key].y;
                }
            }
        } else {
            pixel.x = he36_rgb_bar_positions[i].x;
            pixel.heading = he36_rgb_bar_positions[i].heading;
        }
        he36_led_rgb_t base = {0u, 0u, 0u};
        if (zone == RGB_KEYS && keys == HE36_RGB_CUSTOM) {
            base = key_color(s_active_profile, s_active_layer, he36_led_key_order[i]);
        } else if (zone != RGB_KEYS || keys != HE36_RGB_OFF) {
#ifdef HE36_RGB_SMOOTH_30FPS
            base = he36_rgb_effect(effect, &pixel, &s_prepared,
                zone == RGB_KEYS && s_active_fx ? 100u : 100u - effect->dim);
#else
            base = he36_rgb_effect(effect, &pixel, s_frame_ms);
#endif
        }
        if (zone == RGB_KEYS && s_active_fx) {
            base = he36_rgb_fx(s_active_fx, he36_led_key_order[i], s_gauge_peak, base);
        }
#ifdef HE36_RGB_SMOOTH_30FPS
        s_frame[i] = zone == RGB_KEYS && (keys == HE36_RGB_CUSTOM || s_active_fx)
            ? set_brightness(base, effect->dim) : base;
#else
        s_frame[i] = set_brightness(base, effect->dim);
#endif
    }

    s_render_index += produced;
    if (s_render_index == count) {
        if (zone == RGB_KEYS) {
            he36_led_set_keys(s_frame, HE36_LED_KEY_COUNT);
            he36_led_show_keys();
        } else {
            he36_led_set_bar(s_frame, HE36_LED_BAR_COUNT);
            he36_led_show_bar();
        }
#ifdef HE36_RGB_SMOOTH_30FPS
        volatile he36_rgb_frame_stats_t *stats = &g_he36_rgb_frames[zone];
        ++stats->rendered;
        const uint32_t duration = (uint32_t)he36_ticks() - s_render_start_ticks;
        if (duration > stats->max_render_ticks)
            stats->max_render_ticks = duration;
#endif
        s_render_zone = RGB_IDLE;
    }
}
#endif

static void apply_keys(void)
{
    he36_led_rgb_t chain[HE36_LED_KEY_COUNT];
#ifdef HE36_RGB_EFFECTS
    const uint8_t mode = refresh_zone(RGB_KEYS);
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 4
    if (!(s_lighting_zones & (1u << RGB_KEYS)))
        return;
#endif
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
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 4
    if (!(s_lighting_zones & (1u << RGB_BAR)))
        return;
#endif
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

#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 4
static void lighting_task(uint32_t now, bool guided)
{
    if (guided || s_was_guided || s_activity || s_held_keys[0] || s_held_keys[1]) {
        s_last_activity = now;
        s_activity = false;
        s_lighting_idle = false;
        s_was_guided = guided;
        if (s_lighting_zones == LIGHTING_ALL_ZONES)
            return;
    } else {
        /* No policy transition is possible between activity and its deadline. */
        if (!s_timeout_ms || s_lighting_idle || now - s_last_activity < s_timeout_ms)
            return;
        s_lighting_idle = true;
    }

    const uint8_t zones = !s_lighting_idle ? LIGHTING_ALL_ZONES :
        s_lighting.zone == LIGHTING_KEYS_ONLY ? 1u << RGB_BAR : 0u;
    const uint8_t changed = s_lighting_zones ^ zones;
    if (changed) {
        s_lighting_zones = zones;
        if (changed & (1u << RGB_KEYS)) {
            he36_led_set_zone_allowed(HE36_LED_KEYS, zones & (1u << RGB_KEYS));
            apply_keys();
        }
        if (changed & (1u << RGB_BAR)) {
            he36_led_set_zone_allowed(HE36_LED_BAR, zones & (1u << RGB_BAR));
            apply_bar();
        }
    }
}
#endif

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
#if defined(HE36_RGB_EFFECTS) && defined(HE36_PERSISTENT_SETTINGS)
        s_palette.adc_tuning = (he36_adc_tuning_t){
            .sample_code = HE36_SENSOR_ADC_SAMPLE_CODE,
            .reserved = 0u,
            .settle_us = HE36_SENSOR_SETTLE_US,
        };
#endif
    }
#ifdef HE36_RGB_EFFECTS
    s_effects_ready = he36_rgb_ready() != 0;
    s_render_zone = RGB_IDLE;
    s_pending = 0u;
#ifdef HE36_RGB_SMOOTH_30FPS
    s_clock_running = false;
    s_scheduled_pending = 0u;
    s_preferred_zone = RGB_BAR;
    s_elapsed_ms = s_elapsed_at = he36_millis();
#endif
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
    (void)he36_adc_tuning_get();
#ifdef HE36_RGB_BRIGHTNESS_EXPERIMENT
    const uint8_t steps = s_palette.rgb_cap_steps;
    const bool saved_caps = (steps & 0xF0u) == RGB_CAPS_TAG;
    he36_led_set_cap_step(HE36_LED_KEYS, saved_caps ? steps & 3u : 0u);
    he36_led_set_cap_step(HE36_LED_BAR, saved_caps ? (steps >> 2u) & 3u : 0u);
#endif
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 3
    he36_led_set_caps_indicator(false, (he36_led_rgb_t){0});
    s_caps_enabled = s_caps_color_changed = false;
#if HE36_COMPAT_STAGE >= 4
#if HE36_COMPAT_STAGE >= 5
    const uint32_t seconds = lighting_seconds(s_lighting.seconds_le);
    s_lamp_only = false;
    if (s_lighting.version != LIGHTING_VERSION || s_lighting.lamp > 1u ||
        (s_lighting.flags & ~LIGHTING_CAPS_ENABLED) ||
        s_lighting.zone > LIGHTING_BOTH_ZONES || seconds > LIGHTING_TIMEOUT_MAX)
        s_lighting = (lighting_policy_t){.version = LIGHTING_VERSION};
    if (s_palette.caps_color_version != LIGHTING_COLOR_VERSION ||
        !caps_color_valid(s_palette.caps_color)) {
        s_palette.caps_color_version = LIGHTING_COLOR_VERSION;
        s_palette.caps_color = default_caps_color;
    }
#endif
    s_timeout_ms = 1000u * lighting_seconds(s_lighting.seconds_le);
    s_last_activity = he36_millis();
    s_activity = s_lighting_idle = s_was_guided = false;
    he36_lighting_clear_held();
    s_lighting_zones = LIGHTING_ALL_ZONES;
    he36_led_set_zone_allowed(HE36_LED_KEYS, true);
    he36_led_set_zone_allowed(HE36_LED_BAR, true);
#endif
#endif
    s_initialized = 1u;
    apply_keys();
    apply_bar();
}

void he36_led_config_task(uint8_t profile, uint8_t layer)
{
#ifdef HE36_RGB_EFFECTS
    he36_led_config_task_at(profile, layer, he36_millis());
#else
    he36_led_config_task_at(profile, layer, 0u);
#endif
}

void he36_led_config_task_at(uint8_t profile, uint8_t layer, uint32_t now)
{
#ifndef HE36_RGB_EFFECTS
    (void)now;
#endif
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
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 4
#ifdef HE36_PER_KEY_CALIBRATION
    lighting_task(now, he36_cal_guided());
#else
    lighting_task(now, false);
#endif
#endif
#ifdef HE36_PER_KEY_CALIBRATION
    static bool showing_calibration;
    static uint32_t calibration_frame;
    if (he36_cal_guided()) {
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 3
        update_caps(false);
#endif
#ifdef HE36_RGB_SMOOTH_30FPS
        if (!showing_calibration) {
            for (unsigned zone = RGB_KEYS; zone <= RGB_BAR; ++zone) {
                g_he36_rgb_frames[zone].obsolete +=
                    ((s_scheduled_pending & (1u << zone)) != 0u) + (s_render_zone == zone);
            }
            s_render_zone = RGB_IDLE;
            s_pending = s_scheduled_pending = 0u;
            s_clock_running = false;
        }
#endif
        if (!showing_calibration || now - calibration_frame >= 50u) {
            static const he36_led_rgb_t colors[] = {
                [HE36_CAL_WAIT_REST] = {16, 10, 0},
                [HE36_CAL_WAIT_PRESS] = {0, 7, 18},
                [HE36_CAL_CANDIDATE] = {12, 0, 16},
                [HE36_CAL_COMPLETE] = {0, 16, 3},
                [HE36_CAL_INVALID] = {18, 0, 0},
            };
            he36_led_rgb_t chain[HE36_LED_KEY_COUNT];
            for (unsigned i = 0; i < HE36_LED_KEY_COUNT; ++i) {
                const uint8_t key = he36_led_key_order[i];
                const he36_cal_progress_t progress = he36_cal_progress(key);
                chain[i] = progress >= HE36_CAL_WAIT_REST && progress <= HE36_CAL_INVALID
                    ? colors[progress] : (he36_led_rgb_t){0u, 0u, 0u};
            }
            he36_led_set_keys(chain, HE36_LED_KEY_COUNT);
            he36_led_show_keys();
            calibration_frame = now;
        }
        showing_calibration = true;
        return;
    }
    if (showing_calibration) {
        showing_calibration = false;
        s_render_zone = RGB_IDLE;
        apply_keys();
        apply_bar();
    }
#endif
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 3
    uint8_t leds;
    update_caps((s_lighting.flags & LIGHTING_CAPS_ENABLED) &&
#if HE36_COMPAT_STAGE >= 5
        !s_lamp_only &&
#endif
        he36_led_zone_allowed(HE36_LED_KEYS) && s_mode[RGB_KEYS] != HE36_RGB_OFF &&
        hid_keyboard_host_leds(&leds) && (leds & 2u));
#endif
    render_task(now);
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
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 3
    if (command == HE36_COMMAND_LIGHTING_POLICY) {
        unsigned status = HE36_LED_STATUS_OK;
        const uint8_t operation = request[1];
#if HE36_COMPAT_STAGE >= 5
        const he36_led_rgb_t color = {request[9], request[10], request[11]};
#endif
        if (!s_initialized)
            status = HE36_LED_STATUS_DISABLED;
        else if (request[2] != LIGHTING_VERSION || operation > LIGHTING_MAX_OPERATION)
            status = HE36_LED_STATUS_BAD_REQUEST;
        else if (operation) {
            const uint32_t seconds = lighting_seconds(request + 5);
            if ((request[3] & ~LIGHTING_CAPS_ENABLED) ||
                request[4] > LIGHTING_BOTH_ZONES ||
#if HE36_COMPAT_STAGE >= 5
                (operation >= LIGHTING_APPLY_COLOR && !caps_color_valid(color)) ||
                (operation == LIGHTING_APPLY_LAMP && request[12] > 1u) ||
#endif
#if HE36_COMPAT_STAGE >= 4
                seconds > LIGHTING_TIMEOUT_MAX
#else
                seconds != 0u
#endif
                ) {
                status = HE36_LED_STATUS_BAD_RANGE;
            } else {
                const bool policy_changed = s_lighting.flags != request[3] ||
                    s_lighting.zone != request[4] || lighting_seconds(s_lighting.seconds_le) != seconds;
                if (policy_changed) {
                    s_lighting.flags = request[3];
                    s_lighting.zone = request[4];
                    memcpy(s_lighting.seconds_le, request + 5, sizeof(s_lighting.seconds_le));
#if HE36_COMPAT_STAGE >= 4
                    s_timeout_ms = 1000u * seconds;
                    s_activity = true;
#endif
                }
#if HE36_COMPAT_STAGE >= 5
                /* Older clients can still edit the timeout or Caps color without
                 * touching the independently negotiated lamp preference. */
                const bool lamp_changed = operation == LIGHTING_APPLY_LAMP &&
                    s_lighting.lamp != request[12];
                if (lamp_changed) {
                    s_lighting.lamp = request[12];
                    s_activity = true;
                }
                const bool color_changed = operation >= LIGHTING_APPLY_COLOR &&
                    memcmp(&s_palette.caps_color, &color, sizeof(color)) != 0;
                if (color_changed) {
                    s_palette.caps_color = color;
                    s_caps_color_changed = true;
                }
                if (policy_changed || color_changed || lamp_changed)
                    he36_settings_changed();
#endif
            }
        }
        response[1] = status;
        response[2] = LIGHTING_VERSION;
        response[3] = s_lighting.flags;
        response[4] = s_lighting.zone;
        memcpy(response + 5, s_lighting.seconds_le, sizeof(s_lighting.seconds_le));
        response[10] = lighting_runtime(response + 9);
#if HE36_COMPAT_STAGE >= 5
        response[10] |= LIGHTING_COLOR_AVAILABLE | LIGHTING_LAMP_AVAILABLE;
        response[11] = s_palette.caps_color.r;
        response[12] = s_palette.caps_color.g;
        response[13] = s_palette.caps_color.b;
        response[14] = s_lighting.lamp;
#endif
        return 1;
    }
#endif
#ifdef HE36_RGB_BRIGHTNESS_EXPERIMENT
    if (command == HE36_COMMAND_RGB_BRIGHTNESS) {
        response[1] = 1u; /* Protocol version */
        status = HE36_LED_STATUS_BAD_REQUEST;
        if (request[1] == 1u) {
            if (!s_initialized)
                status = HE36_LED_STATUS_DISABLED;
            else if (request[2] == 0u && !request[3] && !request[4])
                status = HE36_LED_STATUS_OK;
            else if (request[2] == 1u) {
                if (he36_led_set_cap_step(request[3], request[4])) {
                    const uint8_t caps = RGB_CAPS_TAG | he36_led_cap_step(HE36_LED_KEYS) |
                        (he36_led_cap_step(HE36_LED_BAR) << 2u);
                    if (caps != s_palette.rgb_cap_steps) {
                        s_palette.rgb_cap_steps = caps;
                        he36_settings_changed();
                    }
                    status = HE36_LED_STATUS_OK;
                } else {
                    status = HE36_LED_STATUS_BAD_RANGE;
                }
            }
        }
        response[2] = status;
        response[3] = (uint8_t)he36_led_cap_step(HE36_LED_KEYS);
        response[4] = (uint8_t)he36_led_cap_step(HE36_LED_BAR);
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
