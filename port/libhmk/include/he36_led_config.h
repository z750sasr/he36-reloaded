/* HE36 per-profile LED palettes and raw-HID command IDs. */
#ifndef HE36_LED_CONFIG_H
#define HE36_LED_CONFIG_H

#include <stdint.h>

#include "he36_led_strip.h"

#define HE36_LED_LEGACY_PROFILES 4u
#define HE36_LED_BASE_BYTES ((HE36_LED_KEY_COUNT + HE36_LED_BAR_COUNT) * sizeof(he36_led_rgb_t))
#define HE36_FN_LAYERS 2u
#define HE36_FN_MASK_BYTES ((HE36_LED_KEY_COUNT + 7u) / 8u)
#define HE36_LED_LAYER_BYTES (HE36_LED_BASE_BYTES + HE36_FN_LAYERS * \
    (HE36_LED_KEY_COUNT * sizeof(he36_led_rgb_t) + HE36_FN_MASK_BYTES) + 1u)
#define HE36_LED_BASE_PALETTE_SIZE (HE36_LED_LEGACY_PROFILES * HE36_LED_BASE_BYTES)
#define HE36_LED_LAYER_PALETTE_SIZE (HE36_LED_LEGACY_PROFILES * HE36_LED_LAYER_BYTES)
#ifdef HE36_RGB_EFFECTS
#include "he36_rgb_effects.h"
#define HE36_LED_CONFIG_PROFILES 5u
#define HE36_PROFILE_NAME_BYTES 24u
#define HE36_LED_RGB_BYTES (HE36_LED_LAYER_BYTES + 2u * sizeof(he36_rgb_settings_t) + \
    HE36_FN_LAYERS * (HE36_LED_BAR_COUNT * sizeof(he36_led_rgb_t) + 1u))
#define HE36_LED_RGB_PALETTE_SIZE (HE36_LED_LEGACY_PROFILES * HE36_LED_RGB_BYTES)
#define HE36_LED_NAMED_PALETTE_SIZE (HE36_LED_CONFIG_PROFILES * \
    (HE36_LED_RGB_BYTES + HE36_PROFILE_NAME_BYTES + 1u))
#define HE36_LED_PALETTE_SIZE (HE36_LED_NAMED_PALETTE_SIZE + \
    HE36_LED_CONFIG_PROFILES * HE36_RGB_KEY_PRESETS)
void he36_led_config_migrate_palette(void);
void he36_profile_name_command(const uint8_t request[64], uint8_t response[64]);
void he36_profile_clear_name(uint8_t profile);
#else
#define HE36_LED_CONFIG_PROFILES HE36_LED_LEGACY_PROFILES
#define HE36_LED_PALETTE_SIZE HE36_LED_LAYER_PALETTE_SIZE
#endif
#define HE36_MOUSE_SPEED_MAX 16u

#ifdef HE36_PERSISTENT_SETTINGS
void *he36_led_config_palette(void);
void he36_led_config_palette_loaded(void);
#endif
#define HE36_LED_CONFIG_SET_MAX 20u
#define HE36_LED_CONFIG_GET_MAX 19u

enum {
    HE36_COMMAND_GET_LED_KEYS = 0x90,
    HE36_COMMAND_SET_LED_KEYS = 0x91,
    HE36_COMMAND_GET_LED_BAR = 0x92,
    HE36_COMMAND_SET_LED_BAR = 0x93,
    HE36_COMMAND_MOUSE_SPEED = 0x95,
    HE36_COMMAND_SCAN_STATS = 0x96,
    HE36_COMMAND_RGB_EFFECT = 0x9A,
    HE36_COMMAND_PROFILE_NAME = 0x9B,
    HE36_COMMAND_INPUT_SUPPRESSION = 0x9C,
    HE36_COMMAND_SET_ACTIVE_PROFILE = 0x9D,
};

/* Colors are indexed by sensor key number, not LED-chain position. */
void he36_led_config_init(uint8_t profile);
void he36_led_config_task(uint8_t profile, uint8_t layer);
uint8_t he36_mouse_speed(uint8_t profile);
void he36_scan_stats_command(uint8_t response[64]);
int he36_led_config_process(const uint8_t request[64], uint8_t response[64]);

int he36_led_config_get_keys(uint8_t profile, uint8_t layer, uint8_t offset, uint8_t count,
                             uint8_t *rgb);
int he36_led_config_set_keys(uint8_t profile, uint8_t layer, uint8_t offset, uint8_t count,
                             const uint8_t *rgb);
int he36_led_config_get_bar(uint8_t profile, uint8_t layer, uint8_t offset, uint8_t count,
                            uint8_t *rgb);
int he36_led_config_set_bar(uint8_t profile, uint8_t layer, uint8_t offset, uint8_t count,
                            const uint8_t *rgb);

#endif /* HE36_LED_CONFIG_H */
