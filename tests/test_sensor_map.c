#include <string.h>

#include "he36_sensor_map.h"
#include "he36_sensor.h"
#include "he36_led_map.h"
#include "test_framework.h"

/* Physical column -> conversion slot, as documented in docs/SENSORS.md. */
static const uint8_t k_column_to_slot[HE36_COLUMN_COUNT] = {
    6u, 7u, 8u, 9u, 10u, 11u, 5u, 4u, 2u, 3u, 1u, 0u,
};

static const char *const k_expected_key_names[HE36_KEY_COUNT] = {
    "ESC", "1", "2", "3", "4", "5", "6", "TAB", "Q", "W", "E", "R",
    "T", "CAPS", "A", "S", "D", "F", "G", "LSHIFT", "Z", "X", "C", "V",
    "B", "LCTRL", "FN", "LALT", "SPACE", "GRAVE", "F1", "F2", "F3", "F4", "F5", "F6",
};

static const uint16_t k_expected_hid[HE36_KEY_COUNT] = {
    0x29u, 0x1Eu, 0x1Fu, 0x20u, 0x21u, 0x22u, 0x23u, 0x2Bu, 0x14u, 0x1Au, 0x08u, 0x15u,
    0x17u, 0x39u, 0x04u, 0x16u, 0x07u, 0x09u, 0x0Au, 0xE1u, 0x1Du, 0x1Bu, 0x06u, 0x19u,
    0x05u, 0xE0u, 0xFFFFu, 0xE2u, 0x2Cu, 0x35u, 0x3Au, 0x3Bu, 0x3Cu, 0x3Du, 0x3Eu, 0x3Fu,
};

static const uint8_t k_expected_led_key_order[HE36_KEY_COUNT] = {
    0u, 30u, 31u, 32u, 33u, 34u, 35u, 6u, 5u, 4u, 3u, 2u,
    1u, 29u, 7u, 8u, 9u, 10u, 11u, 12u, 18u, 17u, 16u, 15u,
    14u, 13u, 19u, 20u, 21u, 22u, 23u, 24u, 28u, 27u, 26u, 25u,
};

/* Expected wiring per conversion slot: (port, pin, ADC1 channel). */
static const struct {
    char port;
    uint8_t pin;
    uint8_t channel;
} k_slot_wiring[HE36_COLUMN_COUNT] = {
    { 'C', 0u, 10u },  { 'C', 1u, 11u }, { 'C', 2u, 12u }, { 'C', 3u, 13u },
    { 'A', 4u, 4u },   { 'A', 5u, 5u },  { 'A', 6u, 6u },  { 'A', 7u, 7u },
    { 'C', 4u, 14u },  { 'C', 5u, 15u }, { 'B', 0u, 8u },  { 'B', 1u, 9u },
};

static void test_key_index_and_cell(void)
{
    HE36_CHECK_EQ(HE36_KEY_COUNT, HE36_BANK_COUNT * HE36_COLUMN_COUNT);

    for (unsigned key = 0; key < HE36_KEY_COUNT; key++) {
        uint8_t bank = 0xFFu;
        uint8_t slot = 0xFFu;

        HE36_CHECK(he36_key_cell((uint8_t)key, &bank, &slot));
        HE36_CHECK(strcmp(he36_key_name[key], k_expected_key_names[key]) == 0);
        HE36_CHECK_EQ(he36_key_hid[key], k_expected_hid[key]);
        HE36_CHECK_EQ(bank, key / HE36_COLUMN_COUNT);
        HE36_CHECK_EQ(slot, key % HE36_COLUMN_COUNT);
        HE36_CHECK_EQ(he36_key_index(bank, slot), key);
    }

    HE36_CHECK_EQ(he36_key_cell(HE36_KEY_COUNT, 0, 0), 0);
    HE36_CHECK_EQ(he36_key_index(HE36_BANK_COUNT, 0u), HE36_NO_KEY);
    HE36_CHECK_EQ(he36_key_index(0u, HE36_COLUMN_COUNT), HE36_NO_KEY);
    /* A null out-parameter must be tolerated: callers often want only one. */
    HE36_CHECK(he36_key_cell(5u, 0, 0));
}

static void test_matrix(void)
{
    unsigned seen[HE36_KEY_COUNT];

    memset(seen, 0, sizeof(seen));

    for (unsigned code = 0; code < 8u; code++) {
        int wired = 0;

        for (unsigned slot = 0; slot < HE36_COLUMN_COUNT; slot++) {
            if (he36_mux_matrix[code][slot] != 0u) {
                wired++;
            }
        }

        /* Only the three one-hot codes may address a bank. */
        if (code == 1u || code == 2u || code == 4u) {
            unsigned bank = (code == 1u) ? 0u : (code == 2u ? 1u : 2u);

            HE36_CHECK_EQ(he36_bank_select_code[bank], code);
            HE36_CHECK_EQ(wired, HE36_COLUMN_COUNT);
            for (unsigned slot = 0; slot < HE36_COLUMN_COUNT; slot++) {
                uint16_t key = he36_mux_matrix[code][slot];

                HE36_CHECK_EQ(key, bank * HE36_COLUMN_COUNT + slot + 1u);
                HE36_CHECK(key >= 1u && key <= HE36_KEY_COUNT);
                seen[key - 1u]++;
            }
        } else {
            HE36_CHECK_EQ(wired, 0);
        }
    }

    /* Every key is addressed by exactly one cell of the matrix. */
    for (unsigned key = 0; key < HE36_KEY_COUNT; key++) {
        HE36_CHECK_EQ(seen[key], 1u);
        const unsigned bank = key / HE36_COLUMN_COUNT;
        const unsigned slot = key % HE36_COLUMN_COUNT;
        HE36_CHECK_EQ(he36_mux_matrix[he36_bank_select_code[bank]][slot],
                      key + 1u);
    }
}

