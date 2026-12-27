#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "he36_iwdg.h"
#include "eeconfig.h"
#include "he36_adc.h"
#include "he36_led_config.h"
#include "he36_led_map.h"
#include "he36_rgb_geometry.h"
#include "he36_platform.h"
#include "he36_settings.h"
#include "he36_settings_journal.h"
#include "he36_sensor.h"
#include "advanced_keys.h"
#include "deferred_actions.h"
#include "hardware/hardware.h"
#include "hid.h"
#include "keycodes.h"
#include "layout.h"
#include "matrix.h"
#include "xinput.h"
#ifdef HE36_RGB_SMOOTH_30FPS
#include "he36_calibration.h"
#endif

const uint32_t __rgb_lma[128] = {0x12345678u, [64] = 0x76543210u};
static uint8_t s_flash[sizeof(__rgb_lma)];
static unsigned s_operations, s_fail_at;
static uint32_t s_now;
static uint32_t s_reset_flags;
static uint8_t s_settings_flash[HE36_SETTINGS_FLASH_END - HE36_SETTINGS_FLASH_START];
static unsigned s_settings_writes, s_settings_fail_at;
static he36_led_rgb_t s_keys[HE36_LED_KEY_COUNT], s_bar[HE36_LED_BAR_COUNT];
#ifdef HE36_RGB_BRIGHTNESS_EXPERIMENT
static unsigned s_test_caps[2];
unsigned he36_led_cap_step(unsigned zone) { return s_test_caps[zone]; }
int he36_led_set_cap_step(unsigned zone, unsigned step)
{
    if (zone > HE36_LED_BAR || step >= HE36_LED_CAP_STEPS)
        return 0;
    s_test_caps[zone] = step;
    return 1;
}
#endif
key_state_t key_matrix[NUM_KEYS];
static uint8_t s_last_hid_keycode;

void advanced_key_init(void) {}
void advanced_key_clear(void) {}
void advanced_key_process(const advanced_key_event_t *event) { (void)event; }
void advanced_key_tick(bool pressed) { (void)pressed; }
void deferred_action_process(void) {}
void deferred_action_init(void) {}
void hid_keycode_add(uint8_t keycode) { s_last_hid_keycode = keycode; }
void hid_keycode_remove(uint8_t keycode) { (void)keycode; }
void hid_send_reports(void) {}
void xinput_process(uint8_t key, bool gamepad_layer)
{ (void)key; (void)gamepad_layer; }
void xinput_begin_scan(void) {}
void xinput_clear_input(void) {}
void matrix_disable_rapid_trigger(uint8_t key, bool disable)
{ (void)key; (void)disable; }
uint32_t timer_read(void) { return s_now; }
void board_enter_bootloader(void) { assert(false); }

const uint8_t *he36_test_settings_address(uint32_t address)
{
    assert(address >= HE36_SETTINGS_FLASH_START && address < HE36_SETTINGS_FLASH_END);
    return s_settings_flash + address - HE36_SETTINGS_FLASH_START;
}

int he36_flash_settings_page(uint32_t address, const uint32_t *page)
{
    assert(address % HE36_SETTINGS_PAGE_SIZE == 0);
    assert(address >= HE36_SETTINGS_FLASH_START && address < HE36_SETTINGS_WRITE_END);
    uint8_t *target = s_settings_flash + address - HE36_SETTINGS_FLASH_START;
    const bool failed = ++s_settings_writes == s_settings_fail_at;
    const size_t length = failed ? 12u : HE36_SETTINGS_PAGE_SIZE;
    if (page) memcpy(target, page, length);
    else memset(target, 0xff, length);
    return failed ? -1 : 0;
}

bool migration_try_migrate(void) { return false; }
uint64_t he36_micros(void) { return 1000u * (s_now += 3u); }
static bool s_transport_safe = true;
int he36_led_clock_change_safe(void) { return s_transport_safe; }
#ifdef HE36_CALIBRATION_FLASH_WRITES
static unsigned s_cal_pages;
static bool s_cal_waiting;
void he36_sensor_pause(void) {}
void he36_sensor_resume(void) {}
bool he36_cal_page_ready(void) { return s_cal_waiting; }
void he36_cal_page_service(void) { ++s_cal_pages; s_cal_waiting = false; }
#endif

const void *rgb_address(uintptr_t address)
{
    assert(address >= HE36_RGB_FLASH_START);
    assert(address - HE36_RGB_FLASH_START <= sizeof(s_flash) - HE36_SETTINGS_PAGE_SIZE);
    return s_flash + (address - HE36_RGB_FLASH_START);
}

int he36_flash_rgb_page(uint32_t address, const uint32_t *page)
{
    assert(address % HE36_SETTINGS_PAGE_SIZE == 0u);
    uint8_t *target = s_flash + ((const uint8_t *)rgb_address(address) - s_flash);
    const int failure = ++s_operations == s_fail_at;
    const size_t count = failure ? 12u : HE36_SETTINGS_PAGE_SIZE;
    if (page) {
        memcpy(target, page, count);
    } else {
        memset(target, 0xff, count);
    }
    return failure ? -1 : 0;
}

void he36_iwdg_feed(void) {}
uint32_t he36_iwdg_reset_flags(void) { return s_reset_flags; }
uint32_t he36_millis(void) { return s_now; }
#ifdef HE36_RGB_SMOOTH_30FPS
volatile he36_rgb_frame_stats_t g_he36_rgb_frames[2];
static bool s_guided;
uint64_t he36_ticks(void) { return (uint64_t)s_now * 18000u; }
bool he36_cal_guided(void) { return s_guided; }
he36_cal_progress_t he36_cal_progress(unsigned key)
{
    return key == he36_led_key_order[0] ? HE36_CAL_COMPLETE : HE36_CAL_IDLE;
}
void he36_cal_tick(uint32_t now) { (void)now; }
void he36_cal_pause_observations(void) {}
#endif
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 3
static bool s_host_led_valid, s_caps_indicator;
static uint8_t s_host_leds;
bool hid_keyboard_host_leds(uint8_t *leds)
{
    if (s_host_led_valid)
        *leds = s_host_leds;
    return s_host_led_valid;
}
static he36_led_rgb_t s_applied_caps_color;
void he36_led_set_caps_indicator(bool enabled, he36_led_rgb_t color)
{
    s_caps_indicator = enabled;
    s_applied_caps_color = color;
}
#if HE36_COMPAT_STAGE >= 4
static bool s_zone_allowed[2] = {true, true};
void he36_led_set_zone_allowed(unsigned zone, bool allowed) { s_zone_allowed[zone] = allowed; }
bool he36_led_zone_allowed(unsigned zone) { return zone <= HE36_LED_BAR && s_zone_allowed[zone]; }
#else
bool he36_led_zone_allowed(unsigned zone) { return zone <= HE36_LED_BAR; }
#endif
#endif
void he36_led_show_keys(void) {}
void he36_led_show_bar(void) {}
void he36_led_set_keys(const he36_led_rgb_t *colors, unsigned count)
{
    assert(count == HE36_LED_KEY_COUNT);
    memcpy(s_keys, colors, sizeof(s_keys));
}
void he36_led_set_bar(const he36_led_rgb_t *colors, unsigned count)
{
    assert(count == HE36_LED_BAR_COUNT);
    memcpy(s_bar, colors, sizeof(s_bar));
}

