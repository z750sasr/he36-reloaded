
/* Two-slot settings journal. A dedicated header page is programmed last. */
#include "he36_settings_journal.h"

#include <stddef.h>
#include <string.h>

#include "he36_memory.h"
#ifdef HE36_SEVEN_PROFILES
#include "he36_profile_cache.h"
#include "wear_leveling.h"
#endif
#include "he36_platform.h"

#define SETTINGS_MAGIC 0x53363348u /* H36S */
#define SETTINGS_FORMAT 1u
#define SETTINGS_COMMIT 0x54494D43u /* CMIT */

typedef struct {
    uint32_t magic;
    uint32_t format;
    uint32_t config_size;
    uint32_t lighting_size;
    uint32_t sequence;
    uint32_t payload_crc;
    uint32_t commit;
    uint32_t header_crc;
} settings_header_t;

_Static_assert(HE36_SETTINGS_FLASH_END == HE36_SLOW_FLASH_END &&
               HE36_SETTINGS_FLASH_START >= HE36_SLOW_FLASH_START &&
               HE36_SETTINGS_WRITE_END - HE36_SETTINGS_FLASH_START == 2u * HE36_SETTINGS_SLOT_SIZE &&
               HE36_SETTINGS_FLASH_START % HE36_SETTINGS_SLOT_SIZE == 0u,
               "settings slots must fit the reserved slow flash partition");

static he36_settings_data_t s_data;
static settings_header_t s_header;
static uint32_t s_page[HE36_SETTINGS_PAGE_SIZE / sizeof(uint32_t)];
static uint32_t s_active;
static uint32_t s_active_config_size;
static uint32_t s_sequence;
static uint32_t s_target;
static uint32_t s_offset;
static uint32_t s_crc;
static int s_needs_erase;
static int s_dirty = 1;
static he36_settings_status_t s_status = HE36_SETTINGS_UNAVAILABLE;

#ifdef HE36_SETTINGS_TEST_BACKEND
extern const uint8_t *he36_test_settings_address(uint32_t address);
#define settings_address he36_test_settings_address
#else
static const uint8_t *settings_address(uint32_t address)
{
    return (const uint8_t *)(uintptr_t)address;
}
#endif

static uint32_t payload_size(void)
{
    return s_data.config_size + s_data.lighting_size;
}

static int read_header(uint32_t slot, settings_header_t *header)
{
    memcpy(header, settings_address(slot), sizeof(*header));
#ifdef HE36_SEVEN_PROFILES
    const uint32_t size = slot < HE36_SETTINGS_FIVE_START ? 8700u :
        slot < HE36_SETTINGS_LEGACY_START ? 6240u : 5010u;
    const uint32_t capacity = (slot < HE36_SETTINGS_LEGACY_START ?
        HE36_SETTINGS_SLOT_SIZE : HE36_SETTINGS_LEGACY_SLOT_SIZE) - HE36_SETTINGS_PAGE_SIZE;
    const uint8_t *payload = settings_address(slot + HE36_SETTINGS_PAGE_SIZE);
    return header->magic == SETTINGS_MAGIC && header->format == SETTINGS_FORMAT &&
        header->config_size == size && size <= s_data.config_size &&
        header->lighting_size <= s_data.lighting_size &&
        header->lighting_size <= capacity - size &&
        header->commit == SETTINGS_COMMIT &&
        header->header_crc == he36_crc32(header, offsetof(settings_header_t, header_crc)) &&
        header->payload_crc == he36_crc32(payload, size + header->lighting_size) &&
        he36_profiles_validate(payload, size, header->lighting_size);
#else
    const int legacy_slot = s_data.legacy_config_size && slot >= HE36_SETTINGS_LEGACY_START;
    const uint32_t capacity = (legacy_slot ? HE36_SETTINGS_LEGACY_SLOT_SIZE :
                                            HE36_SETTINGS_SLOT_SIZE) - HE36_SETTINGS_PAGE_SIZE;
    const uint32_t lighting_size = header->lighting_size;
    const int current_layout = lighting_size == s_data.lighting_size ||
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 5
        (s_data.adc_tuning_lighting_size && lighting_size == s_data.adc_tuning_lighting_size) ||
        (s_data.lighting_policy_size && lighting_size == s_data.lighting_policy_size) ||
#endif
        (s_data.pre_tuning_lighting_size && lighting_size == s_data.pre_tuning_lighting_size) ||
        (s_data.named_lighting_size && lighting_size == s_data.named_lighting_size) ||
        (s_data.rgb_lighting_size && lighting_size == s_data.rgb_lighting_size) ||
        (s_data.layer_lighting_size && lighting_size == s_data.layer_lighting_size) ||
        (s_data.legacy_lighting_size && lighting_size == s_data.legacy_lighting_size);
    const int previous_layout = lighting_size != 0u &&
        ((s_data.legacy_lighting_size && lighting_size == s_data.legacy_lighting_size) ||
         (s_data.layer_lighting_size && lighting_size == s_data.layer_lighting_size) ||
         (s_data.rgb_lighting_size && lighting_size == s_data.rgb_lighting_size) ||
         (s_data.named_lighting_size && lighting_size == s_data.named_lighting_size) ||
         (s_data.pre_tuning_lighting_size && lighting_size == s_data.pre_tuning_lighting_size));
    return header->magic == SETTINGS_MAGIC &&
           header->format == SETTINGS_FORMAT &&
           header->config_size <= capacity &&
           lighting_size <= s_data.lighting_size &&
           lighting_size <= capacity - header->config_size &&
           ((!legacy_slot && header->config_size == s_data.config_size && current_layout) ||
            ((legacy_slot || !s_data.legacy_config_size) &&
             header->config_size == (s_data.legacy_config_size ?
                                     s_data.legacy_config_size : s_data.config_size) &&
             previous_layout)) &&
           header->commit == SETTINGS_COMMIT &&
           header->header_crc == he36_crc32(header, offsetof(settings_header_t, header_crc)) &&
           header->payload_crc ==
               he36_crc32(settings_address(slot + HE36_SETTINGS_PAGE_SIZE),
                          header->config_size + header->lighting_size);
#endif
}

