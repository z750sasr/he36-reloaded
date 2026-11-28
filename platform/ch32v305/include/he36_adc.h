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

#define HE36_ADC_MAX_SEQUENCE 16u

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
int he36_adc_init(const uint8_t *channels, unsigned count, volatile uint16_t *buffer);

/*
 * Start free-running conversion (continuous mode, circular DMA). Called once,
 * after the first sensor bank has been selected and settled; the converter then
 * runs for the lifetime of the image and the buffer always holds the most
 * recently completed pass. Returns 0 or -1.
 */
int he36_adc_start(void);

/*
 * Non-blocking pass bookkeeping: consumes the transfer-complete flag and
 * returns the number of completed passes since start. A caller compares the
 * value with its own copy to detect "a fresh pass has landed".
 */
uint32_t he36_adc_passes(void);
#ifdef HE36_FAST_SCAN
#ifdef HE36_RGB_EFFECTS
/* 20 ADC clocks per rank, PCLK2 = HCLK / 2, ADC = PCLK2 / 6,
 * SysTick = HCLK / 8. Allow one in-flight rank and a DMA timing margin. */
#define HE36_ADC_RANK_TICKS 30u
#define HE36_ADC_DMA_MARGIN_TICKS 12u
static inline int he36_adc_pass_settled(uint32_t elapsed, uint32_t settle,
                                        unsigned count, unsigned active_remaining)
{
    return elapsed >= settle + (2u * count - active_remaining + 1u) *
        HE36_ADC_RANK_TICKS + HE36_ADC_DMA_MARGIN_TICKS;
}
int he36_adc_copy_settled_pass(uint16_t *destination, uint32_t selected_at, uint32_t settle);
#else
/* Copy an inactive DMA half. Returns zero if a boundary crossed the copy. */
int he36_adc_copy_last_pass(uint16_t *destination);
/* Conservative age of the last DMA boundary at the fast ADC rank time. */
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