static void test_install(void)
{
    memset(s_flash, 0xff, sizeof(s_flash));
    s_fail_at = 4u;
    assert(!he36_rgb_install() && !he36_rgb_ready());
    assert(s_operations == 4u);
    assert(memcmp(s_flash, __rgb_lma, HE36_SETTINGS_PAGE_SIZE) == 0);
    s_fail_at = 0u;
    s_reset_flags = HE36_RSTF_IWDG;
    assert(!he36_rgb_install() && !he36_rgb_ready() && s_operations == 4u);
    s_reset_flags = HE36_RSTF_POR;
    assert(he36_rgb_install() && he36_rgb_ready());
    assert(s_operations == 6u && memcmp(s_flash, __rgb_lma, sizeof(s_flash)) == 0);
    assert(he36_rgb_install() && s_operations == 6u);
}

static he36_led_rgb_t render_effect(const he36_rgb_settings_t *effect,
                                    const he36_rgb_pixel_t *pixel, uint32_t ms)
{
#ifdef HE36_RGB_SMOOTH_30FPS
    const he36_rgb_frame_t frame = he36_rgb_prepare(effect, ms);
    return he36_rgb_effect(effect, pixel, &frame, 100u - effect->dim);
#else
    return he36_rgb_effect(effect, pixel, ms);
#endif
}

static void test_renderer(void)
{
    he36_rgb_settings_t effect = {.speed = 3u, .color = {32u, 21u, 8u}};
    he36_rgb_pixel_t pixel = {.x = 70u, .y = 90u, .index = 4u, .held = 1u};
    for (uint8_t mode = 1u; mode <= HE36_RGB_PALETTE_CYCLE; ++mode) {
        effect.mode = mode;
        int visible = 0;
        for (uint32_t time = 0u; time < 9000u; time += 25u) {
            pixel.origin_age = time % 800u;
            const he36_led_rgb_t color = render_effect(&effect, &pixel, time);
            assert(color.r <= 32u && color.g <= 32u && color.b <= 32u);
            visible |= color.r || color.g || color.b;
        }
        if (!visible) fprintf(stderr, "RGB mode %u produced no light\n", (unsigned)mode);
        assert(visible);
    }
    effect.mode = HE36_RGB_WAVES;
    const he36_led_rgb_t forward = render_effect(&effect, &pixel, 400u);
    effect.flags = HE36_RGB_REVERSE;
    assert(render_effect(&effect, &pixel, 400u).r != forward.r);
    effect.mode = HE36_RGB_RIPPLES;
    pixel.origin_age = UINT16_MAX;
    assert(render_effect(&effect, &pixel, 0u).r == 0u);
    effect.mode = HE36_RGB_SPECTRUM;
    effect.speed = 1u;
    effect.flags = 0u;
    const he36_led_rgb_t slow = render_effect(&effect, &pixel, 100u);
    assert(slow.r == 32u && slow.g == 2u && slow.b == 0u);
    effect.mode = HE36_RGB_SINGLE_POINT;
    effect.flags = HE36_RGB_RAINBOW;
    const he36_led_rgb_t rainbow = render_effect(&effect, &pixel, 100u);
    pixel.x += 120u;
    const he36_led_rgb_t rainbow_2 = render_effect(&effect, &pixel, 100u);
    assert(memcmp(&rainbow, &rainbow_2, sizeof(rainbow)) != 0);
}

static void test_precomputed_geometry(void)
{
    const he36_rgb_position_t modulo_edge = {255u, 127u, 0u}; /* Original heading is 256. */
    for (unsigned chain = 0u; chain <= HE36_LED_KEY_COUNT + HE36_LED_BAR_COUNT; ++chain) {
        const he36_rgb_position_t *position = chain < HE36_LED_KEY_COUNT
            ? &he36_rgb_key_positions[he36_led_key_order[chain]]
            : chain < HE36_LED_KEY_COUNT + HE36_LED_BAR_COUNT
                ? &he36_rgb_bar_positions[chain - HE36_LED_KEY_COUNT] : &modulo_edge;
        he36_rgb_pixel_t reference = {.x = position->x, .y = position->y, .index = chain};
        he36_rgb_pixel_t optimized = reference;
        optimized.heading = position->heading;
        optimized.heading_valid = true;
        he36_rgb_settings_t effect = {.speed = 3u, .color = {32u, 21u, 8u}};
        for (effect.mode = HE36_RGB_GALAXY; effect.mode <= HE36_RGB_ROTATION; ++effect.mode) {
            for (effect.flags = 0u; effect.flags <= (HE36_RGB_REVERSE | HE36_RGB_RAINBOW);
                 ++effect.flags) {
                for (uint32_t phase = 0u; phase < 256u; ++phase) {
#ifdef HE36_RGB_SMOOTH_30FPS
                    const he36_rgb_frame_t frame = {.time = phase,
                        .motion = effect.flags & HE36_RGB_REVERSE ? 0u - phase : phase};
                    for (unsigned level = 0u; level <= 100u; ++level) {
                        const he36_led_rgb_t a = he36_rgb_effect(&effect, &reference, &frame, level);
                        const he36_led_rgb_t b = he36_rgb_effect(&effect, &optimized, &frame, level);
                        assert(memcmp(&a, &b, sizeof(a)) == 0);
                    }
#else
                    const he36_led_rgb_t a = render_effect(&effect, &reference, phase * 25u);
                    const he36_led_rgb_t b = render_effect(&effect, &optimized, phase * 25u);
                    assert(memcmp(&a, &b, sizeof(a)) == 0);
#endif
                }
            }
        }
    }
}

static void render(uint8_t profile, uint8_t layer)
{
#ifdef HE36_RGB_SMOOTH_30FPS
    s_now += 34u;
#else
    s_now += 25u;
#endif
    for (unsigned i = 0u; i < HE36_LED_KEY_COUNT + HE36_LED_BAR_COUNT; ++i) {
        he36_led_config_task(profile, layer);
    }
}

static void test_depth_overlays(void)
{
    const he36_led_rgb_t blue = {0u, 0u, 8u};
    assert(he36_rgb_fx(HE36_RGB_FX_OFF, 2u, 255u, blue).b == 8u);
    assert(he36_rgb_fx(HE36_RGB_FX_DEPTH, 2u, 0u, blue).b == 8u);
    key_matrix[2].distance = 255u;
    assert(he36_rgb_fx(HE36_RGB_FX_DEPTH, 2u, 0u, blue).b == 32u);
    assert(he36_rgb_fx(HE36_RGB_FX_NEIGHBORS, 1u, 0u, blue).b == 20u);
    assert(he36_rgb_fx(HE36_RGB_FX_NEIGHBORS, 3u, 0u, blue).b == 20u);
    assert(he36_rgb_fx(HE36_RGB_FX_NEIGHBORS, 14u, 0u, blue).b == 8u);
    key_matrix[2].adc_rest_value = 1000u;
    key_matrix[2].adc_bottom_out_value = 2000u;
    key_matrix[2].adc_filtered = 1500u;
    assert(he36_rgb_fx_peak(128u, 2u) == 765u);
    assert(he36_rgb_fx_peak(766u, 2u) == 766u);
    key_matrix[2].adc_filtered = 2100u;
    assert(he36_rgb_fx_peak(0u, 2u) == 1530u);
    assert(he36_rgb_fx(HE36_RGB_FX_GAUGE, 0u, 1530u, blue).b == 8u);
    assert(he36_rgb_fx(HE36_RGB_FX_GAUGE, 30u, 0u, blue).g == 0u);
    assert(he36_rgb_fx(HE36_RGB_FX_GAUGE, 30u, 128u, blue).g == 16u);
    assert(he36_rgb_fx(HE36_RGB_FX_GAUGE, 31u, 255u, blue).g == 0u);
    assert(he36_rgb_fx(HE36_RGB_FX_GAUGE, 30u, 255u, blue).g == 32u);
    const he36_led_rgb_t last = he36_rgb_fx(HE36_RGB_FX_GAUGE, 35u, 1530u, blue);
    assert(last.r == 32u && !last.g && !last.b);
    key_matrix[2] = (key_state_t){0};
}

