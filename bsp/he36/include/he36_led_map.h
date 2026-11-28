/*
 * HE36 Reloaded - RGB chain order to key index.
 *
 * The two LED chains are not keyed in the same order as the sensor matrix, so
 * a per-key effect needs one translation table. Chain order comes from
 * wiring.json (HE30 v0.28 sources, owner multimeter tracing and physical chain
 * order): Esc, F1..F6, 6, 5, 4, 3, 2, 1, Grave, Tab, Q, W, E, R, T, G, F, D, S,
 * A, Caps, LShift, Z, X, C, V, B, Space, Alt, Fn, Ctrl.
 *
 * That list is written in legends, not indices, so the table below was derived
 * by matching each legend against he36_key_name[] (see bsp/he36/sensor_map.c).
 * It is the inverse of the donor's led_to_key[] array after translating the
 * donor's key numbering, which the same file encodes differently; the two agree
 * entry for entry after that translation.
 *
 * Evidence grade: P. A wrong entry costs nothing but a wrongly lit key, and the
 * first visual check is one press of Esc, which must light chain position 0.
 */
#ifndef HE36_LED_MAP_H
#define HE36_LED_MAP_H

#include <stdint.h>

#include "he36_led_strip.h"

/* Led chain index -> key index (bank * 12 + conversion slot). */
extern const uint8_t he36_led_key_order[HE36_LED_KEY_COUNT];

#endif /* HE36_LED_MAP_H */