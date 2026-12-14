
#include <string.h>

#include "he36_settings_journal.h"
#include "test_framework.h"

enum { CONFIG_BYTES = 5010, LIGHTING_BYTES = 492 };
static uint8_t s_flash[2u * HE36_SETTINGS_SLOT_SIZE];
static uint8_t s_config[CONFIG_BYTES];
static uint8_t s_lighting[LIGHTING_BYTES];
static uint8_t s_saved_flash[sizeof(s_flash)];
static unsigned s_operations;
static unsigned s_fail_at;
static unsigned s_torn_bytes;

static const he36_settings_data_t s_data = {
    .config = s_config, .config_size = sizeof(s_config),
    .lighting = s_lighting, .lighting_size = sizeof(s_lighting),
};

const uint8_t *he36_test_settings_address(uint32_t address)
{
    return s_flash + (address - HE36_SETTINGS_FLASH_START);
}

int he36_flash_settings_page(uint32_t address, const uint32_t *page)
{
    const uint32_t offset = address - HE36_SETTINGS_FLASH_START;
    if (offset > sizeof(s_flash) - HE36_SETTINGS_PAGE_SIZE ||
        offset % HE36_SETTINGS_PAGE_SIZE != 0u) {
        return -1;
    }
    const int fail = ++s_operations == s_fail_at;
    const unsigned count = fail ? s_torn_bytes : HE36_SETTINGS_PAGE_SIZE;
    uint8_t *target = s_flash + offset;
    if (page == NULL) {
        memset(target, 0xFF, count);
    } else {
        const uint8_t *bytes = (const uint8_t *)page;
        for (unsigned i = 0u; i < count; ++i) {
            if ((target[i] & bytes[i]) != bytes[i]) {
                return -1;
            }
            target[i] = bytes[i];
        }
    }
    return fail ? -1 : 0;
}

static void set_config(uint8_t config, uint8_t lighting)
{
    memset(s_config, config, sizeof(s_config));
    memset(s_lighting, lighting, sizeof(s_lighting));
}

static void check_config(uint8_t config, uint8_t lighting)
{
    for (unsigned i = 0u; i < sizeof(s_config); ++i) {
        HE36_CHECK_EQ(s_config[i], config);
    }
    for (unsigned i = 0u; i < sizeof(s_lighting); ++i) {
        HE36_CHECK_EQ(s_lighting[i], lighting);
    }
}

static void complete_save(he36_settings_status_t expected)
{
    HE36_CHECK_EQ(he36_settings_journal_begin(), HE36_SETTINGS_BUSY);
    for (unsigned step = 0u; step < 2u * HE36_SETTINGS_SLOT_SIZE / HE36_SETTINGS_PAGE_SIZE;
         ++step) {
        const unsigned before = s_operations;
        he36_settings_journal_task();
        HE36_CHECK(s_operations <= before + 1u);
        if (he36_settings_journal_status() != HE36_SETTINGS_BUSY) {
            break;
        }
    }
    HE36_CHECK_EQ(he36_settings_journal_status(), expected);
}

