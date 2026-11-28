/*
 * HE36 Reloaded - Hall sensor bank scanning.
 *
 * The ADC free-runs (continuous conversion, circular DMA), so he36_sensor_poll()
 * never starts a conversion and never blocks: it consumes completed DMA passes
 * as they land. A bank change costs one discarded pass (the buffer still holds
 * samples from the previous bank for part of it) plus one published pass, i.e.
 * two passes of ~168 us per bank, so all 36 keys refresh every ~1 ms.
 *
 * Why free-running: on this part a stopped converter sequence is restarted
 * unreliably - measured, roughly every other SWSTART is ignored and the bank
 * never converts. See platform/ch32v305/adc.c for the evidence.
 *
 * The scan block is placed at a fixed address that does not depend on the
 * linker layout, so a debugger can read all 36 keys with one memory dump and no
 * running firmware cooperation.
 */
#ifndef HE36_SENSOR_H
#define HE36_SENSOR_H

#include <stdint.h>

#include "he36_sensor_map.h"

/*
 * Bank settle time: 16000 core cycles at 144 MHz (111 us), the wait the OEM
 * image uses after switching banks. The settling requirement of this board's
 * analog path has not been measured yet, so treat 111 us as the OEM's value
 * rather than a verified minimum.
 */
#if defined(HE36_FOUNDATION_APP)
#define HE36_SENSOR_SETTLE_US 12u
#elif defined(HE36_FAST_SCAN)
#define HE36_SENSOR_SETTLE_US 24u
#else
#define HE36_SENSOR_SETTLE_US 111u
#endif

/* A 12-channel sequence takes ~168 us at 18 MHz ADC clock; 2 ms is generous. */
#define HE36_SENSOR_ADC_TIMEOUT_US 2000u

/* No completed pass for this long means the free-running scan has died. */
#define HE36_SENSOR_STALL_US 10000u

/*
 * A key whose live value is within this many counts of its reference is
 * considered at rest, and its reference is then tracked towards the live value.
 * Must stay below the press threshold so a held key is never tracked away.
 */
#define HE36_SENSOR_TRACK_BAND 48u

#define HE36_SCAN_ADDR 0x20007E00u
#define HE36_SCAN_MAGIC 0x48333653u /* "H36S" */

/*
 * Bring-up progress markers in he36_scan_block_t.stage. A board that hangs
 * before it can log anything still leaves the last completed step behind, so
 * one memory dump says where to look.
 */
#define HE36_STAGE_IDLE 0u       /* nothing started */
#define HE36_STAGE_INIT 1u       /* he36_sensor_init() entered */
#define HE36_STAGE_BANKS 2u      /* bank enables configured as outputs */
#define HE36_STAGE_ADC 3u        /* ADC/DMA configured, first bank armed */
#define HE36_STAGE_CONVERTING 4u /* waiting for the first conversion */
#define HE36_STAGE_SCANNING 5u   /* at least one bank published */
#define HE36_STAGE_ADC_FAILED 0xEEu

typedef struct {
    uint32_t magic;    /* HE36_SCAN_MAGIC once initialised */
    uint32_t seq;      /* completed full scans (all three banks) */
    uint32_t banks;    /* completed single-bank conversions */
    uint32_t errors;   /* sequences that timed out and were restarted */
    uint32_t stage;    /* HE36_STAGE_*: how far bring-up got */
    uint16_t raw[HE36_KEY_COUNT];      /* last DMA value, index = bank*12 + slot */
    uint16_t filtered[HE36_KEY_COUNT]; /* 1/8 IIR of raw */
    uint16_t baseline[HE36_KEY_COUNT]; /* rest value captured at power-on */
} he36_scan_block_t;

extern he36_scan_block_t g_he36_scan;

/*
 * Configure the bank enables and the ADC/DMA pair, start the conversion of the
 * first bank. Returns 0 on success, -1 when the ADC configuration was rejected.
 */
int he36_sensor_init(void);

/*
 * Non-blocking. Returns 1 when a bank was published (the caller may then read
 * that bank's keys), 0 when no complete pass has landed yet, and -1 when the
 * scan is not running.
 */
int he36_sensor_poll(void);

/* Filtered value of one key; 0 when the key index is out of range. */
uint16_t he36_sensor_value(uint16_t key);

/*
 * Bank whose data the last successful he36_sensor_poll() published, 0..2, or
 * 0xFF before the first conversion has been read out.
 */
uint8_t he36_sensor_last_bank(void);

/* Capture the current filtered values as the rest reference. */
void he36_sensor_rezero(void);

/* 1 once a baseline has been captured. */
int he36_sensor_baseline_valid(void);

#endif /* HE36_SENSOR_H */
