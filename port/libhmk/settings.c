
#include "he36_settings.h"

#include <stddef.h>
#include "eeconfig.h"
#include "he36_led_config.h"
#ifdef HE36_PER_KEY_CALIBRATION
#include "he36_calibration.h"
#endif
#ifdef HE36_ADC_DMA_IRQ_SCAN
#include "he36_sensor.h"
#endif
#include "he36_platform.h"
#include "he36_sensor.h"

_Static_assert(sizeof(eeconfig_t) + HE36_LED_PALETTE_SIZE
               <= HE36_SETTINGS_SLOT_SIZE - HE36_SETTINGS_PAGE_SIZE,
               "HE36 configuration must fit one settings slot");

#ifdef HE36_RGB_EFFECTS
#define FIFTH_PROFILE_OFFSET offsetof(eeconfig_t, profiles[HE36_FIFTH_PROFILE])
#define LEGACY_CONFIG_SIZE (FIFTH_PROFILE_OFFSET + sizeof(uint32_t))
_Static_assert(NUM_PROFILES == HE36_LED_CONFIG_PROFILES, "lighting profile count");
_Static_assert(LEGACY_CONFIG_SIZE + HE36_LED_RGB_PALETTE_SIZE <=
               HE36_SETTINGS_LEGACY_SLOT_SIZE - HE36_SETTINGS_PAGE_SIZE,
               "legacy record exceeds its slot");

#ifdef HE36_SEVEN_PROFILES
#include "he36_profile_cache.h"
#define FIVE_CONFIG_SIZE (offsetof(eeconfig_t, profiles[5]) + sizeof(uint32_t))
_Static_assert(LEGACY_CONFIG_SIZE == 5010u && FIVE_CONFIG_SIZE == 6240u &&
               sizeof(eeconfig_t) == 8700u, "journal migration ABI");
#else
const eeconfig_profile_t *he36_saved_fifth_profile;
#endif
bool he36_input_suppressed;
static bool s_migrated;

bool he36_settings_migrated(void) { return s_migrated; }

#ifdef HE36_SEVEN_PROFILES
bool he36_profiles_validate(const uint8_t *record, uint32_t size, uint32_t lighting)
{
    he36_global_t header;
    uint32_t end;
    const unsigned count = size == sizeof(eeconfig_t) ? 7u : size == FIVE_CONFIG_SIZE ? 5u : 4u;
    if (size != sizeof(eeconfig_t) && size != FIVE_CONFIG_SIZE && size != LEGACY_CONFIG_SIZE)
        return false;
    memcpy(&header, record, sizeof(header));
    memcpy(&end, record + size - sizeof(end), sizeof(end));
    if (header.magic_start != EECONFIG_MAGIC_START || end != EECONFIG_MAGIC_END ||
        header.version != (count == 7 ? EECONFIG_VERSION : count == 5 ? 0x0106 : 0x0105) ||
        header.current_profile >= count || header.last_non_default_profile >= count)
        return false;

    if (count == 7)
        return lighting == HE36_LED_PALETTE_SIZE || lighting == HE36_LED_NAMED_PALETTE_SIZE ||
               lighting == HE36_LED_PRE_TUNING_PALETTE_SIZE ||
               lighting == HE36_LED_ADC_TUNING_PREFIX_SIZE
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 5
               || lighting == HE36_LED_LIGHTING_PREFIX_SIZE
#endif
               ;
    return lighting == HE36_LED_BASE_PALETTE_SIZE || lighting == HE36_LED_LAYER_PALETTE_SIZE ||
           lighting == HE36_LED_RGB_PALETTE_SIZE || lighting == HE36_LED_FIVE_NAMED_SIZE ||
           lighting == HE36_LED_FIVE_PRE_TUNING_SIZE ||
           (count == 5 && (lighting == HE36_LED_FIVE_ADC_SIZE ||
                           lighting == HE36_LED_FIVE_POLICY_SIZE ||
                           lighting == HE36_LED_FIVE_PALETTE_SIZE));
}
#else
static void use_saved_fifth_profile(void)
{
    const eeconfig_t *saved = he36_settings_journal_config();
    he36_saved_fifth_profile = saved ? &saved->profiles[HE36_FIFTH_PROFILE] : NULL;
}