void test_settings_journal(void)
{
    memset(s_flash, 0xFF, sizeof(s_flash));
    s_fail_at = 0u;
    s_operations = 0u;
    set_config(0x12u, 0x34u);
    HE36_CHECK(!he36_settings_journal_load(&s_data));
    HE36_CHECK_EQ(s_operations, 0u);
    complete_save(HE36_SETTINGS_SAVED);
    const unsigned operations_per_save = s_operations;

    /* Simulate a power cycle by replacing RAM and initializing from flash. */
    set_config(0u, 0u);
    HE36_CHECK(he36_settings_journal_load(&s_data));
    check_config(0x12u, 0x34u);
    HE36_CHECK_EQ(he36_settings_journal_begin(), HE36_SETTINGS_SAVED);
    he36_settings_journal_task();
    HE36_CHECK_EQ(s_operations, operations_per_save);

    /* Commit a second snapshot so the next save reuses a nonblank slot. */
    set_config(0x56u, 0x78u);
    he36_settings_journal_changed();
    complete_save(HE36_SETTINGS_SAVED);
    memcpy(s_saved_flash, s_flash, sizeof(s_flash));

    for (unsigned op = 1u; op <= operations_per_save; ++op) {
        memcpy(s_flash, s_saved_flash, sizeof(s_flash));
        HE36_CHECK(he36_settings_journal_load(&s_data));
        set_config(0x9Au, 0xBCu);
        he36_settings_journal_changed();
        s_operations = 0u;
        s_fail_at = op;
        s_torn_bytes = 20u; /* Partial header excludes commit and header CRC. */
        complete_save(HE36_SETTINGS_FLASH_ERROR);
        HE36_CHECK(memcmp(s_flash + HE36_SETTINGS_SLOT_SIZE,
                          s_saved_flash + HE36_SETTINGS_SLOT_SIZE,
                          HE36_SETTINGS_SLOT_SIZE) == 0);
        HE36_CHECK(he36_settings_journal_load(&s_data));
        HE36_CHECK_EQ(s_config[sizeof(s_config) - 1u], 0x56u);
        HE36_CHECK_EQ(s_lighting[sizeof(s_lighting) - 1u], 0x78u);
    }

    memcpy(s_flash, s_saved_flash, sizeof(s_flash));
    s_fail_at = 0u;
    HE36_CHECK(he36_settings_journal_load(&s_data));
    he36_settings_journal_changed();
    HE36_CHECK_EQ(he36_settings_journal_begin(), HE36_SETTINGS_BUSY);
    he36_settings_journal_task();
    set_config(0xDEu, 0xF0u);
    he36_settings_journal_changed();
    const unsigned cancelled_at = s_operations;
    he36_settings_journal_task();
    HE36_CHECK_EQ(he36_settings_journal_status(), HE36_SETTINGS_CHANGED);
    HE36_CHECK_EQ(s_operations, cancelled_at);
    HE36_CHECK(he36_settings_journal_load(&s_data));
    check_config(0x56u, 0x78u);

    /* Boot discards both corrupt metadata and corrupt payloads. */
    memcpy(s_flash, s_saved_flash, sizeof(s_flash));
    s_flash[HE36_SETTINGS_SLOT_SIZE + 16u] ^= 1u; /* sequence */
    HE36_CHECK(he36_settings_journal_load(&s_data));
    check_config(0x12u, 0x34u);
    memcpy(s_flash, s_saved_flash, sizeof(s_flash));
    s_flash[HE36_SETTINGS_SLOT_SIZE + HE36_SETTINGS_PAGE_SIZE + CONFIG_BYTES] ^= 1u;
    HE36_CHECK(he36_settings_journal_load(&s_data));
    check_config(0x12u, 0x34u);

    /* A base-only record loads without writing flash or losing its lights. */
    static uint8_t extended_lighting[LIGHTING_BYTES + 908u];
    const he36_settings_data_t extended = {
        .config = s_config, .config_size = sizeof(s_config),
        .lighting = extended_lighting, .lighting_size = sizeof(extended_lighting),
        .legacy_lighting_size = LIGHTING_BYTES,
    };
    memset(extended_lighting, 0xFF, sizeof(extended_lighting));
    const unsigned before_upgrade = s_operations;
    HE36_CHECK(he36_settings_journal_load(&extended));
    HE36_CHECK_EQ(s_operations, before_upgrade);
    HE36_CHECK_EQ(extended_lighting[LIGHTING_BYTES - 1u], 0x34u);
    for (unsigned i = LIGHTING_BYTES; i < sizeof(extended_lighting); i++) {
        HE36_CHECK_EQ(extended_lighting[i], 0u);
    }
    extended_lighting[sizeof(extended_lighting) - 1u] = 16u;
    complete_save(HE36_SETTINGS_SAVED);
    memset(extended_lighting, 0, sizeof(extended_lighting));
    HE36_CHECK(he36_settings_journal_load(&extended));
    HE36_CHECK_EQ(extended_lighting[sizeof(extended_lighting) - 1u], 16u);

    /* Keep the complete older record when adding effect and bar-layer fields. */
    static uint8_t effects_lighting[sizeof(extended_lighting) + 184u];
    const he36_settings_data_t effects = {
        .config = s_config, .config_size = sizeof(s_config),
        .lighting = effects_lighting, .lighting_size = sizeof(effects_lighting),
        .legacy_lighting_size = LIGHTING_BYTES,
        .layer_lighting_size = sizeof(extended_lighting),
    };
    HE36_CHECK(he36_settings_journal_load(&effects));
    HE36_CHECK(memcmp(effects_lighting, extended_lighting, sizeof(extended_lighting)) == 0);
    for (unsigned i = sizeof(extended_lighting); i < sizeof(effects_lighting); ++i) {
        HE36_CHECK_EQ(effects_lighting[i], 0u);
    }
    effects_lighting[sizeof(extended_lighting)] = 10u;
    complete_save(HE36_SETTINGS_SAVED);
    memset(effects_lighting, 0, sizeof(effects_lighting));
    HE36_CHECK(he36_settings_journal_load(&effects));
    HE36_CHECK_EQ(effects_lighting[sizeof(extended_lighting)], 10u);
    HE36_CHECK_EQ(effects_lighting[sizeof(extended_lighting) - 1u], 16u);

    /* The version immediately before ADC timing has a one-byte tail. Verify
     * the two-byte-aligned record start while migrating that journal schema. */
    enum { PRE_TUNING_BYTES = sizeof(effects_lighting) + 1u };
    static uint8_t pre_tuning_lighting[PRE_TUNING_BYTES];
    const he36_settings_data_t pre_tuning = {
        .config = s_config, .config_size = sizeof(s_config),
        .lighting = pre_tuning_lighting, .lighting_size = sizeof(pre_tuning_lighting),
        .legacy_lighting_size = LIGHTING_BYTES,
        .layer_lighting_size = sizeof(effects_lighting),
    };
    HE36_CHECK(he36_settings_journal_load(&pre_tuning));
    HE36_CHECK(memcmp(pre_tuning_lighting, effects_lighting, sizeof(effects_lighting)) == 0);
    pre_tuning_lighting[sizeof(effects_lighting)] = 24u;
    he36_settings_journal_changed();
    complete_save(HE36_SETTINGS_SAVED);

    static uint8_t tuned_lighting[PRE_TUNING_BYTES + 5u];
    memset(tuned_lighting, 0xEE, sizeof(tuned_lighting));
    const he36_settings_data_t tuned = {
        .config = s_config, .config_size = sizeof(s_config),
        .lighting = tuned_lighting, .lighting_size = sizeof(tuned_lighting),
        .legacy_lighting_size = LIGHTING_BYTES,
        .layer_lighting_size = sizeof(effects_lighting),
        .pre_tuning_lighting_size = PRE_TUNING_BYTES,
    };
    HE36_CHECK(he36_settings_journal_load(&tuned));
    HE36_CHECK(memcmp(tuned_lighting, pre_tuning_lighting, PRE_TUNING_BYTES) == 0);
    for (unsigned i = PRE_TUNING_BYTES; i < sizeof(tuned_lighting); ++i) {
        HE36_CHECK_EQ(tuned_lighting[i], 0u);
    }
    tuned_lighting[PRE_TUNING_BYTES + 1u] = 3u;
    tuned_lighting[PRE_TUNING_BYTES + 2u] = 0u;
    tuned_lighting[PRE_TUNING_BYTES + 3u] = 88u;
    tuned_lighting[PRE_TUNING_BYTES + 4u] = 0u;
    he36_settings_journal_changed();
    complete_save(HE36_SETTINGS_SAVED);
    memset(tuned_lighting, 0, sizeof(tuned_lighting));
    HE36_CHECK(he36_settings_journal_load(&tuned));
    HE36_CHECK_EQ(tuned_lighting[sizeof(effects_lighting)], 24u);
    HE36_CHECK_EQ(tuned_lighting[PRE_TUNING_BYTES + 1u], 3u);
    HE36_CHECK_EQ(tuned_lighting[PRE_TUNING_BYTES + 3u], 88u);
}
