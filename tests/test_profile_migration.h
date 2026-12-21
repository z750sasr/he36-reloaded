/* Host-only, included after test_profile_cache.h. Construct the old on-flash
 * layout independently of the seven-profile serializer and journal writer. */
static void migration_seal(uint8_t *slot, unsigned config_size, unsigned lights,
                           uint32_t sequence)
{
    uint32_t header[] = {
        0x53363348u, 1u, config_size, lights, sequence,
        he36_crc32(slot + HE36_SETTINGS_PAGE_SIZE, config_size + lights),
        0x54494d43u, 0u,
    };
    header[7] = he36_crc32(header, 7u * sizeof(uint32_t));
    memcpy(slot, header, sizeof(header));
}

static void migration_seed_five(uint8_t *slot, const eeconfig_t *expected,
                                unsigned lights, unsigned sequence)
{
    _Static_assert(offsetof(eeconfig_t, profiles[5]) == 6236u, "old profile ABI");
    const uint16_t version = 0x0106u;
    uint8_t *payload = slot + HE36_SETTINGS_PAGE_SIZE;
    memcpy(payload, expected, 6236u);
    memcpy(payload + offsetof(eeconfig_t, version), &version, sizeof(version));
    memcpy(payload + 6236u, &expected->magic_end, 4u);
    uint8_t *palette = payload + 6240u;
    memset(palette, 0, 2242u);
    /* A five-profile settings record can carry a four-profile RGB prefix. */
    const unsigned count = lights <= 1584u ? 4u : 5u;
    for (unsigned p = 0; p < count; ++p) {
        palette[108u * p + 35u * 3u] = 10u + p;
        palette[count * 108u + 15u * p + 4u * 3u + 2u] = 20u + p;
        memcpy(palette + 1980u + 25u * p, (uint8_t[]){'P', '1' + p}, 2);
        palette[2105u + 24u * p + HE36_RGB_STATIC] = HE36_RGB_FX_GAUGE;
    }
    /* Brightness, ADC, lighting policy and Caps color in the prior release. */
    memcpy(palette + 2225u, (uint8_t[]){
        0xa9, 5, 0, 21, 0, 1, 1, 1, 0, 123, 0, 0, 0, 1, 9, 8, 7,
    }, 17u);
    migration_seal(slot, 6240u, lights, sequence);
}

static void migration_check_boot(const eeconfig_t *expected, bool migrated, unsigned lights)
{
    const unsigned before = s_settings_writes;
    cache_boot();
    assert(he36_settings_migrated() == migrated);
    cache_check(expected);
    const unsigned count = lights <= 1584u ? 4u : 5u;
    for (unsigned p = 0; p < 7; ++p) {
        uint8_t rgb[3], reply[64];
        assert(he36_led_config_get_keys(p, 0, 35, 1, rgb));
        assert(rgb[0] == (p < count ? 10u + p : 24u));
        assert(he36_led_config_get_bar(p, 0, 4, 1, rgb));
        assert(rgb[2] == (p < count ? 20u + p : 0u));
        he36_profile_name_command((uint8_t[64]){HE36_COMMAND_PROFILE_NAME, p}, reply);
        assert(!reply[1]);
        if (p < 5 && lights >= 2105u)
            assert(reply[3] == 2 && reply[4] == 'P' && reply[5] == '1' + p);
        else
            assert(!reply[3]);
        assert(he36_led_config_process((uint8_t[64]){HE36_COMMAND_RGB_EFFECT, p}, reply));
        assert(!reply[1] && reply[13 + HE36_RGB_STATIC] ==
               (p < 5 && lights >= 2225u ? HE36_RGB_FX_GAUGE : HE36_RGB_FX_OFF));
    }
    if (lights >= 2230u) {
        const he36_adc_tuning_t adc = he36_adc_tuning_get();
        assert(adc.sample_code == 5 && adc.settle_us == 21);
#ifdef HE36_RGB_BRIGHTNESS_EXPERIMENT
        assert(s_test_caps[0] == 1 && s_test_caps[1] == 2);
#endif
    }
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 5
    uint8_t reply[64];
    assert(he36_led_config_process((uint8_t[64]){HE36_COMMAND_LIGHTING_POLICY, 0, 1}, reply));
    assert(!reply[1] && reply[5] == (lights >= 2238u ? 123 : 0));
    assert(!memcmp(reply + 11, lights >= 2242u ? (uint8_t[]){9, 8, 7}
                                              : (uint8_t[]){32, 32, 32}, 3));
#endif
    assert(s_settings_writes == before);
}