int he36_settings_journal_load(const he36_settings_data_t *data)
{
    const uint32_t capacity = HE36_SETTINGS_SLOT_SIZE - HE36_SETTINGS_PAGE_SIZE;
    s_status = HE36_SETTINGS_UNAVAILABLE;
    s_active = 0u;
    s_active_config_size = 0u;
    s_sequence = 0u;
    s_dirty = 1;

#ifdef HE36_SEVEN_PROFILES
    if (data->config_size != WL_VIRTUAL_SIZE || !data->lighting)
        return 0;
#endif
    if (data->config_size > capacity || data->lighting_size > capacity - data->config_size ||
        (data->pre_tuning_lighting_size &&
         data->pre_tuning_lighting_size > data->lighting_size) ||
        data->legacy_lighting_size > data->lighting_size ||
        data->layer_lighting_size > data->lighting_size ||
        data->rgb_lighting_size > data->lighting_size ||
        data->named_lighting_size > data->lighting_size ||
        data->pre_tuning_lighting_size > data->lighting_size ||
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 5
        data->adc_tuning_lighting_size > data->lighting_size ||
        data->lighting_policy_size > data->lighting_size ||
#endif
        data->legacy_config_size > data->config_size) {
        return 0;
    }
    s_data = *data;
    /* This output pointer belongs to the caller's load invocation only. */
    s_data.loaded_config_size = NULL;
#ifdef HE36_SEVEN_PROFILES
    s_data.loaded_lighting_size = NULL;
#endif
    s_status = HE36_SETTINGS_SAVED;

    uint32_t stored_lighting_size = 0u;
    for (uint32_t slot = HE36_SETTINGS_FLASH_START; slot < HE36_SETTINGS_FLASH_END;
         slot += slot < HE36_SETTINGS_LEGACY_START ? HE36_SETTINGS_SLOT_SIZE :
                                                    HE36_SETTINGS_LEGACY_SLOT_SIZE) {
        settings_header_t header;
        if (read_header(slot, &header)) {
            const uint32_t delta = header.sequence - s_sequence;
            /* Once migrated, prefer a current record over old geometry.
             * A rollback may have incremented the separate legacy sequence. */
            const uint32_t current = header.config_size;
            const uint32_t active_current = s_active_config_size;
            if (s_active == 0u || (current > active_current) ||
                (current == active_current && delta != 0u && delta < 0x80000000u)) {
                s_active = slot;
                s_active_config_size = header.config_size;
                s_sequence = header.sequence;
                stored_lighting_size = header.lighting_size;
            }
        }
    }
    if (s_active == 0u) {
        return 0;
    }
    const uint8_t *payload = settings_address(s_active + HE36_SETTINGS_PAGE_SIZE);
#ifdef HE36_SEVEN_PROFILES
    const unsigned count = s_active < HE36_SETTINGS_FIVE_START ? 7u :
        s_active < HE36_SETTINGS_LEGACY_START ? 5u : 4u;
    he36_profiles_attach(payload, count);
    if (data->loaded_lighting_size)
        *data->loaded_lighting_size = stored_lighting_size;
#else
    memcpy(s_data.config, payload, s_active_config_size);
#endif
    memcpy(s_data.lighting, payload + s_active_config_size, stored_lighting_size);
    if (stored_lighting_size < s_data.lighting_size) {
        memset((uint8_t *)s_data.lighting + stored_lighting_size, 0,
               s_data.lighting_size - stored_lighting_size);
    }
    s_dirty = stored_lighting_size != s_data.lighting_size || s_active_config_size != s_data.config_size;
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 5
    /* This conversion only initializes runtime defaults. Keep the previous
     * format until an actual settings change is saved. */
    if (s_active_config_size == s_data.config_size &&
        ((s_data.adc_tuning_lighting_size && stored_lighting_size == s_data.adc_tuning_lighting_size) ||
         (s_data.lighting_policy_size && stored_lighting_size == s_data.lighting_policy_size)))
        s_dirty = 0;
#endif
    if (data->loaded_config_size) {
        *data->loaded_config_size = s_active_config_size;
    }
    return 1;
}

