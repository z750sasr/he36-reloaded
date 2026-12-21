
#ifndef HE36_SETTINGS_JOURNAL_H
#define HE36_SETTINGS_JOURNAL_H

#include <stdint.h>

#define HE36_SETTINGS_LEGACY_START 0x08074000u
#define HE36_SETTINGS_LEGACY_SLOT_SIZE 8192u
#define HE36_SETTINGS_FLASH_END   0x08078000u
#ifdef HE36_RGB_EFFECTS
#define HE36_SETTINGS_FIVE_START  0x0806C000u
#ifdef HE36_SEVEN_PROFILES
#define HE36_SETTINGS_FLASH_START 0x08064000u
#define HE36_SETTINGS_WRITE_END   HE36_SETTINGS_FIVE_START
#else
#define HE36_SETTINGS_FLASH_START HE36_SETTINGS_FIVE_START
#define HE36_SETTINGS_WRITE_END   HE36_SETTINGS_LEGACY_START
#endif
#define HE36_SETTINGS_SLOT_SIZE   16384u
#else
#define HE36_SETTINGS_FLASH_START HE36_SETTINGS_LEGACY_START
#define HE36_SETTINGS_WRITE_END   HE36_SETTINGS_FLASH_END
#define HE36_SETTINGS_SLOT_SIZE   HE36_SETTINGS_LEGACY_SLOT_SIZE
#endif
#define HE36_SETTINGS_PAGE_SIZE   256u

typedef struct {
    void *config;
    uint32_t config_size;
    void *lighting;
    uint32_t lighting_size;
    uint32_t legacy_lighting_size;
    uint32_t layer_lighting_size;
    uint32_t legacy_config_size;
    uint32_t rgb_lighting_size;
    uint32_t named_lighting_size;
    uint32_t pre_tuning_lighting_size;
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 5
    uint32_t adc_tuning_lighting_size;
    uint32_t lighting_policy_size;
#endif
    uint32_t *loaded_config_size;
#ifdef HE36_SEVEN_PROFILES
    uint32_t *loaded_lighting_size;
#endif
} he36_settings_data_t;

typedef enum {
    HE36_SETTINGS_SAVED,
    HE36_SETTINGS_BUSY,
    HE36_SETTINGS_FLASH_ERROR,
    HE36_SETTINGS_CHANGED,
    HE36_SETTINGS_UNAVAILABLE,
    HE36_SETTINGS_BAD_REQUEST,
} he36_settings_status_t;

/* Load once at boot. The buffers must remain valid while saving. */
int he36_settings_journal_load(const he36_settings_data_t *data);
he36_settings_status_t he36_settings_journal_begin(void);
he36_settings_status_t he36_settings_journal_status(void);
const void *he36_settings_journal_config(void);
void he36_settings_journal_changed(void);
void he36_settings_journal_task(void);

/* A NULL page erases. Each call performs and verifies one page operation. */
int he36_flash_settings_page(uint32_t address, const uint32_t *page);

#endif