static void test_adc_window(void)
{
    /* 12 us is 216 ticks and a 20-cycle rank is 30 ticks at 12/18 MHz. */
    assert(!he36_adc_pass_settled(360u, 216u, 12u, 12u, 30u));
    assert(!he36_adc_pass_settled(617u, 216u, 12u, 12u, 30u));
    assert(he36_adc_pass_settled(618u, 216u, 12u, 12u, 30u));
    assert(!he36_adc_pass_settled(720u, 216u, 12u, 8u, 30u));
    assert(he36_adc_pass_settled(738u, 216u, 12u, 8u, 30u));

    /* A 14-cycle rank at the same clocks is 21 ticks and settles earlier. */
    assert(!he36_adc_pass_settled(500u, 216u, 12u, 12u, 21u));
    assert(he36_adc_pass_settled(501u, 216u, 12u, 12u, 21u));
}

static void test_profile(void)
{
    uint8_t reply[64], color[3];
    const uint8_t key = he36_led_key_order[0];
    he36_led_config_init(0u);
    const uint8_t saved[3] = {8u, 10u, 12u};
    const uint8_t fn[3] = {12u, 14u, 16u};
    assert(he36_led_config_set_keys(0u, 0u, key, 1u, saved));
    assert(he36_led_config_set_keys(0u, 1u, key, 1u, fn));

    uint8_t command[64] = {HE36_COMMAND_RGB_EFFECT, 0, 0, 1, 3, 5, 1, 50, 32, 0, 0};
    assert(he36_led_config_process(command, reply));
    assert(reply[1] == 0u && reply[7] == 50u && reply[11] == 1u);
    command[2] = 1u;
    command[8] = 0u;
    command[9] = 20u;
    assert(he36_led_config_process(command, reply) && reply[1] == 0u);
    render(0u, 0u);
    assert(s_keys[0].r == 16u && s_bar[0].g == 10u);
    command[5] = HE36_RGB_SPEED_HALF_STEP;
    assert(he36_led_config_process(command, reply) && !reply[1]);
    assert(reply[5] == HE36_RGB_SPEED_HALF_STEP);
    command[2] = 0u;
    assert(he36_led_config_process(command, reply) && reply[1] == 2u);
    command[2] = 1u;
    command[5] = 5u;

    const uint8_t bar_fn[64] = {HE36_COMMAND_SET_LED_BAR, 0x10, 0, 1, 0, 0, 24};
    assert(he36_led_config_process(bar_fn, reply) && reply[1] == 0u);
    assert(reply[0] == HE36_COMMAND_SET_LED_BAR && reply[2] == 0x10u);
    const uint8_t read_bar[64] = {HE36_COMMAND_GET_LED_BAR, 0x10, 0, 5};
    assert(he36_led_config_process(read_bar, reply) && !reply[1]);
    assert(reply[0] == HE36_COMMAND_GET_LED_BAR && reply[2] == 0x10u && reply[4] == 5u);
    assert(reply[7] == 24u);
    const uint8_t read_keys[64] = {HE36_COMMAND_GET_LED_KEYS, 0, 19, 17};
    assert(he36_led_config_process(read_keys, reply) && !reply[1]);
    assert(reply[0] == HE36_COMMAND_GET_LED_KEYS && reply[3] == 19u && reply[4] == 17u);
    render(0u, 1u);
    assert(s_keys[0].r == 6u && s_bar[0].b == 12u);
    render(0u, 2u);
    assert(s_keys[0].r == 4u && s_bar[0].r == 16u); /* inherit base */
    render(0u, 0u);
    assert(s_keys[0].r == 16u && s_bar[0].g == 10u);
    render(1u, 0u);
    assert(s_keys[0].r == 24u && s_bar[0].r == 32u);
    render(0u, 0u);
    assert(he36_led_config_get_keys(0u, 0u, key, 1u, color));
    assert(memcmp(color, saved, sizeof(saved)) == 0);

    command[4] = HE36_RGB_RIPPLES;
    assert(he36_led_config_process(command, reply) && reply[1] == 2u); /* keys only */
    command[2] = 0u;
    command[4] = HE36_RGB_CUSTOM;
    command[7] = 0u;
    assert(he36_led_config_process(command, reply) && reply[1] == 0u);
    render(0u, 1u);
    assert(s_keys[0].r == 0u && s_bar[0].b == 12u);

    command[7] = 100u;
    command[12] = HE36_RGB_FX_DEPTH + 1u;
    assert(he36_led_config_process(command, reply) && !reply[1]);
    assert(reply[13 + HE36_RGB_CUSTOM] == HE36_RGB_FX_DEPTH);
    command[4] = HE36_RGB_STATIC;
    command[12] = HE36_RGB_FX_GAUGE + 1u;
    assert(he36_led_config_process(command, reply) && !reply[1]);
    assert(reply[13 + HE36_RGB_CUSTOM] == HE36_RGB_FX_DEPTH);
    assert(reply[13 + HE36_RGB_STATIC] == HE36_RGB_FX_GAUGE);
    command[12] = 0u; /* old client changes effect fields and preserves its FX */
    assert(he36_led_config_process(command, reply) && !reply[1]);
    assert(reply[13 + HE36_RGB_STATIC] == HE36_RGB_FX_GAUGE);
}

static void test_adc_tuning_command(void)
{
    const he36_adc_tuning_t fixed = he36_adc_tuning_fixed_diagnostic();
    assert(fixed.sample_code == 1u);
    assert(fixed.reserved == 0u);
    assert(fixed.settle_us == 12u);
    assert(fixed.sample_code <= HE36_SENSOR_ADC_SAMPLE_CODE_MAX);
    assert(fixed.settle_us >= HE36_SENSOR_SETTLE_MIN_US);
    assert(fixed.settle_us <= HE36_SENSOR_SETTLE_MAX_US);
    assert(he36_sensor_tuning_valid(fixed.sample_code, fixed.settle_us));
    assert(!he36_sensor_tuning_valid(1u, 0u));
    assert(fixed.settle_us >= HE36_ADC_TUNING_MIN_SETTLE_US);
    assert(fixed.settle_us <= HE36_ADC_TUNING_MAX_SETTLE_US);

    uint8_t request[64] = {HE36_COMMAND_ADC_TUNING, 0};
    uint8_t response[64];
    s_settings_writes = 0u;
    wear_leveling_init();
    eeconfig_init();
    he36_led_config_init(eeconfig->current_profile);
    he36_adc_tuning_init();
    const unsigned writes_before_default = s_settings_writes;
    he36_adc_tuning_t defaults = he36_adc_tuning_get();
    he36_adc_tuning_process(request, response);
    assert(s_settings_writes == writes_before_default);
    assert(response[0] == HE36_COMMAND_ADC_TUNING && response[1] == 0u);
    assert(response[2] == 0u && response[3] == defaults.sample_code);
    assert(response[4] == (uint8_t)defaults.settle_us);
    assert(response[5] == (uint8_t)(defaults.settle_us >> 8));

    request[1] = 2u;
    he36_adc_tuning_process(request, response);
    assert(response[1] != 0u);
    request[1] = 1u;
    request[2] = 7u;
    request[3] = 0xf4u;
    request[4] = 1u; /* 500 us */
    he36_adc_tuning_process(request, response);
    assert(response[1] == 0u && response[2] == 1u);
    assert(response[3] == 7u && response[4] == 0xf4u && response[5] == 1u);
    assert(he36_settings_journal_status() == HE36_SETTINGS_SAVED);
    assert(he36_settings_journal_begin() == HE36_SETTINGS_BUSY);
    for (unsigned i = 0; i < 132u && he36_settings_journal_status() == HE36_SETTINGS_BUSY; ++i) {
        he36_settings_task();
    }
    assert(he36_settings_journal_status() == HE36_SETTINGS_SAVED);
    wear_leveling_init();
    eeconfig_init();
    he36_led_config_init(eeconfig->current_profile);
    const he36_adc_tuning_t saved = he36_adc_tuning_get();
    assert(saved.sample_code == 7u && saved.settle_us == 500u);

    request[2] = 8u;
    he36_adc_tuning_process(request, response);
    assert(response[1] != 0u);
    request[2] = 0u;
    request[3] = 0u;
    request[4] = 0u; /* Invalid 0-us settle window. */
    he36_adc_tuning_process(request, response);
    assert(response[1] != 0u);
    request[2] = 7u;
    request[3] = 0xf5u;
    request[4] = 1u; /* Invalid 501-us settle window. */
    he36_adc_tuning_process(request, response);
    assert(response[1] != 0u);
    assert(he36_adc_tuning_get().sample_code == 7u);
    assert(he36_adc_tuning_get().settle_us == 500u);
}