static void test_wiring_tables(void)
{
    unsigned channel_seen[16];
    unsigned pin_seen[4][16];
    unsigned column_seen[HE36_COLUMN_COUNT];

    memset(channel_seen, 0, sizeof(channel_seen));
    memset(pin_seen, 0, sizeof(pin_seen));
    memset(column_seen, 0, sizeof(column_seen));

    for (unsigned slot = 0; slot < HE36_COLUMN_COUNT; slot++) {
        HE36_CHECK_EQ(he36_scan_channels[slot], k_slot_wiring[slot].channel);
        HE36_CHECK_EQ(he36_scan_pins[slot].port, k_slot_wiring[slot].port);
        HE36_CHECK_EQ(he36_scan_pins[slot].pin, k_slot_wiring[slot].pin);

        HE36_CHECK(he36_scan_channels[slot] < 16u);
        HE36_CHECK(he36_scan_pins[slot].pin < 16u);
        channel_seen[he36_scan_channels[slot]]++;

        unsigned port = (unsigned)(he36_scan_pins[slot].port - 'A');

        HE36_CHECK(port < 4u);
        pin_seen[port][he36_scan_pins[slot].pin]++;
    }

    for (unsigned channel = 0; channel < 16u; channel++) {
        HE36_CHECK(channel_seen[channel] <= 1u);
    }
    for (unsigned port = 0; port < 4u; port++) {
        for (unsigned pin = 0; pin < 16u; pin++) {
            HE36_CHECK(pin_seen[port][pin] <= 1u);
        }
    }

    /* The column permutation must be exactly invertible and cover 0..11. */
    for (unsigned slot = 0; slot < HE36_COLUMN_COUNT; slot++) {
        unsigned column = he36_scan_to_column[slot];

        HE36_CHECK(column < HE36_COLUMN_COUNT);
        column_seen[column]++;
        HE36_CHECK_EQ(k_column_to_slot[column], slot);
    }
    for (unsigned column = 0; column < HE36_COLUMN_COUNT; column++) {
        HE36_CHECK_EQ(column_seen[column], 1u);
    }

    /* (bank, physical column) must address each key exactly once. */
    unsigned cell_seen[HE36_KEY_COUNT] = { 0 };

    for (unsigned bank = 0; bank < HE36_BANK_COUNT; bank++) {
        for (unsigned column = 0; column < HE36_COLUMN_COUNT; column++) {
            uint8_t key = he36_key_at_column(bank, column);

            HE36_CHECK(key < HE36_KEY_COUNT);
            if (key < HE36_KEY_COUNT) {
                cell_seen[key]++;
            }
        }
    }
    for (unsigned key = 0; key < HE36_KEY_COUNT; key++) {
        HE36_CHECK_EQ(cell_seen[key], 1u);
    }

    HE36_CHECK_EQ(he36_key_at_column(HE36_BANK_COUNT, 0u), HE36_NO_KEY);
    HE36_CHECK_EQ(he36_key_at_column(0u, HE36_COLUMN_COUNT), HE36_NO_KEY);
}

static void test_banks(void)
{
    HE36_CHECK_EQ(he36_bank_pins[0].port, 'C');
    HE36_CHECK_EQ(he36_bank_pins[0].pin, 13u);
    HE36_CHECK_EQ(he36_bank_pins[1].port, 'C');
    HE36_CHECK_EQ(he36_bank_pins[1].pin, 14u);
    HE36_CHECK_EQ(he36_bank_pins[2].port, 'B');
    HE36_CHECK_EQ(he36_bank_pins[2].pin, 10u);

    /* One-hot: the three codes must share no bit and be non-zero. */
    HE36_CHECK_EQ(he36_bank_select_code[0] & he36_bank_select_code[1], 0u);
    HE36_CHECK_EQ(he36_bank_select_code[0] & he36_bank_select_code[2], 0u);
    HE36_CHECK_EQ(he36_bank_select_code[1] & he36_bank_select_code[2], 0u);
    for (unsigned i = 0; i < HE36_BANK_COUNT; i++) {
        HE36_CHECK(he36_bank_select_code[i] != 0u);
        HE36_CHECK(he36_bank_select_code[i] < 8u);
    }
}