static bool migrate_four_profiles(void)
{
    eeconfig_t *config = (eeconfig_t *)wl_cache;
    uint32_t old_magic_end;
    memcpy(&old_magic_end, wl_cache + FIFTH_PROFILE_OFFSET, sizeof(old_magic_end));
    if (config->magic_start != EECONFIG_MAGIC_START ||
        config->version != 0x0105 || old_magic_end != EECONFIG_MAGIC_END ||
        config->current_profile >= HE36_FIFTH_PROFILE ||
        config->last_non_default_profile >= HE36_FIFTH_PROFILE) {
        return false;
    }
    config->magic_end = old_magic_end;
    config->version = EECONFIG_VERSION;
    he36_led_config_migrate_palette();
    return true;
}
#endif
#endif

void he36_settings_init(void)
{
#ifdef HE36_RGB_EFFECTS
    uint32_t loaded_config_size;
    s_migrated = false;
#ifdef HE36_SEVEN_PROFILES
    uint32_t loaded_lighting_size;
#else
    he36_saved_fifth_profile = NULL;
#endif
#endif
    const he36_settings_data_t data = {
#ifdef HE36_SEVEN_PROFILES
        .loaded_lighting_size = &loaded_lighting_size,
#else
        .config = wl_cache,
#endif
        .config_size = sizeof(eeconfig_t),
        .lighting = he36_led_config_palette(),
        .lighting_size = HE36_LED_PALETTE_SIZE,
        .legacy_lighting_size = HE36_LED_BASE_PALETTE_SIZE,
#ifdef HE36_RGB_EFFECTS
        .layer_lighting_size = HE36_LED_LAYER_PALETTE_SIZE,
        .rgb_lighting_size = HE36_LED_RGB_PALETTE_SIZE,
        .named_lighting_size = HE36_LED_NAMED_PALETTE_SIZE,
        .pre_tuning_lighting_size = HE36_LED_PRE_TUNING_PALETTE_SIZE,
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 5
        .adc_tuning_lighting_size = HE36_LED_ADC_TUNING_PREFIX_SIZE,
        .lighting_policy_size = HE36_LED_LIGHTING_PREFIX_SIZE,
#endif
        .legacy_config_size = LEGACY_CONFIG_SIZE,
        .loaded_config_size = &loaded_config_size,
#endif
    };
    if (he36_settings_journal_load(&data)) {
#ifdef HE36_SEVEN_PROFILES
        s_migrated = loaded_config_size != sizeof(eeconfig_t);
        if (s_migrated) {
            if (loaded_lighting_size <= HE36_LED_RGB_PALETTE_SIZE)
                he36_led_config_migrate_palette();
            else
                he36_led_config_migrate_five();
        }
        he36_led_config_palette_loaded();
#else
        const eeconfig_t *config = (const eeconfig_t *)wl_cache;
#ifdef HE36_RGB_EFFECTS
        const bool legacy = loaded_config_size == LEGACY_CONFIG_SIZE;
        s_migrated = legacy && migrate_four_profiles();
        if ((!legacy || s_migrated) &&
            config->magic_start == EECONFIG_MAGIC_START &&
            config->version == EECONFIG_VERSION && config->magic_end == EECONFIG_MAGIC_END &&
            config->current_profile < NUM_PROFILES &&
            config->last_non_default_profile < NUM_PROFILES) {
            use_saved_fifth_profile();
#else
        if (config->current_profile < NUM_PROFILES &&
            config->last_non_default_profile < NUM_PROFILES) {
#endif
            he36_led_config_palette_loaded();
        } else {
            /* Keep the good CRC's generation for the next Save, but never
             * let malformed profile indices reach libhmk on this boot. */
            memset(wl_cache, 0xFF, WL_VIRTUAL_SIZE);
            he36_settings_journal_changed();
        }
#endif
    }
}

void he36_settings_changed(void)
{
    he36_settings_journal_changed();
}

void he36_settings_config_changed(uint32_t offset, uint32_t length)
{
#if defined(HE36_RGB_EFFECTS) && !defined(HE36_SEVEN_PROFILES)
    if (offset < FIFTH_PROFILE_OFFSET + sizeof(eeconfig_profile_t) &&
        offset + length > FIFTH_PROFILE_OFFSET) {
        he36_saved_fifth_profile = NULL;
    }
#else
    (void)offset;
    (void)length;
#endif
    he36_settings_changed();
}

#ifdef HE36_USB_REMOTE_WAKEUP
#include "he36_usb_session.h"
#endif

void he36_settings_task(void)
{
    (void)he36_settings_task_at(he36_millis());
}

bool he36_settings_task_at(uint32_t now)
{
#ifdef HE36_USB_REMOTE_WAKEUP
    if (he36_usb_flash_deferred())
        return false;
#endif
    static uint32_t last_page_end;
    static bool page_gap_pending = true;
#ifdef HE36_PER_KEY_CALIBRATION
    he36_cal_tick(now);
#else
    (void)now;
#endif
    /* Read the microsecond clock only during the minimum inter-page gap.
     * Calibration's millisecond clock still advances on every eligible pass. */
    if (page_gap_pending) {
        if ((uint32_t)((uint32_t)he36_micros() - last_page_end) < 2000u)
            return false;
        page_gap_pending = false;
    }
    if (he36_settings_journal_status() == HE36_SETTINGS_BUSY &&
        he36_led_clock_change_safe()) {
#ifdef HE36_ADC_DMA_IRQ_SCAN
        he36_sensor_pause();
#endif
        he36_settings_journal_task();
#ifdef HE36_ADC_DMA_IRQ_SCAN
        he36_sensor_resume();
#endif
#if defined(HE36_RGB_EFFECTS) && !defined(HE36_SEVEN_PROFILES)
        if (he36_settings_journal_status() == HE36_SETTINGS_SAVED) {
            use_saved_fifth_profile();
        }
#endif
        last_page_end = (uint32_t)he36_micros();
        page_gap_pending = true;
#ifdef HE36_PER_KEY_CALIBRATION
        he36_cal_pause_observations();
#endif
        return true;
    }
#ifdef HE36_CALIBRATION_FLASH_WRITES
    else if (he36_settings_journal_status() != HE36_SETTINGS_BUSY &&
             he36_led_clock_change_safe() &&
             he36_cal_page_ready()) {
        he36_sensor_pause();
        he36_cal_page_service();
        he36_sensor_resume();
        he36_cal_pause_observations();
        last_page_end = (uint32_t)he36_micros();
        page_gap_pending = true;
        return true;
    }
#endif
    return false;
}

#ifdef HE36_RGB_EFFECTS
void he36_input_suppression_command(const uint8_t request[64], uint8_t response[64])
{
    const uint8_t operation = request[1];
    memset(response, 0, 64u);
    response[0] = HE36_COMMAND_INPUT_SUPPRESSION;
    if (operation > 1u || (operation == 1u && request[2] > 1u)) {
        response[1] = 1u;
        return;
    }
    if (operation == 1u) {
        he36_input_suppressed = request[2] != 0u;
    }
    response[2] = he36_input_suppressed;
}
#endif

void he36_settings_command(const uint8_t request[64], uint8_t response[64])
{
    static uint32_t current_request;
    const uint8_t operation = request[1];
    uint32_t request_id;
    memcpy(&request_id, request + 2u, sizeof(request_id));

    /* A reset clears the request ID. A status poll after a reboot must not
     * report success for a save from the preceding USB session. */
    he36_settings_status_t status = HE36_SETTINGS_BAD_REQUEST;
    if (request_id != 0u && operation == 1u && request_id != current_request &&
        he36_settings_journal_status() != HE36_SETTINGS_BUSY) {
        current_request = request_id;
        status = he36_settings_journal_begin();
    } else if (request_id != 0u && request_id == current_request && operation <= 1u) {
        status = he36_settings_journal_status();
    }

    memset(response, 0, 64u);
    response[0] = HE36_COMMAND_SETTINGS;
    response[1] = status;
    response[2] = operation;
    memcpy(response + 3u, &request_id, sizeof(request_id));
}
