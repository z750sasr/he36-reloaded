/*
 * HE36 Reloaded - sensor wiring as data (no registers, host-testable).
 *
 * Every table in this file is a VERIFIED board fact reported by the operator
 * from the OEM image and the PCB silkscreen (see docs/SENSORS.md):
 *
 *   - 12 ADC1 channels in one fixed conversion order,
 *   - 3 bank enable lines, active-low, one-hot,
 *   - 36 keys, each one cell of (bank, conversion slot).
 *
 * Layout: key index = bank * 12 + slot, slot being the position in the OEM
 * conversion order. Nothing here depends on the physical column order; that
 * order is recorded separately (he36_scan_to_column) because the keymap and
 * the case legends need it.
 */
#ifndef HE36_SENSOR_MAP_H
#define HE36_SENSOR_MAP_H

#include <stdint.h>

#define HE36_KEY_COUNT 36u
#define HE36_BANK_COUNT 3u
#define HE36_COLUMN_COUNT 12u
#define HE36_NO_KEY 0xFFu

typedef struct {
    char    port; /* 'A'..'D' */
    uint8_t pin;  /* 0..15 */
} he36_pin_ref_t;

/* ADC1 channel numbers in OEM conversion order (PC0, PC1, ... PB1). */
extern const uint8_t he36_scan_channels[HE36_COLUMN_COUNT];

/* The same slots as (port, pin), so the mapping can be printed and tested. */
extern const he36_pin_ref_t he36_scan_pins[HE36_COLUMN_COUNT];

/* Canonical active-low bank pins, in bank order. Used by both the public
 * wiring descriptor and the scanner's flash-resident GPIO table. */
#define HE36_BANK_PIN_ROWS(X) X(C, 13u) X(C, 14u) X(B, 10u)

/* Bank enable pins, index = bank number: PC13, PC14, PB10. */
extern const he36_pin_ref_t he36_bank_pins[HE36_BANK_COUNT];

/*
 * libhmk selects a multiplexer cell with a small binary code and indexes its
 * matrix by that code. On this board the banks are one-hot active-low, so the
 * code is used only as a row index: 1 -> bank 0, 2 -> bank 1, 4 -> bank 2.
 */
extern const uint8_t he36_bank_select_code[HE36_BANK_COUNT];

/* Physical column (left to right on the PCB) of each conversion slot. */
extern const uint8_t he36_scan_to_column[HE36_COLUMN_COUNT];

/* HID usage id per key index; 0xFFFF marks keys with no HID code. */
extern const uint16_t he36_key_hid[HE36_KEY_COUNT];

/* Short uppercase name per key index, for bring-up output. */
extern const char *const he36_key_name[HE36_KEY_COUNT];

/* libhmk-shaped matrix: [select code][conversion slot] -> 1-based key, 0 none. */
extern const uint16_t he36_mux_matrix[8][HE36_COLUMN_COUNT];

/* Key index for a wired cell, or HE36_NO_KEY. */
uint8_t he36_key_index(unsigned bank, unsigned slot);

/* Inverse of he36_key_index; returns 0 when the key index is out of range. */
int he36_key_cell(uint8_t key, uint8_t *bank, uint8_t *slot);

/* Key index holding a HID usage id, or HE36_NO_KEY. */
uint8_t he36_key_by_hid(uint16_t hid);

/* Key index of the (bank, physical column) cell, or HE36_NO_KEY. */
uint8_t he36_key_at_column(unsigned bank, unsigned column);

/* OEM-style smoothing: next = prev - prev/8 + raw/8 (a one-pole 1/8 filter). */
uint16_t he36_smooth_u16(uint16_t prev, uint16_t raw);

#endif /* HE36_SENSOR_MAP_H */
