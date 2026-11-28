/*
 * HE36 Reloaded - RGB chain order to key index (see he36_led_map.h).
 */
#include "he36_led_map.h"

const uint8_t he36_led_key_order[HE36_LED_KEY_COUNT] = {
    /* chain 0..6   : Esc, F1, F2, F3, F4, F5, F6 */
    0u, 30u, 31u, 32u, 33u, 34u, 35u,
    /* chain 7..12  : 6, 5, 4, 3, 2, 1 */
    6u, 5u, 4u, 3u, 2u, 1u,
    /* chain 13..18 : Grave, Tab, Q, W, E, R */
    29u, 7u, 8u, 9u, 10u, 11u,
    /* chain 19..23 : T, G, F, D, S */
    12u, 18u, 17u, 16u, 15u,
    /* chain 24..29 : A, Caps, LShift, Z, X, C */
    14u, 13u, 19u, 20u, 21u, 22u,
    /* chain 30..35 : V, B, Space, Alt, Fn, Ctrl */
    23u, 24u, 28u, 27u, 26u, 25u,
};