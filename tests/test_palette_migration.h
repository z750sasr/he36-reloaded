/* The historical sizes below intentionally do not depend on current structs.
 * Each array has a separate profile stride, including the Fn key masks. */
static void test_palette_migration(void)
{
    static const unsigned strides[] = {108, 15, 216, 10, 1, 14, 30, 2, 25, 24};
    static const unsigned lengths[] = {
        492, 1400, 1584,
#ifdef HE36_SEVEN_PROFILES
        2105, 2225, 2230,
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 5
        2238, 2242,
#endif
#endif
    };
    uint8_t *const palette = he36_led_config_palette();
    const unsigned count = HE36_LED_CONFIG_PROFILES;
    for (unsigned i = 0; i < sizeof(lengths) / sizeof(lengths[0]); ++i) {
        const unsigned length = lengths[i];
        const unsigned old = length <= 1584u ? 4u : 5u;
        uint8_t source[2242] = {0};
        uint8_t expected[HE36_LED_PALETTE_SIZE] = {0};
        for (unsigned b = 0; b < length; ++b)
            source[b] = (uint8_t)(1u + (b * 71u + b / 257u) % 255u);
        unsigned src = 0, dst = 0;
        for (unsigned j = 0; j < sizeof(strides) / sizeof(strides[0]); ++j) {
            memcpy(expected + dst, source + src, old * strides[j]);
            for (unsigned p = old; p < count; ++p) {
                uint8_t *slot = expected + dst + p * strides[j];
                if (j == 0)
                    memset(slot, 24, 108);
                if (j == 1)
                    for (unsigned bar = 0; bar < 5; ++bar)
                        slot[bar * 3] = HE36_LED_CHANNEL_CAP;
            }
            src += old * strides[j];
            dst += count * strides[j];
        }
        if (length > src)
            memcpy(expected + dst, source + src, length - src);
        memset(palette, 0, sizeof(expected));
        memcpy(palette, source, length);
#ifdef HE36_SEVEN_PROFILES
        if (old == 5u)
            he36_led_config_migrate_five();
        else
#endif
            he36_led_config_migrate_palette();
        assert(memcmp(palette, expected, sizeof(expected)) == 0);
    }
    memset(palette, 0, HE36_LED_PALETTE_SIZE);
}