static void make_legacy_record(void)
{
    const unsigned profile_end = offsetof(eeconfig_t, profiles[HE36_FIFTH_PROFILE]);
    const unsigned config_size = profile_end + sizeof(uint32_t);
    const uint32_t end_magic = EECONFIG_MAGIC_END;
    const uint16_t old_version = 0x0105;
    uint8_t *slot = s_settings_flash + HE36_SETTINGS_LEGACY_START - HE36_SETTINGS_FLASH_START;
    uint8_t *payload = slot + HE36_SETTINGS_PAGE_SIZE;
    assert(wear_leveling_read(0, payload, profile_end));
    memcpy(payload + offsetof(eeconfig_t, version), &old_version, sizeof(old_version));
    memcpy(payload + profile_end, &end_magic, sizeof(end_magic));
    memset(payload + config_size, 0, HE36_LED_RGB_PALETTE_SIZE);
    payload[config_size + 2u * HE36_LED_KEY_COUNT * sizeof(he36_led_rgb_t)] = 14u;
    uint32_t header[] = {
        0x53363348u, 1u, config_size, HE36_LED_RGB_PALETTE_SIZE, 41u,
        he36_crc32(payload, config_size + HE36_LED_RGB_PALETTE_SIZE), 0x54494D43u, 0u
    };
    header[7] = he36_crc32(header, 7u * sizeof(uint32_t));
    memcpy(slot, header, sizeof(header));
}

static void save(he36_settings_status_t expected)
{
    assert(he36_settings_journal_begin() == HE36_SETTINGS_BUSY);
    for (unsigned i = 0; i < 132u && he36_settings_journal_status() == HE36_SETTINGS_BUSY; ++i) {
        he36_settings_task();
    }
    assert(he36_settings_journal_status() == expected);
}

static void test_five_profile_storage(void)
{
    memset(s_settings_flash, 0xff, sizeof(s_settings_flash));
    wear_leveling_init();
    eeconfig_init();
    const actuation_t old_actuation = {.actuation_point = 72u};
    assert(EECONFIG_WRITE(profiles[2].actuation_map[0], &old_actuation));
    make_legacy_record();
    const void *old = he36_test_settings_address(HE36_SETTINGS_LEGACY_START);
    const uint32_t old_crc = he36_crc32(old, HE36_SETTINGS_LEGACY_SLOT_SIZE);

    wear_leveling_init();
    eeconfig_init();
    he36_led_config_init(eeconfig->current_profile);
#ifdef HE36_SEVEN_PROFILES
    assert(he36_settings_migrated());
    eeconfig_profile_t migrated;
    he36_read_profile(2, &migrated);
    assert(migrated.actuation_map[0].actuation_point == 72u);
    for (unsigned i = 4; i < NUM_PROFILES; ++i) {
        he36_read_profile(i, &migrated);
        assert(migrated.actuation_map[0].actuation_point == DEFAULT_ACTUATION_POINT);
        assert(migrated.keymap[0][25] != 0u);
    }
#else
    assert(he36_settings_migrated() && !he36_saved_fifth_profile);
    assert(eeconfig->profiles[2].actuation_map[0].actuation_point == 72u);
    assert(eeconfig->profiles[4].actuation_map[0].actuation_point == DEFAULT_ACTUATION_POINT);
    assert(eeconfig->profiles[4].keymap[0][25] != 0u);
#endif
    uint8_t color[3] = {0u};
    assert(he36_led_config_get_keys(2u, 0u, 0u, 1u, color) && color[0] == 14u);
    assert(he36_led_config_get_keys(4u, 0u, 0u, 1u, color) && color[0] == 24u);

    const uint8_t fifth = HE36_FIFTH_PROFILE;
    assert(EECONFIG_WRITE(current_profile, &fifth));
    uint8_t rename[64] = {HE36_COMMAND_PROFILE_NAME, 4u, 1u, 4u, 'L', 0xc3, 0xa9, 'D'};
    uint8_t reply[64];
    he36_profile_name_command(rename, reply);
    assert(reply[1] == 0u && reply[3] == 4u && memcmp(reply + 4, rename + 4, 4) == 0);
    rename[3] = 2u;
    he36_profile_name_command(rename, reply);
    assert(reply[1] != 0u);
    rename[2] = 0u;

    s_settings_fail_at = s_settings_writes + 7u;
    save(HE36_SETTINGS_FLASH_ERROR);
#ifndef HE36_SEVEN_PROFILES
    assert(!he36_saved_fifth_profile);
#else
#endif
    assert(he36_crc32(old, HE36_SETTINGS_LEGACY_SLOT_SIZE) == old_crc);
    s_settings_fail_at = 0u;
    save(HE36_SETTINGS_SAVED);
#ifndef HE36_SEVEN_PROFILES
    assert(he36_saved_fifth_profile && &CURRENT_PROFILE == he36_saved_fifth_profile);
#else
#endif

    /* Model the previous five-profile release by truncating just the FX table. */
    uint8_t *slot = s_settings_flash;
    uint32_t header[8];
    memcpy(header, slot, sizeof(header));
    assert(header[2] == sizeof(eeconfig_t) && header[3] == HE36_LED_PALETTE_SIZE);
    header[3] = HE36_LED_NAMED_PALETTE_SIZE;
    header[5] = he36_crc32(slot + HE36_SETTINGS_PAGE_SIZE, header[2] + header[3]);
    header[7] = he36_crc32(header, 7u * sizeof(uint32_t));
    memcpy(slot, header, sizeof(header));
    assert(he36_led_config_process((uint8_t[64]){HE36_COMMAND_RGB_EFFECT, 4, 0, 1,
           HE36_RGB_STATIC, 3, 0, 100, 32, 0, 0, 0, HE36_RGB_FX_GAUGE + 1}, reply));
    wear_leveling_init();
    eeconfig_init();
    he36_led_config_init(eeconfig->current_profile);
    he36_profile_name_command(rename, reply);
    assert(reply[3] == 4u && memcmp(reply + 4, rename + 4, 4) == 0);
    uint8_t get_fx[64] = {HE36_COMMAND_RGB_EFFECT, 4, 0, 0};
    assert(he36_led_config_process(get_fx, reply) && !reply[1]);
    assert(reply[13 + HE36_RGB_STATIC] == HE36_RGB_FX_OFF);

    const actuation_t draft = {.actuation_point = 12u};
    assert(EECONFIG_WRITE(profiles[4].actuation_map[0], &draft));
#ifndef HE36_SEVEN_PROFILES
    assert(!he36_saved_fifth_profile && CURRENT_PROFILE.actuation_map[0].actuation_point == 12u);
#else
    assert(CURRENT_PROFILE.actuation_map[0].actuation_point == 12u);
#endif
    uint8_t set_fx[64] = {HE36_COMMAND_RGB_EFFECT, 4, 0, 1,
                         HE36_RGB_STATIC, 3, 0, 100, 32, 0, 0, 0, HE36_RGB_FX_GAUGE + 1};
    assert(he36_led_config_process(set_fx, reply) && !reply[1]);
    save(HE36_SETTINGS_SAVED);
#ifndef HE36_SEVEN_PROFILES
    assert(he36_saved_fifth_profile && CURRENT_PROFILE.actuation_map[0].actuation_point == 12u);
#else
    assert(CURRENT_PROFILE.actuation_map[0].actuation_point == 12u);
#endif

    wear_leveling_init();
    eeconfig_init();
#ifndef HE36_SEVEN_PROFILES
    assert(!he36_settings_migrated() && &CURRENT_PROFILE == he36_saved_fifth_profile);
#else
    assert(!he36_settings_migrated());
#endif
    he36_profile_name_command(rename, reply);
    assert(reply[3] == 4u && memcmp(reply + 4, rename + 4, 4) == 0);
    assert(he36_led_config_process(get_fx, reply) && !reply[1]);
    assert(reply[13 + HE36_RGB_STATIC] == HE36_RGB_FX_GAUGE);
    assert(CURRENT_PROFILE.actuation_map[0].actuation_point == 12u);
    assert(he36_crc32(old, HE36_SETTINGS_LEGACY_SLOT_SIZE) == old_crc);

    uint8_t mute[64] = {HE36_COMMAND_INPUT_SUPPRESSION, 1u, 1u};
    he36_input_suppression_command(mute, reply);
    assert(he36_input_suppressed && reply[1] == 0u && reply[2] == 1u);
    mute[1] = 0u;
    he36_input_suppression_command(mute, reply);
    assert(he36_input_suppressed && reply[2] == 1u);
    mute[1] = 1u;
    mute[2] = 0u;
    he36_input_suppression_command(mute, reply);
    assert(!he36_input_suppressed && reply[1] == 0u && reply[2] == 0u);
}

