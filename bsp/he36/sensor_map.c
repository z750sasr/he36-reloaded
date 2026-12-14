/*
 * HE36 Reloaded - sensor wiring tables (see he36_sensor_map.h for provenance).
 */
#include "he36_sensor_map.h"

/*
 * OEM conversion order: 10, 11, 12, 13, 4, 5, 6, 7, 14, 15, 8, 9.
 * Reported by the operator, matching the vendor firmware's regular sequence.
 */
const uint8_t he36_scan_channels[HE36_COLUMN_COUNT] = {
    10u, 11u, 12u, 13u, 4u, 5u, 6u, 7u, 14u, 15u, 8u, 9u,
};

const he36_pin_ref_t he36_scan_pins[HE36_COLUMN_COUNT] = {
    { 'C', 0u }, { 'C', 1u }, { 'C', 2u }, { 'C', 3u },
    { 'A', 4u }, { 'A', 5u }, { 'A', 6u }, { 'A', 7u },
    { 'C', 4u }, { 'C', 5u }, { 'B', 0u }, { 'B', 1u },
};

/* Bank enables: PC13 (bank 0), PC14 (bank 1), PB10 (bank 2), active low. */
const he36_pin_ref_t he36_bank_pins[HE36_BANK_COUNT] = {
#define BANK_PORT_B 'B'
#define BANK_PORT_C 'C'
#define BANK_PIN(port, pin) {BANK_PORT_##port, pin},
    HE36_BANK_PIN_ROWS(BANK_PIN)
#undef BANK_PIN
#undef BANK_PORT_C
#undef BANK_PORT_B
};

const uint8_t he36_bank_select_code[HE36_BANK_COUNT] = { 1u, 2u, 4u };

/*
 * Physical column of each conversion slot; column 0 is the leftmost column of
 * the key map (PA6). Derived from the verified column table and kept as data so
 * the permutation cannot drift silently.
 */
const uint8_t he36_scan_to_column[HE36_COLUMN_COUNT] = {
    11u, 10u, 8u, 9u, 7u, 6u, 0u, 1u, 2u, 3u, 4u, 5u,
};

/*
 * Key index = bank * 12 + slot. The names below follow the operator's key map
 * read column by column, then rearranged into conversion-slot order.
 */
const char *const he36_key_name[HE36_KEY_COUNT] = {
    /* bank 0 (PC13): Esc, 1..6, Tab, Q, W, E, R */
    "ESC", "1", "2", "3", "4", "5", "6", "TAB", "Q", "W", "E", "R",
    /* bank 1 (PC14): T, Caps, A, S, D, F, G, LShift, Z, X, C, V */
    "T", "CAPS", "A", "S", "D", "F", "G", "LSHIFT", "Z", "X", "C", "V",
    /* bank 2 (PB10): B, LCtrl, Fn, LAlt, Space, Grave, F1..F6 */
    "B", "LCTRL", "FN", "LALT", "SPACE", "GRAVE", "F1", "F2", "F3", "F4", "F5", "F6",
};

/* HID usage ids (page 0x07). 0xFFFF means "internal key, no HID code". */
const uint16_t he36_key_hid[HE36_KEY_COUNT] = {
    0x29u, 0x1Eu, 0x1Fu, 0x20u, 0x21u, 0x22u, 0x23u, 0x2Bu, 0x14u, 0x1Au, 0x08u, 0x15u,
    0x17u, 0x39u, 0x04u, 0x16u, 0x07u, 0x09u, 0x0Au, 0xE1u, 0x1Du, 0x1Bu, 0x06u, 0x19u,
    0x05u, 0xE0u, 0xFFFFu, 0xE2u, 0x2Cu, 0x35u, 0x3Au, 0x3Bu, 0x3Cu, 0x3Du, 0x3Eu, 0x3Fu,
};

/*
 * libhmk indexes this as [select code][input]. Only codes 1, 2 and 4 enable a
 * bank (one-hot active-low); every other row is empty, so no key can ever be
 * read from a state where two banks are enabled at once.
 */
const uint16_t he36_mux_matrix[8][HE36_COLUMN_COUNT] = {
    /* code 0: no bank enabled */
    { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u },
    /* code 1: bank 0 -> keys 1..12 (1-based) */
    { 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u, 12u },
    /* code 2: bank 1 -> keys 13..24 */
    { 13u, 14u, 15u, 16u, 17u, 18u, 19u, 20u, 21u, 22u, 23u, 24u },
    /* code 3: two banks would be enabled; never used */
    { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u },
    /* code 4: bank 2 -> keys 25..36 */
    { 25u, 26u, 27u, 28u, 29u, 30u, 31u, 32u, 33u, 34u, 35u, 36u },
    /* codes 5..7: two or three banks would be enabled; never used */
    { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u },
    { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u },
    { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u },
};

uint8_t he36_key_index(unsigned bank, unsigned slot)
{
    if (bank >= HE36_BANK_COUNT || slot >= HE36_COLUMN_COUNT) {
        return HE36_NO_KEY;
    }
    return (uint8_t)(bank * HE36_COLUMN_COUNT + slot);
}

int he36_key_cell(uint8_t key, uint8_t *bank, uint8_t *slot)
{
    if (key >= HE36_KEY_COUNT) {
        return 0;
    }
    if (bank != 0) {
        *bank = (uint8_t)(key / HE36_COLUMN_COUNT);
    }
    if (slot != 0) {
        *slot = (uint8_t)(key % HE36_COLUMN_COUNT);
    }
    return 1;
}

uint8_t he36_key_by_hid(uint16_t hid)
{
    for (uint8_t i = 0; i < HE36_KEY_COUNT; i++) {
        if (he36_key_hid[i] == hid) {
            return i;
        }
    }
    return HE36_NO_KEY;
}

uint8_t he36_key_at_column(unsigned bank, unsigned column)
{
    if (bank >= HE36_BANK_COUNT || column >= HE36_COLUMN_COUNT) {
        return HE36_NO_KEY;
    }
    for (unsigned slot = 0; slot < HE36_COLUMN_COUNT; slot++) {
        if (he36_scan_to_column[slot] == column) {
            return he36_key_index(bank, slot);
        }
    }
    return HE36_NO_KEY;
}

uint16_t he36_smooth_u16(uint16_t prev, uint16_t raw)
{
    /*
     * prev - prev/8 + raw/8 keeps 16-bit arithmetic and matches the OEM's
     * ~1/8 accumulator weight. Rounded halves are not compensated; the filter
     * is a display/actuation aid, not a measurement.
     */
    return (uint16_t)((uint32_t)prev - ((uint32_t)prev >> 3) + ((uint32_t)raw >> 3));
}
