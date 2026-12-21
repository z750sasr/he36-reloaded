/* Included by test_rgb_effects.c to exercise the real journal and HMK APIs. */
#ifdef HE36_SEVEN_PROFILES
static void cache_boot(void)
{
    wear_leveling_init();
    eeconfig_init();
    he36_led_config_init(eeconfig->current_profile);
}

static void cache_check(const eeconfig_t *expected)
{
    eeconfig_t actual;
    memset(&actual, 0xa5, sizeof(actual));
    assert(wear_leveling_read(0, &actual, sizeof(actual)));
    assert(!memcmp(&actual, expected, sizeof(actual)));
    assert(!memcmp(&CURRENT_PROFILE, &expected->profiles[expected->current_profile],
                   sizeof(CURRENT_PROFILE)));
    for (unsigned p = 0; p < NUM_PROFILES; ++p) {
        eeconfig_profile_t profile;
        he36_read_profile(p, &profile);
        assert(!memcmp(&profile, &expected->profiles[p], sizeof(profile)));
    }
}

static void cache_test_capacity(void)
{
    /* Touch a distinct byte in each block until the draft pool is full.
     * Use only the virtual byte API while the profiles contain test patterns. */
    assert(eeconfig_reset());
    assert(!he36_draft_full());
    eeconfig_t expected;
    assert(wear_leveling_read(0, &expected, sizeof(expected)));
    const uint8_t original = expected.profiles[0].keymap[0][0];
    const unsigned writes = s_settings_writes;
    unsigned filled = 0;
    for (unsigned p = 0; p < NUM_PROFILES; ++p) {
        uint8_t *data = (uint8_t *)&expected.profiles[p];
        for (unsigned pos = 0; pos < sizeof(eeconfig_profile_t); pos += 32u) {
            const unsigned addr = offsetof(eeconfig_t, profiles[p]) + pos;
            const uint8_t changed = data[pos] ^ 0x55u;
            if (wear_leveling_write(addr, &changed, 1)) {
                data[pos] = changed;
                ++filled;
                continue;
            }
            assert(filled && he36_draft_full() && !he36_draft_full());
            cache_check(&expected);
            /* A rejected replacement must not modify any existing block. */
            eeconfig_profile_t replacement = expected.profiles[p];
            uint8_t *other = (uint8_t *)&replacement;
            other[0] ^= 1u;
            other[pos] ^= 2u;
            assert(!EECONFIG_WRITE(profiles[p], &replacement));
            assert(he36_draft_full());
            cache_check(&expected);

            /* Editing an owned block is possible even at capacity. Reverting
             * to the immutable base returns that block to the free list. */
            expected.profiles[0].keymap[0][0] ^= 0x80u;
            assert(EECONFIG_WRITE(profiles[0].keymap[0][0],
                                  &expected.profiles[0].keymap[0][0]));
            assert(EECONFIG_WRITE(profiles[0].keymap[0][0], &original));
            expected.profiles[0].keymap[0][0] = original;
            assert(wear_leveling_write(addr, &changed, 1));
            data[pos] = changed;
            assert(!he36_draft_full() && s_settings_writes == writes);
            cache_check(&expected);
            assert(eeconfig_reset());
            return;
        }
    }
    assert(0 && "expected a bounded draft pool");
}

/* Compare sparse byte edits against a flat reference. Include unaligned,
 * cross-block and short final-block writes. Do not execute random bindings. */
static uint32_t cache_random(uint32_t *state)
{
    *state = *state * 1664525u + 1013904223u;
    return *state;
}