static void cycle_sample(uint8_t key, uint8_t distance, bool pressed)
{
    key_matrix[key].distance = distance;
    key_matrix[key].is_pressed = pressed;
    layout_matrix_changed();
    layout_task();
}

static void test_profile_cycle(void)
{
    const uint8_t key = 30u;
    const uint8_t cycle = SP_PROFILE_NEXT;
    memset(key_matrix, 0, sizeof(key_matrix));
    const eeconfig_options_t options = {.raw = 0u};
    assert(EECONFIG_WRITE(options, &options));
    for (unsigned p = 0; p < NUM_PROFILES; ++p) {
        assert(EECONFIG_WRITE(profiles[p].keymap[0][key], &cycle));
    }
    assert(layout_set_profile(0u));

    cycle_sample(key, 11u, true);
    assert(eeconfig->current_profile == 1u);
    cycle_sample(key, 30u, false); /* New threshold reports a false release. */
    cycle_sample(key, 89u, true);
    cycle_sample(key, 100u, false);
    cycle_sample(key, 128u, true);
    assert(eeconfig->current_profile == 1u);

    for (uint8_t next = 2u; next <= NUM_PROFILES; ++next) {
        cycle_sample(key, 7u, false);
        cycle_sample(key, 180u, true);
        assert(eeconfig->current_profile == next % NUM_PROFILES);
    }
    cycle_sample(key, 7u, false);

    const uint8_t letter = KC_A;
    assert(EECONFIG_WRITE(profiles[1].keymap[0][key], &letter));
    cycle_sample(key, 11u, true);
    cycle_sample(key, 30u, false);
    cycle_sample(key, 89u, true);
    assert(eeconfig->current_profile == 1u && s_last_hid_keycode == 0u);
    cycle_sample(key, 7u, false);
    cycle_sample(key, 89u, true);
    assert(s_last_hid_keycode == KC_A);
    cycle_sample(key, 7u, false);
}

#ifdef HE36_RGB_SMOOTH_30FPS
static void test_30fps_clock(void)
{
    const uint32_t start = UINT32_MAX - 50u;
    he36_rgb_clock_t clock = {.deadline = start};
    uint32_t frame = 0;
    unsigned count = 0;
    for (uint32_t ms = 0; ms < 60000u; ++ms) {
        if (!he36_rgb_clock_poll(&clock, start + ms, &frame, 30u))
            continue;
        assert(frame == start + ms);
        assert(ms == 100u * (count / 3u) + 33u * (count % 3u));
        ++count;
    }
    assert(count == 1800u);
    assert(he36_rgb_clock_poll(&clock, start + 61050u, &frame, 30u) == 32u);
    assert(frame == start + 61033u);
    assert(!he36_rgb_clock_poll(&clock, start + 61050u, &frame, 30u));
}

static void test_lightbar_clock(void)
{
    const uint32_t start = UINT32_MAX - 50u;
    he36_rgb_clock_t bar = {.deadline = start};
    he36_rgb_clock_t keys = bar;
    uint32_t frame = 0;
    unsigned count = 0;
    for (uint32_t ms = 0; ms < 60000u; ++ms) {
        const bool key_due = he36_rgb_clock_poll(&keys, start + ms, &frame, 30u) != 0u;
        if (!he36_rgb_clock_poll(&bar, start + ms, &frame, 60u)) {
            assert(!key_due);
            continue;
        }
        assert(frame == start + ms);
        assert(key_due == (count % 2u == 0u));
        assert(ms == 50u * (count / 3u) + 50u * (count % 3u) / 3u);
        ++count;
    }
    assert(count == 3600u);
    assert(he36_rgb_clock_poll(&bar, start + 61050u, &frame, 60u) == 64u);
    assert(frame == start + 61050u);
    assert(!he36_rgb_clock_poll(&bar, start + 61050u, &frame, 60u));
}

#ifdef HE36_RGB_LIGHTBAR_60FPS
static void test_independent_zone_cadence(void)
{
    uint8_t response[64];
    const unsigned profile = 0u;
    s_now = 0u;
    he36_led_config_init(profile);
    uint8_t command[64] = {HE36_COMMAND_RGB_EFFECT, profile, 0u, 1u,
        HE36_RGB_BREATHING, 5u, 0u, 100u, 32u, 0u, 0u};
    assert(he36_led_config_process(command, response) && response[1] == 0u);
    command[2] = 1u;
    assert(he36_led_config_process(command, response) && response[1] == 0u);
    const unsigned keys = g_he36_rgb_frames[HE36_LED_KEYS].scheduled;
    const unsigned bar = g_he36_rgb_frames[HE36_LED_BAR].scheduled;
    const unsigned key_renders = g_he36_rgb_frames[HE36_LED_KEYS].rendered;
    const unsigned bar_renders = g_he36_rgb_frames[HE36_LED_BAR].rendered;
    for (s_now = 0u; s_now < 1000u; ++s_now)
        for (unsigned i = 0u; i < 4u; ++i)
            he36_led_config_task(profile, 0u);
    assert(g_he36_rgb_frames[HE36_LED_KEYS].scheduled - keys == 30u);
    assert(g_he36_rgb_frames[HE36_LED_BAR].scheduled - bar == 60u);
    assert(g_he36_rgb_frames[HE36_LED_KEYS].rendered - key_renders == 30u);
    assert(g_he36_rgb_frames[HE36_LED_BAR].rendered - bar_renders == 60u);
}
#endif

