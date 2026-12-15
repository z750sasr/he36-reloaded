#ifndef HE36_RGB_EFFECTS_H
#define HE36_RGB_EFFECTS_H

#include <stdbool.h>
#include <stdint.h>

#include "he36_led_strip.h"

#define HE36_RGB_FLASH_START 0x08030000u
#define HE36_RGB_FLASH_END   0x08031000u
#define HE36_RGB_REVERSE 1u
#define HE36_RGB_RAINBOW 2u
#define HE36_RGB_KEY_PRESETS 24u

enum {
    HE36_RGB_CUSTOM = 0,
    HE36_RGB_SPECTRUM = 1,
    HE36_RGB_STAIRS,
    HE36_RGB_STATIC,
    HE36_RGB_BREATHING,
    HE36_RGB_FLOWERS,
    HE36_RGB_WAVES,
    HE36_RGB_VERTICAL_WAVES,
    HE36_RGB_FOUNTAIN,
    HE36_RGB_GALAXY,
    HE36_RGB_ROTATION,
    HE36_RGB_TIDE,
    HE36_RGB_OCEAN,
    HE36_RGB_RIPPLES,
    HE36_RGB_LIT_RIPPLES,
    HE36_RGB_SINGLE_POINT,
    HE36_RGB_GRID,
    HE36_RGB_PIANO,
    HE36_RGB_FLOW,
    HE36_RGB_RAINDROPS,
    HE36_RGB_STARLIGHT,
    HE36_RGB_FIREWORKS,
    HE36_RGB_WAVEBAND,
    HE36_RGB_PALETTE_CYCLE,
    HE36_RGB_OFF = 255,
};

enum {
    HE36_RGB_FX_OFF,
    HE36_RGB_FX_DEPTH,
    HE36_RGB_FX_NEIGHBORS,
    HE36_RGB_FX_GAUGE,
    HE36_RGB_FX_COUNT,
};

/* Encoded separately so existing speed indices retain their saved meanings. */
#define HE36_RGB_SPEED_HALF_STEP 6u

typedef struct {
    uint8_t mode;
    uint8_t speed;           /* 1..5, or HE36_RGB_SPEED_HALF_STEP for the bar */
    uint8_t flags;           /* Direction and color mode */
    uint8_t dim;             /* 100 - brightness, zero on migration */
    he36_led_rgb_t color;
} he36_rgb_settings_t;

typedef struct {
    uint8_t x, y;            /* Coordinates scaled to 0..255 */
    uint8_t index;           /* Physical chain index */
    uint8_t held;
    uint16_t age;           /* Milliseconds since this key's last press */
    uint8_t origin_x, origin_y;
    uint16_t origin_age;    /* Milliseconds since the latest press in the zone */
    uint8_t heading;
    bool heading_valid;
} he36_rgb_pixel_t;

#ifdef HE36_RGB_SMOOTH_30FPS
typedef struct {
    uint32_t deadline;
    uint8_t fraction;
} he36_rgb_clock_t;

/* Due opportunities, including discarded deadlines. Emit only the latest.
 * Clock must be observed within half the uint32_t millisecond range. */
static inline uint32_t he36_rgb_clock_poll(he36_rgb_clock_t *clock, uint32_t now,
                                          uint32_t *frame, unsigned fps)
{
    if ((int32_t)(now - clock->deadline) < 0)
        return 0;
    const uint32_t cycles = (now - clock->deadline) / 100u;
    clock->deadline += 100u * cycles;
    uint32_t due = cycles * (fps / 10u);
    do {
        *frame = clock->deadline;
        /* 16/17/17 and 33/33/34 share every keyboard deadline. */
        if (fps == 60u)
            clock->deadline += 16u + (clock->fraction != 0u);
        else
            clock->deadline += 33u + (clock->fraction == 2u);
        clock->fraction = clock->fraction == 2u ? 0u : clock->fraction + 1u;
        ++due;
    } while ((int32_t)(now - clock->deadline) >= 0);
    return due;
}

typedef struct {
    uint32_t time, motion;
    uint16_t breathing;
    uint8_t rate;
} he36_rgb_frame_t;

uint16_t he36_rgb_breathing(uint16_t phase);
he36_rgb_frame_t he36_rgb_prepare(const he36_rgb_settings_t *settings, uint64_t elapsed_ms);
he36_led_rgb_t he36_rgb_effect(const he36_rgb_settings_t *settings,
                                       const he36_rgb_pixel_t *pixel,
                                       const he36_rgb_frame_t *frame, unsigned level);
#endif

int he36_rgb_install(void);
int he36_rgb_ready(void);
int he36_flash_rgb_page(uint32_t address, const uint32_t *page);
#ifndef HE36_RGB_SMOOTH_30FPS
he36_led_rgb_t he36_rgb_effect(const he36_rgb_settings_t *settings,
                             const he36_rgb_pixel_t *pixel, uint32_t ms);
#endif
uint16_t he36_rgb_fx_peak(uint16_t peak, uint8_t key);
he36_led_rgb_t he36_rgb_fx(uint8_t mode, uint8_t key, uint16_t peak, he36_led_rgb_t base);

#endif