static void test_key_names(void)
{
    unsigned led_seen[HE36_KEY_COUNT] = {0};
    for (unsigned key = 0; key < HE36_KEY_COUNT; key++) {
        HE36_CHECK(he36_key_name[key] != 0);
        HE36_CHECK(strlen(he36_key_name[key]) > 0u);
        HE36_CHECK(strlen(he36_key_name[key]) <= 6u);

        for (unsigned other = key + 1u; other < HE36_KEY_COUNT; other++) {
            HE36_CHECK(strcmp(he36_key_name[key], he36_key_name[other]) != 0);
            HE36_CHECK(he36_key_hid[key] != he36_key_hid[other]);
        }
    }

    /* Every RGB chain position remains associated with the canonical legend. */
    for (unsigned led = 0; led < HE36_KEY_COUNT; ++led) {
        const uint8_t key = he36_led_key_order[led];
        HE36_CHECK_EQ(key, k_expected_led_key_order[led]);
        HE36_CHECK(key < HE36_KEY_COUNT);
        if (key < HE36_KEY_COUNT) {
            led_seen[key]++;
        }
    }
    for (unsigned key = 0; key < HE36_KEY_COUNT; ++key) {
        HE36_CHECK_EQ(led_seen[key], 1u);
    }

    /* Spot checks against the operator's key map. */
    HE36_CHECK_EQ(he36_key_by_hid(0x29u), 0u);  /* Esc     */
    HE36_CHECK_EQ(he36_key_by_hid(0x04u), 14u); /* A       */
    HE36_CHECK_EQ(he36_key_by_hid(0x2Cu), 28u); /* Space   */
    HE36_CHECK_EQ(he36_key_by_hid(0x3Au), 30u); /* F1      */
    HE36_CHECK_EQ(he36_key_by_hid(0xFFFFu), 26u); /* Fn, no HID code */
    HE36_CHECK_EQ(he36_key_by_hid(0x00u), HE36_NO_KEY);
    HE36_CHECK(strcmp(he36_key_name[0], "ESC") == 0);
    HE36_CHECK(strcmp(he36_key_name[36 - 1], "F6") == 0);
}

static void test_smoothing(void)
{
    /* First step from zero moves by raw/8: the OEM's ~1/8 weight. */
    HE36_CHECK_EQ(he36_smooth_u16(0u, 800u), 100u);
    HE36_CHECK_EQ(he36_smooth_u16(800u, 800u), 800u);
    HE36_CHECK_EQ(he36_smooth_u16(0u, 0u), 0u);
    HE36_CHECK_EQ(he36_smooth_u16(4095u, 0u), 4095u - (4095u >> 3));

    /* Monotone convergence towards a step, never overshooting it. */
    uint16_t value = 0u;

    for (unsigned i = 0; i < 200u; i++) {
        uint16_t next = he36_smooth_u16(value, 800u);

        HE36_CHECK(next >= value);
        HE36_CHECK(next <= 800u);
        value = next;
    }
    HE36_CHECK_EQ(value, 800u);

    /*
     * A full-scale step stays inside the 12-bit range and settles on a fixed
     * point of the truncating filter: v - floor(v/8) + floor(raw/8) == v holds
     * for any v whose v/8 equals raw/8, i.e. a dead band of raw % 8 counts
     * (0..7). That is the OEM's filter, and it is why libhmk's own EMA runs on
     * the raw counts rather than on this diagnostic copy.
     */
    value = 0u;
    for (unsigned i = 0; i < 200u; i++) {
        value = he36_smooth_u16(value, 4095u);
        HE36_CHECK(value <= 4095u);
    }
    HE36_CHECK(value <= 4095u && value >= 4095u - 7u);
    HE36_CHECK_EQ(he36_smooth_u16(value, 4095u), value); /* stable */
}

static void test_snapshot_retry_gate(void)
{
    HE36_CHECK(!he36_sensor_snapshot_retry_allowed(1, 8u, 7u));
    HE36_CHECK(!he36_sensor_snapshot_retry_allowed(0, 8u, 7u));
    HE36_CHECK(!he36_sensor_snapshot_retry_allowed(-1, 7u, 7u));
    HE36_CHECK(he36_sensor_snapshot_retry_allowed(-1, 8u, 7u));
    HE36_CHECK(he36_sensor_snapshot_retry_allowed(-1, 0u, UINT32_MAX));
    HE36_CHECK(!he36_sensor_snapshot_retry_allowed(-2, 8u, 7u));
}

void test_sensor_map(void)
{
    /* The former positional diagnostic initializer placed zero in settle_us.
     * Keep the exact corrected experiment and rejection boundary host-tested. */
    HE36_CHECK(he36_sensor_tuning_valid(1u, 12u));
    HE36_CHECK(!he36_sensor_tuning_valid(1u, 0u));
    HE36_CHECK(!he36_sensor_tuning_valid(8u, 12u));
    HE36_CHECK(!he36_sensor_tuning_valid(1u, 501u));
    test_snapshot_retry_gate();
    test_key_index_and_cell();
    test_matrix();
    test_wiring_tables();
    test_banks();
    test_key_names();
    test_smoothing();
}