static void test_breathing(void)
{
    assert(he36_rgb_breathing(0) == 0u);
    assert(he36_rgb_breathing(32768) == UINT16_MAX);
    assert(he36_rgb_breathing(UINT16_MAX) == he36_rgb_breathing(1));
    for (unsigned i = 1; i < 65536u; ++i) {
        const uint16_t before = he36_rgb_breathing((uint16_t)(i - 1u));
        const uint16_t now = he36_rgb_breathing((uint16_t)i);
        assert(i <= 32768u ? now >= before : now <= before);
        assert(now == he36_rgb_breathing((uint16_t)(0u - i)));
    }
    assert(he36_rgb_breathing(256) < 16u);
    assert(UINT16_MAX - he36_rgb_breathing(32512) < 16u);
    static const unsigned periods[] = {17067u, 3200u, 2133u, 1600u, 1164u, 5120u};
    he36_rgb_settings_t effect = {.mode = HE36_RGB_BREATHING, .color = {32, 21, 8}};
    const he36_rgb_pixel_t pixel = {0};
    for (unsigned i = 0; i < sizeof(periods) / sizeof(periods[0]); ++i) {
        effect.speed = i + 1u;
        const he36_rgb_frame_t peak = he36_rgb_prepare(&effect, (periods[i] + 1u) / 2u);
        assert(peak.breathing >= 65530u);
        assert(he36_rgb_prepare(&effect, periods[i]).breathing <= 5u);
        const he36_led_rgb_t half = he36_rgb_effect(&effect, &pixel, &peak, 50u);
        assert(half.r == 16u && half.b == 4u);
        assert(he36_rgb_prepare(&effect, (uint64_t)UINT32_MAX + 1u).breathing ==
               he36_rgb_prepare(&effect, ((uint64_t)UINT32_MAX + 1u) % 51200u).breathing);
    }
}

static void test_shared_frame_and_overlay(void)
{
    uint8_t response[64];
    const unsigned profile = 0u;
    s_now = 0;
    he36_led_config_init(profile);
    uint8_t command[64] = {HE36_COMMAND_RGB_EFFECT, profile, 0u, 1u,
        HE36_RGB_BREATHING, 5u, 0u, 100u, 32u, 0u, 0u};
    assert(he36_led_config_process(command, response) && response[1] == 0u);
    command[2] = 1u;
    assert(he36_led_config_process(command, response) && response[1] == 0u);

    s_now = 300;
    const unsigned key_before = g_he36_rgb_frames[HE36_LED_KEYS].rendered;
    const unsigned bar_before = g_he36_rgb_frames[HE36_LED_BAR].rendered;
    he36_led_config_task(profile, 0u);
    assert(g_he36_rgb_frames[HE36_LED_KEYS].rendered == key_before);
    assert(g_he36_rgb_frames[HE36_LED_BAR].rendered == bar_before + 1u);
    s_now += 10u; /* The keyboard must still use the bar's original phase. */
    for (unsigned i = 0u; i < 5u; ++i) {
        he36_led_config_task(profile, 0u);
        assert(g_he36_rgb_frames[HE36_LED_KEYS].rendered == key_before);
    }
    he36_led_config_task(profile, 0u);
    assert(g_he36_rgb_frames[HE36_LED_KEYS].rendered == key_before + 1u);
    for (unsigned i = 0; i < HE36_LED_KEY_COUNT; ++i)
        assert(memcmp(&s_keys[i], &s_bar[0], sizeof(s_keys[i])) == 0);

    s_guided = true;
    he36_led_config_task(profile, 0u);
    assert(s_keys[0].g == 16u && s_keys[1].g == 0u);
    s_guided = false;
    render(profile, 0u);
    assert(s_keys[0].r && s_keys[0].g == 0u);
    assert(s_bar[0].r == s_keys[0].r);
}
#endif

#ifdef HE36_RGB_BRIGHTNESS_EXPERIMENT
static void test_saved_caps(void)
{
    uint8_t reply[64];
    uint8_t request[64] = {HE36_COMMAND_RGB_BRIGHTNESS, 1, 0, 0, 0};
    assert(he36_led_config_process(request, reply));
    assert(reply[1] == 1 && !reply[2] && reply[3] == 0 && reply[4] == 0);
    assert(he36_adc_tuning_set(6, 17));
    request[2] = 1;
    request[3] = HE36_LED_KEYS;
    request[4] = 2;
    assert(he36_led_config_process(request, reply) && !reply[2] && reply[3] == 2);
    request[3] = HE36_LED_BAR;
    request[4] = 3;
    assert(he36_led_config_process(request, reply) && !reply[2] && reply[4] == 3);
    request[4] = 4;
    assert(he36_led_config_process(request, reply) && reply[2] && reply[4] == 3);
    save(HE36_SETTINGS_SAVED);

    memset(he36_led_config_palette(), 0, HE36_LED_PALETTE_SIZE);
    memset(s_test_caps, 0, sizeof(s_test_caps));
    wear_leveling_init();
    eeconfig_init();
    he36_led_config_init(eeconfig->current_profile);
    assert(he36_led_cap_step(HE36_LED_KEYS) == 2 && he36_led_cap_step(HE36_LED_BAR) == 3);
    const he36_adc_tuning_t tuning = he36_adc_tuning_get();
    assert(tuning.sample_code == 6 && tuning.settle_us == 17);
}
#endif

#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 3
static void test_lighting_policy(void)
{
    uint8_t request[64] = {HE36_COMMAND_LIGHTING_POLICY, 0, 1};
    uint8_t response[64];
    he36_led_config_init(0);
    assert(he36_led_key_order[HE36_CAPS_LED_CHAIN_INDEX] == 13u);
    assert(he36_led_config_process(request, response));
    assert(response[1] == 0u && response[3] == 0u && (response[10] & 15u) == 12u);

    request[1] = 1;
    request[3] = 2;
    assert(he36_led_config_process(request, response) && response[1] != 0u);
    assert(response[3] == 0u);
    request[3] = 1;
    assert(he36_led_config_process(request, response) && response[1] == 0u);
    he36_led_config_task(0, 0);
    assert(!s_caps_indicator);
    s_host_led_valid = true;
    s_host_leds = 2;
    he36_led_config_task(0, 0);
    assert(s_caps_indicator);
    assert(s_applied_caps_color.r == 32 && s_applied_caps_color.g == 32 &&
           s_applied_caps_color.b == 32);
    he36_led_config_task(1, 1);
    assert(s_caps_indicator);
    s_guided = true;
    he36_led_config_task(1, 1);
    assert(!s_caps_indicator);
    s_guided = false;
    he36_led_config_task(1, 1);
    assert(s_caps_indicator);
    s_host_leds = 0;
    he36_led_config_task(1, 1);
    assert(!s_caps_indicator);
    s_host_led_valid = false;
}

