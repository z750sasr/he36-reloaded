/*
 * HE36 Reloaded - libhmk board configuration for this keyboard.
 *
 * These are the values that libhmk's build system would emit from
 * keyboards/he36/keyboard.json (scripts/make.py). They are committed here so the
 * hardware port can be compiled and statically checked against the real libhmk
 * headers before the rest of the firmware is ported.
 *
 * Rules for this file:
 *   - every value that describes the PCB must match docs/SENSORS.md and the
 *     tables in bsp/he36/sensor_map.c; analog.c checks that at start-up;
 *   - nothing here may guess a physical fact. If it is not measured, it is not
 *     in this file.
 */
#ifndef HE36_LIBHMK_CONFIG_H
#define HE36_LIBHMK_CONFIG_H

/* ---- keyboard geometry ---------------------------------------------- */
#ifdef HE36_RGB_EFFECTS
#ifdef HE36_SEVEN_PROFILES
#define NUM_PROFILES 7
#else
#define NUM_PROFILES 5
#endif
#define HE36_FIFTH_PROFILE 4
/* One EMA update per fresh bank instead of several updates on the same sample. */
#define MATRIX_EMA_ALPHA_EXPONENT 3
#else
#define NUM_PROFILES 4
#endif
#define NUM_LAYERS 3
/* Preserve the fourth keymap slot in existing eeconfig records. */
#define EECONFIG_KEYMAP_LAYERS 4
#define NUM_KEYS 36
#define NUM_ADVANCED_KEYS 32
#define NUM_DYNAMIC_KEYSTROKE_MAX_BINDINGS 8
#define NUM_MACRO_NODES 64

/* ---- analog front end ------------------------------------------------ */
/* 12 ADC1 inputs, one per sensor column of the selected bank. */
#define ADC_NUM_CHANNELS 12
#define ADC_RESOLUTION 12

/* One 12-way bank of Hall sensors per multiplexer cell. */
#define ADC_NUM_MUX_INPUTS 12
#define ADC_NUM_MUX_SELECT_PINS 3

/* Conversion order reported from the OEM image: PC0..PC3, PA4..PA7, PC4, PC5,
 * PB0, PB1, i.e. ADC1 channels 10, 11, 12, 13, 4, 5, 6, 7, 14, 15, 8, 9. */
#define ADC_MUX_INPUT_CHANNELS                                                 \
    { 10, 11, 12, 13, 4, 5, 6, 7, 14, 15, 8, 9 }

/*
 * Bank enables, in the order the select code names them: code 1 -> PC13,
 * code 2 -> PC14, code 4 -> PB10. Active low, one hot (see analog.c).
 */
#define ADC_MUX_SELECT_PORTS { GPIOC, GPIOC, GPIOB }
#define ADC_MUX_SELECT_PINS { GPIO_Pin_13, GPIO_Pin_14, GPIO_Pin_10 }

/*
 * [select code][conversion slot] -> 1-based key number, 0 = no key.
 * Key number = bank * 12 + slot + 1, matching bsp/he36/sensor_map.c.
 * Codes 0, 3, 5, 6 and 7 are never used: they would enable no bank or more
 * than one, and this board has one-hot enables.
 */
#define ADC_MUX_INPUT_MATRIX                                                   \
    {                                                                          \
        { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },                                \
        { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 },                             \
        { 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24 },                    \
        { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },                                \
        { 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36 },                    \
        { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },                                \
        { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },                                \
        { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },                                \
    }

/* Settle time after switching banks, in microseconds: the OEM waits 16000
 * core cycles at 144 MHz (111 us). Must be validated on hardware. */
#define ADC_SAMPLE_DELAY 111

/* ---- flash and volatile configuration -------------------------------- */
/*
 * The libhmk flash API is read-only on this board. Keep its documented fast
 * window bounds for safe reads, but do not allocate a wear-levelling backing
 * store there: the SRAM implementation is linked for he36_hmk instead.
 */
#define FLASH_SIZE 0x1E000u
#define FLASH_NUM_SECTORS 30u
#define FLASH_SECTOR_SIZE 4096u
#define FLASH_EMPTY_VAL 0xFFFFFFFFu

/*
 * libhmk's configuration API requires this virtual cache to fit eeconfig_t.
 * WL_WRITE_LOG_SIZE remains defined because it is part of the library header's
 * compile-time contract; neither value reserves or addresses physical flash.
 */
#ifdef HE36_SEVEN_PROFILES
/* Wire offsets only. Only the active profile is materialized. */
#define WL_VIRTUAL_SIZE 8700u
#elif defined(HE36_RGB_EFFECTS)
#define WL_VIRTUAL_SIZE 6240u
#else
#define WL_VIRTUAL_SIZE 5012u
#endif
#define WL_WRITE_LOG_SIZE 8192u

/* ---- USB identity ---------------------------------------------------- */
/* The same identity the working he36_kbd image presents (D-043). */
#define USB_VENDOR_ID 0x1209
#define USB_PRODUCT_ID 0x0001
#define USB_MANUFACTURER_NAME "he36_reloaded"
#define USB_PRODUCT_NAME "HE36R-0001"

/* ---- analog model ---------------------------------------------------- */
/*
 * Measured on this board: the Hall output FALLS as the magnet approaches, while
 * libhmk computes distance as (reading - rest). Invert at the model boundary,
 * which is exactly what this macro exists for (D-044).
 */
#define MATRIX_INVERT_ADC_VALUES 1

/* ---- default configuration ------------------------------------------- */
/*
 * Rest and travel are measured values, not guesses (D-044): untouched keys read
 * 2776..2896 counts, a full press moves 1172..1349 counts (min 1172, median
 * 1244, max 1349).
 *
 * initial_rest_value is in the inverted scale used by the model:
 * 4095 - 2810 = 1285 for a typical key, rounded UP to 1400 because
 * matrix_recalibrate() may only lower a rest value, never raise it - a value
 * below the true rest would leave a dead zone. The rest value is re-measured
 * per key at every power-up, so this only has to be an upper bound.
 *
 * initial_bottom_out_threshold is the change that counts as bottom-out: 1150
 * counts sits just under the smallest measured travel (1172), so every key can
 * reach bottom-out.
 */
#define DEFAULT_CALIBRATION                                                    \
  {                                                                            \
    .initial_rest_value = 1400,                                                \
    .initial_bottom_out_threshold = 1150,                                      \
  }

/* 400 counts of travel out of 1150 is 255 * 400 / 1150 = 88.7 -> 89. The working
 * image actuates at 400 counts; this keeps the same feel in libhmk terms. */
#define DEFAULT_ACTUATION_POINT 89

/* Advanced-key timing default. The ADC scanner runs independently. */
#define DEFAULT_TICK_RATE 30

/* Layer 0 is the measured keymap; see the generated header. */
#include "he36_keymap.h"

#endif /* HE36_LIBHMK_CONFIG_H */