const void *he36_settings_journal_config(void)
{
    return s_active && s_active_config_size == s_data.config_size
        ? settings_address(s_active + HE36_SETTINGS_PAGE_SIZE) : NULL;
}

he36_settings_status_t he36_settings_journal_begin(void)
{
    if (s_status == HE36_SETTINGS_BUSY || s_status == HE36_SETTINGS_UNAVAILABLE) {
        return s_status;
    }
    if (!s_dirty) {
        return HE36_SETTINGS_SAVED;
    }

    s_target = s_active == HE36_SETTINGS_FLASH_START
        ? HE36_SETTINGS_FLASH_START + HE36_SETTINGS_SLOT_SIZE : HE36_SETTINGS_FLASH_START;
    s_offset = 0u;
    s_crc = UINT32_MAX;
    s_needs_erase = 1;
    s_status = HE36_SETTINGS_BUSY;
    return s_status;
}

he36_settings_status_t he36_settings_journal_status(void)
{
    return s_status;
}

void he36_settings_journal_changed(void)
{
    s_dirty = 1;
    if (s_status == HE36_SETTINGS_BUSY) {
        s_status = HE36_SETTINGS_CHANGED;
    }
}

static void prepare_payload_page(void)
{
    const uint32_t start = s_offset - HE36_SETTINGS_PAGE_SIZE;
    uint32_t used = payload_size() - start;
    if (used > HE36_SETTINGS_PAGE_SIZE) {
        used = HE36_SETTINGS_PAGE_SIZE;
    }

    uint8_t *page = (uint8_t *)s_page;
#ifndef HE36_SEVEN_PROFILES
    const uint8_t *config = s_data.config;
#endif
    const uint8_t *lighting = s_data.lighting;
    memset(page, 0xFF, sizeof(s_page));
#ifdef HE36_SEVEN_PROFILES
    const uint32_t remaining = start < s_data.config_size ? s_data.config_size - start : 0u;
    const uint32_t config_bytes = remaining < used ? remaining : used;
    if (config_bytes)
        wear_leveling_read(start, page, config_bytes);
    if (used > config_bytes)
        memcpy(page + config_bytes, lighting + (start + config_bytes - s_data.config_size),
               used - config_bytes);
#else
    for (uint32_t i = 0u; i < used; ++i) {
        const uint32_t pos = start + i;
        page[i] = pos < s_data.config_size ? config[pos] : lighting[pos - s_data.config_size];
    }
#endif
    s_crc = he36_crc32_update(s_crc, page, used);
}

void he36_settings_journal_task(void)
{
    if (s_status != HE36_SETTINGS_BUSY) {
        return;
    }

    if (s_needs_erase) {
        if (he36_flash_settings_page(s_target + s_offset, NULL) != 0) {
            s_status = HE36_SETTINGS_FLASH_ERROR;
            return;
        }
        s_needs_erase = 0;
        if (s_offset == 0u) {
            /* Invalidate the old header before changing its payload. */
            s_offset = HE36_SETTINGS_PAGE_SIZE;
            s_needs_erase = payload_size() != 0u;
        }
        return;
    }

    if (s_offset < HE36_SETTINGS_PAGE_SIZE + payload_size()) {
        prepare_payload_page();
        if (he36_flash_settings_page(s_target + s_offset, s_page) != 0) {
            s_status = HE36_SETTINGS_FLASH_ERROR;
            return;
        }
        s_offset += HE36_SETTINGS_PAGE_SIZE;
        s_needs_erase = s_offset < HE36_SETTINGS_PAGE_SIZE + payload_size();
        return;
    }

    s_header = (settings_header_t){
        .magic = SETTINGS_MAGIC,
        .format = SETTINGS_FORMAT,
        .config_size = s_data.config_size,
        .lighting_size = s_data.lighting_size,
        .sequence = s_sequence + 1u,
        .payload_crc = s_crc ^ UINT32_MAX,
        .commit = SETTINGS_COMMIT,
    };
    s_header.header_crc = he36_crc32(&s_header, offsetof(settings_header_t, header_crc));
    /* Check the entire payload before committing its header. */
    if (he36_crc32(settings_address(s_target + HE36_SETTINGS_PAGE_SIZE), payload_size())
        != s_header.payload_crc) {
        s_status = HE36_SETTINGS_FLASH_ERROR;
        return;
    }
    memset(s_page, 0xFF, sizeof(s_page));
    memcpy(s_page, &s_header, sizeof(s_header));
    if (he36_flash_settings_page(s_target, s_page) != 0) {
        s_status = HE36_SETTINGS_FLASH_ERROR;
        return;
    }

#ifdef HE36_SEVEN_PROFILES
    he36_profiles_committed(settings_address(s_target + HE36_SETTINGS_PAGE_SIZE));
#endif
    s_active = s_target;
    s_active_config_size = s_data.config_size;
    s_sequence = s_header.sequence;
    s_dirty = 0;
    s_status = HE36_SETTINGS_SAVED;
}