#if HE36_COMPAT_STAGE >= 4
static void test_lighting_timeout(void)
{
    const uint32_t start = UINT32_MAX - 50u;
    s_now = start;
    he36_led_config_init(0);
    uint8_t request[64] = {HE36_COMMAND_LIGHTING_POLICY, 1, 1, 1, 0, 1};
    uint8_t reply[64];
    assert(he36_led_config_process(request, reply) && reply[1] == 0u);
    he36_led_config_task(0, 0);
    s_now = start + 999u;
    he36_led_config_task(0, 0);
    assert(s_zone_allowed[0] && s_zone_allowed[1]);
    s_now++;
    he36_led_config_task(0, 0);
    assert(!s_zone_allowed[0] && s_zone_allowed[1]);
    s_host_led_valid = true;
    s_host_leds = 2;
    he36_led_config_task(0, 0);
    assert(!s_zone_allowed[0] && !s_caps_indicator);
    he36_lighting_physical_edge(35u, false, HE36_LIGHTING_MOTION_ON);
    he36_led_config_task(0, 0);
    assert(s_zone_allowed[0] && s_caps_indicator);
    s_now += 6000u;
    he36_led_config_task(0, 0);
    assert(s_zone_allowed[0]);
    he36_lighting_physical_edge(35u, false, HE36_LIGHTING_MOTION_OFF);
    request[4] = 1;
    assert(he36_led_config_process(request, reply) && reply[1] == 0u);
    he36_led_config_task(0, 0);
    s_now += 1000u;
    he36_led_config_task(0, 0);
    assert(!s_zone_allowed[0] && !s_zone_allowed[1]);
    s_guided = true;
    he36_led_config_task(0, 0);
    assert(s_zone_allowed[0] && s_zone_allowed[1] && !s_caps_indicator);
    s_now += 6000u;
    s_guided = false;
    he36_led_config_task(0, 0);
    assert(s_zone_allowed[0] && s_zone_allowed[1] && s_caps_indicator);
    s_now += 1000u;
    he36_led_config_task(0, 0);
    assert(!s_zone_allowed[0] && !s_zone_allowed[1]);
    request[5] = 0;
    assert(he36_led_config_process(request, reply) && reply[1] == 0u);
    he36_led_config_task(0, 0);
    assert(s_zone_allowed[0] && s_zone_allowed[1]);
    s_host_led_valid = false;
}
#endif
#endif

#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 5
static void boot_settings(void)
{
    memset(he36_led_config_palette(), 0, HE36_LED_PALETTE_SIZE);
    wear_leveling_init();
    eeconfig_init();
    he36_led_config_init(eeconfig->current_profile);
}

static void test_lamp_policy(void)
{
    memset(s_settings_flash, 0xff, sizeof(s_settings_flash));
    s_host_led_valid = false;
    boot_settings();
    uint8_t query[64] = {HE36_COMMAND_LIGHTING_POLICY, 0, 1};
    uint8_t reply[64];
    assert(he36_led_config_process(query, reply) && reply[1] == 0u);
    assert((reply[10] & 0x20u) && !reply[14] && !he36_lighting_lamp_enabled());
    assert(!he36_lighting_update_power(false));
    assert(he36_lighting_update_power(true));

    /* Opt in, request both zones to sleep after one second and save. */
    uint8_t set[64] = {HE36_COMMAND_LIGHTING_POLICY, 3, 1, 1, 1, 1,
                       0, 0, 0, 4, 5, 6, 1};
    assert(he36_led_config_process(set, reply) && reply[1] == 0u);
    assert(reply[14] == 1u && he36_lighting_lamp_enabled());
    save(HE36_SETTINGS_SAVED);
    s_now = UINT32_MAX - 499u;
    boot_settings();
    assert(he36_led_config_process(query, reply) && reply[1] == 0u);
    assert(reply[14] == 1u && he36_lighting_lamp_enabled());
    assert(reply[3] == 1u && reply[4] == 1u && reply[5] == 1u);
    assert(reply[11] == 4u && reply[12] == 5u && reply[13] == 6u);

    /* A bad lamp byte must reject the entire policy, including Caps color. */
    set[3] = set[4] = set[5] = 0u;
    set[9] = 21u;
    set[12] = 2u;
    assert(he36_led_config_process(set, reply) && reply[1] != 0u);
    assert(he36_led_config_process(query, reply) && reply[1] == 0u);
    assert(reply[3] == 1u && reply[4] == 1u && reply[5] == 1u);
    assert(reply[11] == 4u && reply[14] == 1u && he36_lighting_lamp_enabled());
    assert(he36_settings_journal_begin() == HE36_SETTINGS_SAVED);

    /* A cached Caps report survives suspend but does not overlay the lamp.
     * Changing the USB power state must not restart the idle deadline. */
    s_host_led_valid = true;
    s_host_leds = 2u;
    assert(he36_lighting_update_power(true));
    he36_led_config_task(0, 0);
    assert(s_caps_indicator);
    s_now += 999u;
    assert(he36_lighting_update_power(false));
    he36_led_config_task(0, 0);
    assert(s_zone_allowed[0] && s_zone_allowed[1] && !s_caps_indicator);
    assert(he36_lighting_update_power(true));
    he36_led_config_task(0, 0);
    assert(s_caps_indicator);
    assert(he36_lighting_update_power(false));
    s_host_led_valid = false;
    s_host_leds = 0u;
    ++s_now;
    he36_led_config_task(0, 0);
    assert(!s_zone_allowed[0] && !s_zone_allowed[1] && he36_lighting_lamp_enabled());
    he36_lighting_physical_edge(18u, true, HE36_LIGHTING_MOTION_ON);
    he36_led_config_task(0, 0);
    assert(s_zone_allowed[0] && s_zone_allowed[1]);
    he36_lighting_physical_edge(18u, false, HE36_LIGHTING_MOTION_OFF);
    he36_led_config_task(0, 0);
    s_now += 1000u;
    he36_led_config_task(0, 0);
    assert(!s_zone_allowed[0] && !s_zone_allowed[1]);

    /* Legacy writers lack a lamp field. A zero timeout keeps both zones on. */
    set[12] = 0u;
    for (set[1] = 1u; set[1] <= 2u; ++set[1]) {
        assert(he36_led_config_process(set, reply) && reply[1] == 0u);
        assert(reply[14] == 1u && he36_lighting_lamp_enabled());
    }
    he36_led_config_task(0, 0);
    s_now += 86400000u;
    he36_led_config_task(0, 0);
    assert(s_zone_allowed[0] && s_zone_allowed[1]);
    save(HE36_SETTINGS_SAVED);
    /* Changing the lamp byte alone must mark the journal dirty. */
    set[1] = 3u;
    assert(he36_led_config_process(set, reply) && reply[1] == 0u);
    assert(!reply[14] && !he36_lighting_lamp_enabled());
    save(HE36_SETTINGS_SAVED);
    boot_settings();
    assert(!he36_lighting_lamp_enabled());
}

