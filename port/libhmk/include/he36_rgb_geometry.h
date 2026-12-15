#ifndef HE36_RGB_GEOMETRY_H
#define HE36_RGB_GEOMETRY_H

#include "he36_led_strip.h"

typedef struct {
    uint8_t x, y, heading;
} he36_rgb_position_t;

/* Six-row hmkconf layout in sensor-index order. The heading is the original
 * octant approximation reduced modulo 256. Transport owns chain order. */
static const he36_rgb_position_t he36_rgb_key_positions[HE36_LED_KEY_COUNT] = {
    { 17,   0, 165}, { 52,  51, 161}, { 87,  51, 175}, {122,  51, 190},
    {157,  51, 204}, {192,  51, 218}, {227,  51, 232}, { 26, 102, 136},
    { 70, 102, 142}, {105, 102, 164}, {140, 102, 206}, {175, 102, 239},
    {210, 102, 246}, { 31, 153, 120}, { 79, 153, 112}, {114, 153,  81},
    {149, 153,  38}, {184, 153,  14}, {219, 153,   8}, { 39, 204, 101},
    { 96, 204,  77}, {131, 204,  63}, {166, 204,  48}, {201, 204,  34},
    {236, 204,  22}, { 22, 255,  90}, { 66, 255,  79}, {109, 255,  68},
    {179, 255,  52}, { 17,  51, 150}, { 52,   0, 173}, { 87,   0, 182},
    {122,   0, 191}, {157,   0, 199}, {192,   0, 208}, {227,   0, 216},
};

/* Floor(255 * index / (HE36_LED_BAR_COUNT - 1)), at y = 0. */
static const he36_rgb_position_t he36_rgb_bar_positions[HE36_LED_BAR_COUNT] = {
    {  0,   0, 160}, { 63,   0, 176}, {127,   0, 192}, {191,   0, 207}, {255,   0, 223},
};

#endif
