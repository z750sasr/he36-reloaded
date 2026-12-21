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
/* ADC sample-time code: 0=1.5, 1=7.5, 2=13.5, 3=28.5, 4=41.5,
 * 5=55.5, 6=71.5, 7=239.5 ADC clocks (CH32V30x RM / WCH SDK). */
#if defined(HE36_FOUNDATION_APP) && !defined(HE36_FAST_SCAN)
/* Conservative Foundation scanner: preserve the OEM sampling and bank settle. */
#define HE36_SENSOR_SETTLE_US 111u
#define HE36_SENSOR_ADC_SAMPLE_CODE 7u
#elif defined(HE36_FAST_SCAN) && defined(HE36_FOUNDATION_APP)
/* Experimental optimized default. 12 us is conservative relative to the
 * proposed 8 us, which remains unvalidated on this board. */
#define HE36_SENSOR_SETTLE_US 12u
#define HE36_SENSOR_ADC_SAMPLE_CODE 1u
#elif defined(HE36_FOUNDATION_APP)
#define HE36_SENSOR_SETTLE_US 12u
#define HE36_SENSOR_ADC_SAMPLE_CODE 2u
#elif defined(HE36_RGB_EFFECTS)
#define HE36_SENSOR_SETTLE_US 24u
#define HE36_SENSOR_ADC_SAMPLE_CODE 1u
#elif defined(HE36_FAST_SCAN)
#define HE36_SENSOR_SETTLE_US 24u
#define HE36_SENSOR_ADC_SAMPLE_CODE 3u
#else
#define HE36_SENSOR_SETTLE_US 111u
#define HE36_SENSOR_ADC_SAMPLE_CODE 7u
#endif

#define HE36_SENSOR_SETTLE_MIN_US 1u
#define HE36_SENSOR_SETTLE_MAX_US 500u
#define HE36_SENSOR_ADC_SAMPLE_CODE_MAX 7u

/* Pure startup guard, shared with host tests so invalid ADC tuning is caught
 * before the sensor driver configures pins or peripherals. */
static inline int he36_sensor_tuning_valid(uint8_t sample_code, uint16_t settle_us)
{
    return sample_code <= HE36_SENSOR_ADC_SAMPLE_CODE_MAX &&
           settle_us >= HE36_SENSOR_SETTLE_MIN_US &&
           settle_us <= HE36_SENSOR_SETTLE_MAX_US;
}

/* A snapshot race may be retried only if the ADC driver observed a new pass. */
static inline int he36_sensor_snapshot_retry_allowed(
    int copy_result, uint32_t observed_passes, uint32_t seen_passes)
{
    return copy_result == -1 && (observed_passes - seen_passes) != 0u;
}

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

#ifdef HE36_SCAN_DIAGNOSTICS
typedef struct {
    uint32_t polls;
    uint32_t dma_boundaries;
    uint32_t both_dma_flags;
    uint32_t rejected_unsettled;
    uint32_t rejected_snapshot;
    uint32_t accepted_banks;
    uint32_t bank_1_pass;
    uint32_t bank_2_pass;
    uint32_t bank_3_pass;
    uint32_t bank_4_plus_pass;
    uint32_t max_poll_gap_ticks;
    uint32_t max_bank_ticks;
} he36_scan_perf_t;

extern he36_scan_perf_t g_he36_scan_perf;
#endif

extern he36_scan_block_t g_he36_scan;

/*
 * Configure the bank enables and the ADC/DMA pair, start the conversion of the
 * first bank. Returns 0 on success, -1 when the ADC configuration was rejected.
 */
int he36_sensor_init(uint8_t adc_sample_code, uint16_t settle_us);

/*
 * Non-blocking. Returns 1 when a bank was published (the caller may then read
 * that bank's keys), 0 when no complete pass has landed yet, and -1 when the
 * scan is not running.
 */
int he36_sensor_poll(void);

#ifdef HE36_ADC_DMA_IRQ_SCAN
/* DMA interrupt owns bank selection and rearming while acquisition is live. */
void he36_sensor_dma_irq(void);
/* Called from the foreground around clock-changing settings journal work. */
void he36_sensor_pause(void);
void he36_sensor_resume(void);
#endif

/* Filtered value of one key; 0 when out of range or in RAW_ONLY builds. */
uint16_t he36_sensor_value(uint16_t key);

/*
 * Bank whose data the last successful he36_sensor_poll() published, 0..2, or
 * 0xFF before the first conversion has been read out.
 */
uint8_t he36_sensor_last_bank(void);
#ifdef HE36_PER_KEY_CALIBRATION
uint32_t he36_sensor_last_generation(void);
#endif

/* Capture filtered values as the rest reference; a RAW_ONLY build is a no-op. */
void he36_sensor_rezero(void);

/* 1 once a baseline has been captured; always 0 in RAW_ONLY builds. */
int he36_sensor_baseline_valid(void);

/* Diagnostic builds may bypass filtering/baseline work; active tuning reports
 * the effective settings after any application settling floor, before the guard. */
int he36_sensor_processing_available(void);
uint8_t he36_sensor_active_sample_code(void);
uint16_t he36_sensor_active_settle_us(void);

#endif /* HE36_SENSOR_H */