static void test_lighting_persistence(void)
{
    memset(s_settings_flash, 0xff, sizeof(s_settings_flash));
    boot_settings();
    const uint8_t color[3] = {11, 12, 13};
    assert(he36_led_config_set_keys(0, 0, 0, 1, color));
    assert(he36_adc_tuning_set(6, 17));
    uint8_t *const palette = he36_led_config_palette();
    const he36_settings_data_t previous = {
#ifndef HE36_SEVEN_PROFILES
        .config = wl_cache,
#endif
        .config_size = sizeof(eeconfig_t),
        .lighting = palette,
        .lighting_size = HE36_LED_ADC_TUNING_PREFIX_SIZE,
    };
    assert(!he36_settings_journal_load(&previous));
    save(HE36_SETTINGS_SAVED);
    boot_settings();
    assert(he36_settings_journal_begin() == HE36_SETTINGS_SAVED);

    uint8_t request[64] = {HE36_COMMAND_LIGHTING_POLICY, 0, 1};
    uint8_t response[64], restored[3];
    assert(he36_led_config_process(request, response) && response[1] == 0u);
    assert(!response[3] && !response[4] && !response[5]);
    assert(he36_led_config_get_keys(0, 0, 0, 1, restored));
    assert(memcmp(color, restored, sizeof(color)) == 0);
    assert(he36_adc_tuning_get().sample_code == 6u && he36_adc_tuning_get().settle_us == 17u);

    request[1] = 1;
    request[3] = request[4] = 1;
    request[5] = 0x80;
    request[6] = 0x51;
    request[7] = 0x01; /* 86400 seconds */
    assert(he36_led_config_process(request, response) && response[1] == 0u);
    request[5]++;
    assert(he36_led_config_process(request, response) && response[1] != 0u);
    save(HE36_SETTINGS_SAVED);

    /* A previous-size reader can still read the retained previous record. */
    assert(he36_settings_journal_load(&previous));
    assert(he36_adc_tuning_get().sample_code == 6u && he36_adc_tuning_get().settle_us == 17u);
    boot_settings();
    request[1] = 0;
    assert(he36_led_config_process(request, response) && response[1] == 0u);
    assert(response[3] == 1 && response[4] == 1);
    assert(response[5] == 0x80 && response[6] == 0x51 && response[7] == 1);
    assert(he36_settings_journal_begin() == HE36_SETTINGS_SAVED);

    /* Seed a previous build's eight-byte policy with the original preferences. */
    he36_settings_data_t old_lighting = previous;
    old_lighting.lighting_size = HE36_LED_LIGHTING_PREFIX_SIZE;
    memset(s_settings_flash, 0xff, sizeof(s_settings_flash));
    assert(!he36_settings_journal_load(&old_lighting));
    memcpy(palette + HE36_LED_ADC_TUNING_PREFIX_SIZE,
           (const uint8_t[]){1, 1, 1, 0, 120, 0, 0, 0}, HE36_LIGHTING_POLICY_SIZE);
    he36_settings_journal_changed();
    save(HE36_SETTINGS_SAVED);
    boot_settings();
    assert(he36_led_config_process(request, response) && response[1] == 0u);
    assert(response[3] == 1u && response[4] == 1u && response[5] == 120u);
    assert(!response[14] && !he36_lighting_lamp_enabled());
    assert((response[10] & 0x10u) && response[11] == 32u &&
           response[12] == 32u && response[13] == 32u);
    assert(he36_settings_journal_begin() == HE36_SETTINGS_SAVED);

    request[1] = 2;
    request[5] = 120;
    request[6] = request[7] = 0;
    request[9] = 5;
    request[10] = 32;
    request[11] = 33;
    assert(he36_led_config_process(request, response) && response[1] != 0u);
    assert(response[13] == 32u);
    request[11] = 19;
    assert(he36_led_config_process(request, response) && response[1] == 0u);
    assert(response[11] == 5u && response[12] == 32u && response[13] == 19u);
    s_host_led_valid = true;
    s_host_leds = 2;
    he36_led_config_task(0, 0);
    assert(s_caps_indicator && s_applied_caps_color.r == 5u &&
           s_applied_caps_color.g == 32u && s_applied_caps_color.b == 19u);
    s_host_led_valid = false;
    request[1] = 1;
    request[5] = 121;
    assert(he36_led_config_process(request, response) && response[1] == 0u);
    assert(response[11] == 5u && response[12] == 32u && response[13] == 19u);
    save(HE36_SETTINGS_SAVED);
    boot_settings();
    request[1] = 0;
    assert(he36_led_config_process(request, response) && response[1] == 0u);
    assert(response[5] == 121u && response[11] == 5u && response[12] == 32u && response[13] == 19u);

    palette[HE36_LED_LIGHTING_PREFIX_SIZE] = 0xff;
    he36_settings_journal_changed();
    save(HE36_SETTINGS_SAVED);
    boot_settings();
    assert(he36_led_config_process(request, response) && response[1] == 0u);
    assert(response[5] == 121u && response[11] == 32u && response[12] == 32u && response[13] == 32u);

    palette[HE36_LED_ADC_TUNING_PREFIX_SIZE] = 0xff;
    he36_settings_journal_changed();
    save(HE36_SETTINGS_SAVED);
    boot_settings();
    assert(he36_led_config_process(request, response) && response[1] == 0u);
    assert(!response[3] && !response[4] && !response[5]);
    assert(he36_led_config_get_keys(0, 0, 0, 1, restored));
    assert(memcmp(color, restored, sizeof(color)) == 0);
    assert(he36_adc_tuning_get().sample_code == 6u && he36_adc_tuning_get().settle_us == 17u);
    assert(he36_settings_journal_begin() == HE36_SETTINGS_SAVED);
}
#endif

#ifdef HE36_CALIBRATION_FLASH_WRITES
static void test_flash_gate(void)
{
    const unsigned writes = s_settings_writes;
    const unsigned pages = s_cal_pages;
    s_transport_safe = false;
    s_cal_waiting = true;
    he36_settings_journal_changed();
    assert(he36_settings_journal_begin() == HE36_SETTINGS_BUSY);
    he36_settings_task();
    assert(s_settings_writes == writes && s_cal_pages == pages);
    s_transport_safe = true;
    for (unsigned i = 0; i < 132u && he36_settings_journal_status() == HE36_SETTINGS_BUSY; ++i)
        he36_settings_task();
    assert(he36_settings_journal_status() == HE36_SETTINGS_SAVED && s_settings_writes > writes);
    s_transport_safe = false;
    he36_settings_task();
    assert(s_cal_pages == pages && s_cal_waiting);
    s_transport_safe = true;
    he36_settings_task();
    assert(s_cal_pages == pages + 1u && !s_cal_waiting);
}
#endif

#include "test_palette_migration.h"
#ifdef HE36_SEVEN_PROFILES
#include "test_profile_cache.h"
#include "test_profile_migration.h"
#endif
int main(void)
{
    test_palette_migration();
    test_install();
    test_renderer();
    test_precomputed_geometry();
    test_depth_overlays();
    test_adc_window();
    test_profile();
    memset(s_settings_flash, 0xff, sizeof(s_settings_flash));
    test_adc_tuning_command();
    test_five_profile_storage();
    test_profile_cycle();
#ifdef HE36_RGB_BRIGHTNESS_EXPERIMENT
    test_saved_caps();
#endif
#ifdef HE36_RGB_SMOOTH_30FPS
    test_30fps_clock();
    test_lightbar_clock();
#ifdef HE36_RGB_LIGHTBAR_60FPS
    test_independent_zone_cadence();
#endif
    test_breathing();
    test_shared_frame_and_overlay();
#endif
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 3
    test_lighting_policy();
#if HE36_COMPAT_STAGE >= 4
    test_lighting_timeout();
#endif
#endif
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 5
    test_lighting_persistence();
    test_lamp_policy();
#endif
#ifdef HE36_CALIBRATION_FLASH_WRITES
    test_flash_gate();
#endif
#ifdef HE36_SEVEN_PROFILES
    test_profile_cache();
    test_profile_migration();
#endif
    puts("RGB, settings, suppression, and physical profile-cycle checks passed");
    return 0;
}