static void cache_test_random_edits(void)
{
    const unsigned writes = s_settings_writes;
    uint32_t state = 0x36a117u;
    eeconfig_t expected;
    assert(eeconfig_reset());
    assert(wear_leveling_read(0, &expected, sizeof(expected)));
    const eeconfig_profile_t defaults = expected.profiles[0];
    unsigned accepted = 0, rejected = 0;
    for (unsigned trial = 0; trial < 10000; ++trial) {
        const uint8_t p = cache_random(&state) % NUM_PROFILES;
        const unsigned action = cache_random(&state) % 31;
        if (action == 0) {
            assert(eeconfig_reset_profile(p));
            expected.profiles[p] = defaults;
        } else if (action < 5) {
            assert(EECONFIG_WRITE(current_profile, &p));
            expected.current_profile = p;
        } else {
            uint8_t bytes[80];
            const unsigned off = cache_random(&state) % sizeof(defaults);
            unsigned len = 1 + cache_random(&state) % sizeof(bytes);
            if (len > sizeof(defaults) - off) len = sizeof(defaults) - off;
            if (action < 10) {
                memcpy(bytes, (const uint8_t *)&defaults + off, len);
            } else {
                for (unsigned j = 0; j < len; ++j)
                    bytes[j] = cache_random(&state) >> 24;
            }
            if (wear_leveling_write(offsetof(eeconfig_t, profiles[p]) + off, bytes, len)) {
                memcpy((uint8_t *)&expected.profiles[p] + off, bytes, len);
                ++accepted;
            } else {
                assert(he36_draft_full());
                ++rejected;
            }
        }
        cache_check(&expected);
    }
    assert(accepted && rejected && writes == s_settings_writes);
    assert(eeconfig_reset());
    puts("10000 deterministic profile cache operations matched flat storage");
}

