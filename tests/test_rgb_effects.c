#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "he36_iwdg.h"
#include "eeconfig.h"
#include "he36_adc.h"
#include "he36_led_config.h"
#include "he36_led_map.h"
#include "he36_platform.h"
#include "he36_settings.h"
#include "he36_settings_journal.h"
#include "advanced_keys.h"
#include "deferred_actions.h"
#include "hardware/hardware.h"
#include "hid.h"
#include "keycodes.h"
#include "layout.h"
#include "matrix.h"
#include "xinput.h"

const uint32_t __rgb_lma[128] = {0x12345678u, [64] = 0x76543210u};
static uint8_t s_flash[sizeof(__rgb_lma)];
static unsigned s_operations, s_fail_at;
static uint32_t s_now;
static uint32_t s_reset_flags;
static uint8_t s_settings_flash[HE36_SETTINGS_FLASH_END - HE36_SETTINGS_FLASH_START];
static unsigned s_settings_writes, s_settings_fail_at;
static he36_led_rgb_t s_keys[HE36_LED_KEY_COUNT], s_bar[HE36_LED_BAR_COUNT];
key_state_t key_matrix[NUM_KEYS];
static uint8_t s_last_hid_keycode;

void advanced_key_init(void) {}
void advanced_key_clear(void) {}
void advanced_key_process(const advanced_key_event_t *event) { (void)event; }
void advanced_key_tick(bool pressed) { (void)pressed; }
void deferred_action_process(void) {}
void hid_keycode_add(uint8_t keycode) { s_last_hid_keycode = keycode; }
void hid_keycode_remove(uint8_t keycode) { (void)keycode; }
void hid_send_reports(void) {}
void xinput_process(uint8_t key) { (void)key; }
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
int he36_led_clock_change_safe(void) { return 1; }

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

static void test_renderer(void)
{
    he36_rgb_settings_t effect = {.speed = 3u, .color = {32u, 21u, 8u}};
    he36_rgb_pixel_t pixel = {.x = 70u, .y = 90u, .index = 4u, .held = 1u};
    for (uint8_t mode = 1u; mode <= HE36_RGB_PALETTE_CYCLE; ++mode) {
        effect.mode = mode;
        int visible = 0;
        for (uint32_t time = 0u; time < 9000u; time += 25u) {
            pixel.origin_age = time % 800u;
            const he36_led_rgb_t color = he36_rgb_effect(&effect, &pixel, time);
            assert(color.r <= 32u && color.g <= 32u && color.b <= 32u);
            visible |= color.r || color.g || color.b;
        }
        if (!visible) fprintf(stderr, "RGB mode %u produced no light\n", (unsigned)mode);
        assert(visible);
    }
    effect.mode = HE36_RGB_WAVES;
    const he36_led_rgb_t forward = he36_rgb_effect(&effect, &pixel, 400u);
    effect.flags = HE36_RGB_REVERSE;
    assert(he36_rgb_effect(&effect, &pixel, 400u).r != forward.r);
    effect.mode = HE36_RGB_RIPPLES;
    pixel.origin_age = UINT16_MAX;
    assert(he36_rgb_effect(&effect, &pixel, 0u).r == 0u);
    effect.mode = HE36_RGB_SPECTRUM;
    effect.speed = 1u;
    effect.flags = 0u;
    const he36_led_rgb_t slow = he36_rgb_effect(&effect, &pixel, 100u);
    assert(slow.r == 32u && slow.g == 2u && slow.b == 0u);
    effect.mode = HE36_RGB_SINGLE_POINT;
    effect.flags = HE36_RGB_RAINBOW;
    const he36_led_rgb_t rainbow = he36_rgb_effect(&effect, &pixel, 100u);
    pixel.x += 120u;
    const he36_led_rgb_t rainbow_2 = he36_rgb_effect(&effect, &pixel, 100u);
    assert(memcmp(&rainbow, &rainbow_2, sizeof(rainbow)) != 0);
}

static void render(uint8_t profile, uint8_t layer)
{
    s_now += 25u;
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
    /* 12 us is 216 ticks at a 144 MHz system clock. */
    assert(!he36_adc_pass_settled(360u, 216u, 12u, 12u));
    assert(!he36_adc_pass_settled(617u, 216u, 12u, 12u));
    assert(he36_adc_pass_settled(618u, 216u, 12u, 12u));
    assert(!he36_adc_pass_settled(720u, 216u, 12u, 8u));
    assert(he36_adc_pass_settled(738u, 216u, 12u, 8u));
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

static void make_legacy_record(void)
{
    const unsigned profile_end = offsetof(eeconfig_t, profiles[HE36_FIFTH_PROFILE]);
    const unsigned config_size = profile_end + sizeof(uint32_t);
    const uint32_t end_magic = EECONFIG_MAGIC_END;
    const uint16_t old_version = 0x0105;
    uint8_t *slot = s_settings_flash + HE36_SETTINGS_LEGACY_START - HE36_SETTINGS_FLASH_START;
    uint8_t *payload = slot + HE36_SETTINGS_PAGE_SIZE;
    memcpy(payload, wl_cache, profile_end);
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
    assert(he36_settings_migrated() && !he36_saved_fifth_profile);
    assert(eeconfig->profiles[2].actuation_map[0].actuation_point == 72u);
    assert(eeconfig->profiles[4].actuation_map[0].actuation_point == DEFAULT_ACTUATION_POINT);
    assert(eeconfig->profiles[4].keymap[0][25] != 0u);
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
    assert(!he36_saved_fifth_profile);
    assert(he36_crc32(old, HE36_SETTINGS_LEGACY_SLOT_SIZE) == old_crc);
    s_settings_fail_at = 0u;
    save(HE36_SETTINGS_SAVED);
    assert(he36_saved_fifth_profile && &CURRENT_PROFILE == he36_saved_fifth_profile);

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
    assert(!he36_saved_fifth_profile && CURRENT_PROFILE.actuation_map[0].actuation_point == 12u);
    uint8_t set_fx[64] = {HE36_COMMAND_RGB_EFFECT, 4, 0, 1,
                         HE36_RGB_STATIC, 3, 0, 100, 32, 0, 0, 0, HE36_RGB_FX_GAUGE + 1};
    assert(he36_led_config_process(set_fx, reply) && !reply[1]);
    save(HE36_SETTINGS_SAVED);
    assert(he36_saved_fifth_profile && CURRENT_PROFILE.actuation_map[0].actuation_point == 12u);

    wear_leveling_init();
    eeconfig_init();
    assert(!he36_settings_migrated() && &CURRENT_PROFILE == he36_saved_fifth_profile);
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

int main(void)
{
    test_install();
    test_renderer();
    test_depth_overlays();
    test_adc_window();
    test_profile();
    test_five_profile_storage();
    test_profile_cycle();
    puts("RGB, settings, suppression, and physical profile-cycle checks passed");
    return 0;
}