static void test_profile_migration(void)
{
    memset(s_settings_flash, 0xff, sizeof(s_settings_flash));
    s_settings_fail_at = 0;
    s_transport_safe = true;
    cache_boot();
    make_legacy_record();
    eeconfig_t expected;
    assert(wear_leveling_read(0, &expected, sizeof(expected)));
    expected.current_profile = expected.last_non_default_profile = 4;
    expected.options.xinput_enabled = true;
    expected.calibration.initial_rest_value = 3021;
    expected.bottom_out_threshold[35] = 1750;
    for (unsigned p = 0; p < 5; ++p) {
        eeconfig_profile_t *profile = &expected.profiles[p];
        for (unsigned l = 0; l < EECONFIG_KEYMAP_LAYERS; ++l)
            profile->keymap[l][35] = KC_A + p + l;
        profile->actuation_map[0] = (actuation_t){
            .actuation_point = 81u + p, .rt_down = p + 2u, .rt_up = 9u + p,
        };
        profile->advanced_keys[0] = (advanced_key_t){
            .type = AK_TYPE_MACRO, .key = 35, .macro = {.head = 0},
        };
        profile->macros[0] = (macro_node_t){
            .keycode = KC_A + p, .action = MACRO_ACTION_TAP, .delay = 20u + p,
            .next = MACRO_NODE_NONE,
        };
        profile->gamepad_buttons[35] = GP_BUTTON_LS_UP;
        profile->tick_rate = 24u + p;
    }

    /* Two valid 5-profile generations with distinct mappings, plus a 4-profile
     * record. No interrupted migration may touch any of these slots. */
    uint8_t *old = s_settings_flash + (HE36_SETTINGS_FIVE_START - HE36_SETTINGS_FLASH_START);
    uint8_t *newer = old + HE36_SETTINGS_SLOT_SIZE;
    const uint8_t latest_key = expected.profiles[4].keymap[0][35];
    expected.profiles[4].keymap[0][35] = KC_Z;
    migration_seed_five(old, &expected, 2242u, 42u);
    expected.profiles[4].keymap[0][35] = latest_key;
    const unsigned lengths[] = {492, 1400, 1584, 2105, 2225, 2230, 2238, 2242};
    for (unsigned i = 0; i < sizeof(lengths) / sizeof(lengths[0]); ++i) {
        migration_seed_five(newer, &expected, lengths[i], 43u);
        migration_check_boot(&expected, true, lengths[i]);
    }
    const unsigned old_length = HE36_SETTINGS_FLASH_END - HE36_SETTINGS_FIVE_START;
    const uint32_t crc = he36_crc32(old, old_length);
    const unsigned pages = (sizeof(eeconfig_t) + HE36_LED_PALETTE_SIZE +
                            HE36_SETTINGS_PAGE_SIZE - 1u) / HE36_SETTINGS_PAGE_SIZE;
    const unsigned operations = 2u * (pages + 1u); /* payload and commit page */
    for (unsigned n = 1; n <= operations; ++n) {
        memset(s_settings_flash, 0, HE36_SETTINGS_SLOT_SIZE);
        s_settings_fail_at = s_settings_writes + n;
        save(HE36_SETTINGS_FLASH_ERROR);
        assert(s_settings_writes == s_settings_fail_at);
        s_settings_fail_at = 0;
        assert(he36_crc32(old, old_length) == crc);
        migration_check_boot(&expected, true, 2242u);
    }

    const unsigned before = s_settings_writes;
    save(HE36_SETTINGS_SAVED);
    assert(s_settings_writes == before + operations);
    migration_check_boot(&expected, false, 2242u);
    assert(he36_settings_journal_begin() == HE36_SETTINGS_SAVED);
    const uint8_t changed = KC_Z;
    assert(EECONFIG_WRITE(profiles[6].keymap[0][0], &changed));
    save(HE36_SETTINGS_SAVED);
    eeconfig_t second = expected;
    second.profiles[6].keymap[0][0] = changed;
    migration_check_boot(&second, false, 2242u);

    /* CRC damage, then a CRC-valid invalid profile index. Both must select
     * the first seven-profile commit, never the older five-profile image. */
    uint8_t *latest = s_settings_flash + HE36_SETTINGS_SLOT_SIZE;
    uint8_t *payload = latest + HE36_SETTINGS_PAGE_SIZE;
    payload[offsetof(eeconfig_t, profiles[6].keymap[0][0])] ^= 1u;
    migration_check_boot(&expected, false, 2242u);
    payload[offsetof(eeconfig_t, current_profile)] = 7;
    migration_seal(latest, sizeof(eeconfig_t), HE36_LED_PALETTE_SIZE, 45u);
    migration_check_boot(&expected, false, 2242u);
    s_settings_flash[HE36_SETTINGS_PAGE_SIZE] ^= 1u;
    migration_check_boot(&expected, true, 2242u);
    assert(he36_crc32(old, old_length) == crc);
    printf("Five-to-seven migration passed all %u interrupted flash operations and fallback checks\n",
           operations);
}
