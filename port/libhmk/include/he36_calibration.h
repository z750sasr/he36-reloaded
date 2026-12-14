#ifndef HE36_CALIBRATION_H
#define HE36_CALIBRATION_H

#include <stdbool.h>
#include <stdint.h>

#define HE36_CAL_KEYS 36u
#define HE36_CAL_ADC_MAX 4095u
#ifndef HE36_CAL_MIN_SPAN
#define HE36_CAL_MIN_SPAN 120u
#endif
#ifndef HE36_CAL_MAX_SPAN
#define HE36_CAL_MAX_SPAN 3500u
#endif
#define HE36_CAL_CURVE_ID 1u

enum {
    HE36_CAL_REST = 1u, HE36_CAL_BOTTOM = 2u, HE36_CAL_MANUAL = 4u,
    HE36_CAL_PROVISIONAL = 8u, HE36_CAL_WARN = 16u, HE36_CAL_FLAGS = 31u,
};

typedef struct {
    uint16_t rest, bottom, flags;
} he36_cal_record_t;

typedef struct {
    he36_cal_record_t keys[HE36_CAL_KEYS];
    bool automatic;
} he36_cal_snapshot_t;

typedef enum {
    HE36_CAL_IDLE, HE36_CAL_WAIT_REST, HE36_CAL_WAIT_PRESS,
    HE36_CAL_CANDIDATE, HE36_CAL_COMPLETE, HE36_CAL_TIMED_OUT, HE36_CAL_INVALID
} he36_cal_progress_t;

enum {
    HE36_CAL_COMMAND = 0xA5, HE36_CAL_VERSION = 1,
    HE36_CAL_CAPABILITIES = 0, HE36_CAL_STATUS, HE36_CAL_KEY, HE36_CAL_PAGE,
    HE36_CAL_START_ALL, HE36_CAL_START_KEY, HE36_CAL_CANCEL, HE36_CAL_APPLY,
    HE36_CAL_SET, HE36_CAL_LOCK, HE36_CAL_RESET, HE36_CAL_AUTOMATIC,
    HE36_CAL_SAVE, HE36_CAL_SAVE_STATUS
};

bool he36_cal_valid(he36_cal_record_t record);
uint32_t he36_cal_gain(uint16_t span);
uint16_t he36_cal_normalize(uint16_t adc, he36_cal_record_t record, uint32_t gain);
void he36_cal_init(uint16_t factory_rest, uint16_t factory_span,
                   const uint16_t legacy[HE36_CAL_KEYS], uint32_t mapping,
                   uint32_t tuning, uint32_t now);
bool he36_cal_bank(uint32_t generation);
void he36_cal_discontinue(void);
void he36_cal_pause_observations(void);
void he36_cal_tick(uint32_t now);
uint8_t he36_cal_distance(unsigned key, uint16_t filtered);
bool he36_cal_sample(unsigned key, uint16_t raw, uint16_t logical,
                     uint16_t filtered, bool active);
typedef struct {
    uint16_t rest;
    uint16_t bottom;
    uint8_t distance;
    bool armed;
} he36_cal_input_t;

he36_cal_input_t he36_cal_input(unsigned key, uint16_t raw, uint16_t logical,
                                uint16_t filtered, bool active);
he36_cal_record_t he36_cal_record(unsigned key);
bool he36_cal_guided(void);
he36_cal_progress_t he36_cal_progress(unsigned key);
bool he36_cal_start(unsigned key);
void he36_cal_cancel(void);
bool he36_cal_apply(void);
bool he36_cal_set_span(unsigned key, uint16_t span);
uint16_t he36_cal_legacy_span(unsigned key);
bool he36_cal_request_save(void);
bool he36_cal_page_ready(void);
void he36_cal_page_service(void);
void he36_cal_command(const uint8_t request[64], uint8_t response[64]);

#endif