static void test_profile_cache(void)
{
    _Static_assert(NUM_PROFILES == 7, "seven-profile test geometry");
    memset(s_settings_flash, 0xff, sizeof(s_settings_flash));
    s_settings_fail_at = 0;
    s_transport_safe = true;
    cache_boot();
    assert(eeconfig_reset());
    const eeconfig_profile_t defaults = CURRENT_PROFILE;
    assert(defaults.actuation_map[0].actuation_point == DEFAULT_ACTUATION_POINT);
    assert(defaults.macros[NUM_MACRO_NODES - 1].next == MACRO_NODE_NONE);
    save(HE36_SETTINGS_SAVED);
    const unsigned before = s_settings_writes;
    const void *committed = he36_settings_journal_config();
    assert(committed);
    const unsigned payload_size = sizeof(eeconfig_t) + HE36_LED_PALETTE_SIZE;
    const uint32_t original_crc = he36_crc32(committed, payload_size);

    eeconfig_t expected;
    assert(wear_leveling_read(0, &expected, sizeof(expected)));
    assert(expected.magic_start == EECONFIG_MAGIC_START &&
           expected.magic_end == EECONFIG_MAGIC_END && expected.version == EECONFIG_VERSION);
    const uint8_t invalid = NUM_PROFILES;
    const uint8_t pair[] = {4, 5};
    assert(!EECONFIG_WRITE(current_profile, &invalid));
    assert(!EECONFIG_WRITE(last_non_default_profile, &invalid));
    assert(!eeconfig_reset_profile(invalid));
    assert(!layout_set_profile(invalid));
    assert(!wear_leveling_write(UINT32_MAX, pair, 2));
    assert(!wear_leveling_read(1, &expected, UINT32_MAX));
    assert(!wear_leveling_write(0, NULL, 1) && !wear_leveling_read(0, NULL, 1));
    assert(!wear_leveling_write(offsetof(eeconfig_t, profiles) - 1u, pair, 2));
    assert(!wear_leveling_write(offsetof(eeconfig_t, profiles[1]) - 1u, pair, 2));
    assert(!wear_leveling_write(offsetof(eeconfig_t, magic_end), pair, 2));
    assert(!wear_leveling_read(WL_VIRTUAL_SIZE - 1u, &expected, 2));
    assert(wear_leveling_read(WL_VIRTUAL_SIZE, NULL, 0));
    assert(wear_leveling_write(WL_VIRTUAL_SIZE, NULL, 0));
    assert(he36_settings_journal_begin() == HE36_SETTINGS_SAVED);
    cache_check(&expected);

    for (unsigned p = 0; p < NUM_PROFILES; ++p) {
        eeconfig_profile_t *profile = &expected.profiles[p];
        for (unsigned layer = 0; layer < EECONFIG_KEYMAP_LAYERS; ++layer)
            profile->keymap[layer][35] = (uint8_t)(KC_A + p + layer);
        profile->actuation_map[35] = (actuation_t){
            .actuation_point = 55u + p, .rt_down = 4u + p, .rt_up = 11u + p,
        };
        profile->advanced_keys[NUM_ADVANCED_KEYS - 1] = (advanced_key_t){
            .key = 35, .type = AK_TYPE_MACRO, .macro = {.head = NUM_MACRO_NODES - 1},
        };
        profile->macros[NUM_MACRO_NODES - 1] = (macro_node_t){
            .keycode = KC_A + p, .action = MACRO_ACTION_TAP, .delay = 25u + p,
            .next = MACRO_NODE_NONE,
        };
        profile->gamepad_buttons[35] = GP_BUTTON_LS_UP;
        profile->gamepad_options.analog_curve[0][0] = 5u + p;
        profile->tick_rate = 1u + p;
        assert(EECONFIG_WRITE(profiles[p], profile));
        const uint8_t rgb[] = {1u + p, 2u + p, 3u + p};
        assert(he36_led_config_set_keys(p, 2, 35, 1, rgb));
        assert(he36_led_config_set_bar(p, 1, 4, 1, rgb));
    }

    for (unsigned n = 1; n <= 2u * NUM_PROFILES; ++n) {
        const uint8_t p = n % NUM_PROFILES;
        assert(layout_set_profile(p));
        expected.current_profile = p;
        if (p) expected.last_non_default_profile = p;
        cache_check(&expected);
        uint8_t rgb[3];
        assert(he36_led_config_get_keys(p, 2, 35, 1, rgb) && rgb[0] == 1u + p);
        assert(he36_led_config_get_bar(p, 1, 4, 1, rgb) && rgb[2] == 3u + p);
    }
    assert(s_settings_writes == before);

    /* Duplicate an inactive draft into the active profile and reset its
     * source. The destination must still have an independent copy. */
    eeconfig_profile_t duplicate;
    he36_read_profile(6, &duplicate);
    assert(EECONFIG_WRITE(profiles[0], &duplicate));
    expected.profiles[0] = expected.profiles[6];
    assert(eeconfig_reset_profile(6));
    expected.profiles[6] = defaults;
    cache_check(&expected);
    assert(eeconfig_reset_profile(0));
    expected.profiles[0] = defaults;
    assert(layout_set_profile(5));
    expected.current_profile = expected.last_non_default_profile = 5;
    cache_check(&expected);

    /* A failed page write or a newer edit cannot retire draft blocks. */
    s_settings_fail_at = s_settings_writes + 7u;
    save(HE36_SETTINGS_FLASH_ERROR);
    s_settings_fail_at = 0;
    assert(he36_settings_journal_config() == committed);
    assert(he36_crc32(committed, payload_size) == original_crc);
    cache_check(&expected);
    assert(he36_settings_journal_begin() == HE36_SETTINGS_BUSY);
    for (unsigned i = 0; i < 6; ++i) he36_settings_task();
    assert(he36_settings_journal_status() == HE36_SETTINGS_BUSY);
    const uint8_t new_key = KC_A;
    assert(EECONFIG_WRITE(profiles[0].keymap[0][0], &new_key));
    expected.profiles[0].keymap[0][0] = new_key;
    assert(he36_settings_journal_status() == HE36_SETTINGS_CHANGED);
    assert(he36_settings_journal_config() == committed);
    assert(he36_crc32(committed, payload_size) == original_crc);
    cache_check(&expected);
    save(HE36_SETTINGS_SAVED);
    cache_check(&expected);
    cache_boot();
    cache_check(&expected);
    for (unsigned p = 0; p < NUM_PROFILES; ++p) {
        const uint8_t rgb[] = {1u + p, 2u + p, 3u + p};
        uint8_t actual[3];
        assert(he36_led_config_get_keys(p, 2, 35, 1, actual) && !memcmp(actual, rgb, 3));
        assert(he36_led_config_get_bar(p, 1, 4, 1, actual) && !memcmp(actual, rgb, 3));
    }
    const unsigned writes = s_settings_writes;
    assert(EECONFIG_WRITE(profiles[0].keymap[0][0], &new_key));
    assert(he36_settings_journal_begin() == HE36_SETTINGS_SAVED);
    assert(s_settings_writes == writes);
    cache_test_capacity();
    cache_test_random_edits();
}
#endif
