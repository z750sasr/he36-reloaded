/*
 * HE36 Reloaded - ADC1 + DMA1 channel 1 scan driver.
 *
 * The board wires 12 Hall sensors to 12 ADC1 inputs. Exactly one sensor bank is
 * enabled at a time, so a scan is: enable one bank -> wait for the sensor
 * outputs to settle -> convert the 12 channels in the OEM order -> let DMA
 * write the half-words into a static buffer.
 *
 * Facts used here (see docs/SENSORS.md for the evidence trail):
 *   - ADC1 converts the sequence programmed by the caller, in order, and runs
 *     continuously once started (a stopped converter sequence is restarted
 *     unreliably on this part - measured, see adc.c);
 *   - DMA1 channel 1 is the ADC1 request channel (WCH SDK mapping);
 *   - CFGR0[15:14] selects the ADC divider on PCLK2.
 * Nothing in this file assumes a 3.3 V reference, a divider, or a linear
 * relationship between counts and travel.
 */
#ifndef HE36_ADC_H
#define HE36_ADC_H

#include <stdint.h>
#include "he36_adc_failure.h"

#define HE36_ADC_MAX_SEQUENCE 16u

#if defined(HE36_ADC_EARLY_BANK_SELECT) && \
    (!defined(HE36_ADC_DMA_IRQ_SCAN) || !defined(HE36_ADC_TIMER_TRIGGERED))
#error "Early bank selection requires timer-triggered DMA IRQ acquisition"
#endif

#ifdef HE36_ADC_TIMER_TRIGGERED
uint32_t he36_adc_trigger_hz(void);
#ifdef HE36_SCAN_DIAGNOSTICS
uint32_t he36_adc_timer_clock_hz(void);
uint32_t he36_adc_timer_armed_at(void);
#endif
#ifdef HE36_ADC_EARLY_BANK_SELECT
/* IRQ only. Finish validates TC and releases CH1 before the GPIO switch.
 * Copy consumes that frozen buffer once. Both return 1 or -1 on fault.
 * Rearm is forbidden until all twelve samples have been copied. */
int he36_adc_timer_finish(void);
int he36_adc_timer_copy_completed(uint16_t *destination);
#else
/* Collect a finite normal-mode DMA transaction. Returns 1 for complete or
 * -1 for fault. Only the foreground backend can return 0 for pending. */
int he36_adc_timer_collect(uint16_t *destination);
#endif
/* Arm one new 12-rank transaction after the prior transaction has completed. */
int he36_adc_timer_rearm(void);
int he36_adc_trigger_next(void);
#ifdef HE36_ADC_DMA_IRQ_SCAN
/* Enable IRQ27 before starting the first intentional trigger. */
int he36_adc_dma_irq_start(void);
void he36_adc_dma_irq_enable(void);
void he36_adc_dma_irq_disable(void);
void DMA1_Channel1_IRQHandler(void);
#endif
#else
static inline int he36_adc_trigger_next(void) { return 0; }
#endif

/* Persistent debugger-readable first-failure register snapshot. */
const he36_adc_failure_record_t *he36_adc_failure_get(void);
void he36_adc_failure_clear(void);
void he36_adc_failure_set_context(uint32_t current_bank, uint32_t completed_banks);
void he36_adc_failure_report(he36_adc_failure_reason_t reason);

/*
 * Initialise the ADC clock, the analog pins, the regular conversion sequence
 * and DMA channel 1, then run the self-calibration.
 *
 * channels - channel number for each rank, in conversion order
 * count    - number of ranks, 1..HE36_ADC_MAX_SEQUENCE
 * buffer   - destination for "count" half-words (must stay valid forever)
 *
 * Returns 0 on success, -1 on a rejected argument.
 */
int he36_adc_init(const uint8_t *channels, unsigned count, volatile uint16_t *buffer,
                  uint8_t sample_code, uint16_t settle_us);

/*
 * Start conversion acquisition. Continuous-DMA mode starts once and remains
 * running. The opt-in timer-triggered mode arms its first regular sequence here
 * and leaves each transaction armed until he36_adc_trigger_next() starts the
 * timer after bank selection. Returns 0 or -1.
 */
int he36_adc_start(void);

/*
 * Non-blocking pass bookkeeping: consumes the transfer-complete flag and
 * returns the number of completed passes since start. A caller compares the
 * value with its own copy to detect "a fresh pass has landed".
 */
uint32_t he36_adc_passes(void);
#ifdef HE36_SCAN_DIAGNOSTICS
/* DMA HT/TC flags consumed by the most recent he36_adc_passes() call. */
uint32_t he36_adc_last_boundary_flags(void);
#endif

#if defined(HE36_FAST_SCAN) && defined(HE36_FOUNDATION_APP)
#define HE36_ADC_SETTLED_SCAN 1
#endif

#ifdef HE36_FAST_SCAN
#define HE36_ADC_DMA_MARGIN_TICKS 12u

#if defined(HE36_ADC_SETTLED_SCAN) || defined(HE36_RGB_EFFECTS)
/* elapsed and settle use the sensor driver's timebase. rank_ticks is computed
 * at ADC initialization from the configured sample time and actual clocks. */
static inline int he36_adc_pass_settled(
    uint32_t elapsed,
    uint32_t settle,
    unsigned count,
    unsigned active_remaining,
    uint32_t rank_ticks)
{
    return elapsed >= settle +
        (2u * count - active_remaining + 1u) *
        rank_ticks + HE36_ADC_DMA_MARGIN_TICKS;
}

int he36_adc_copy_settled_pass(uint16_t *destination, uint32_t selected_at,
                               uint32_t settle);
#else
/* Legacy fast-scan helpers, retained for non-settled builds. */
int he36_adc_copy_last_pass(uint16_t *destination);
uint32_t he36_adc_pass_age_us(void);
#endif
#endif

/*
 * Wait for one more completed pass. Returns 0, or -1 on timeout. The scan loop
 * does not use this; it exists for diagnostics and blocking callers.
 */
int he36_adc_wait(uint32_t timeout_us);

/* Stop conversion and disable the DMA channel (diagnostics only). */
void he36_adc_stop(void);

/* 1 while free-running conversion is active. */
int he36_adc_running(void);

/* Error count, readable without pulling in the rest of the diagnostics. */
uint32_t he36_adc_errors_live(void);

/* ADC input clock in Hz, as programmed (diagnostics only). */
uint32_t he36_adc_clock_hz(void);

/* Number of aborted sequences since reset. */
uint32_t he36_adc_errors(void);

/* Calibration word read back after the self-calibration. */
uint16_t he36_adc_calibration(void);

/* GPIO port/pin of an ADC1 channel, or 0 when the channel is not bonded out. */
int he36_adc_channel_pin(uint8_t channel, char *port, uint8_t *pin);

#endif /* HE36_ADC_H */
