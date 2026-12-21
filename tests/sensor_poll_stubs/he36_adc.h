#ifndef HE36_TEST_ADC_H
#define HE36_TEST_ADC_H

#include <stdint.h>
#include "he36_adc_failure.h"

#define HE36_ADC_SETTLED_SCAN 1
#define HE36_ADC_MAX_SEQUENCE 16u
#define HE36_ADC_SMP_239_5 7u

void he36_adc_failure_set_context(uint32_t current_bank, uint32_t completed_banks);
void he36_adc_failure_report(he36_adc_failure_reason_t reason);
#ifdef HE36_ADC_TIMER_TRIGGERED
int he36_adc_trigger_next(void);
#ifdef HE36_ADC_EARLY_BANK_SELECT
int he36_adc_timer_finish(void);
int he36_adc_timer_copy_completed(uint16_t *destination);
#else
int he36_adc_timer_collect(uint16_t *destination);
#endif
int he36_adc_timer_rearm(void);
uint32_t he36_adc_timer_armed_at(void);
#ifdef HE36_ADC_DMA_IRQ_SCAN
int he36_adc_dma_irq_start(void);
void he36_adc_dma_irq_enable(void);
void he36_adc_dma_irq_disable(void);
#endif
#else
static inline int he36_adc_trigger_next(void) { return 0; }
#endif

int he36_adc_init(const uint8_t *channels, unsigned count,
                  volatile uint16_t *buffer, uint8_t sample_code,
                  uint16_t settle_us);
int he36_adc_start(void);
uint32_t he36_adc_passes(void);
uint32_t he36_adc_last_boundary_flags(void);
int he36_adc_copy_settled_pass(uint16_t *destination, uint32_t selected_at,
                               uint32_t settle);
void he36_adc_stop(void);
int he36_adc_running(void);
uint32_t he36_adc_errors_live(void);
uint32_t he36_adc_clock_hz(void);
uint32_t he36_adc_errors(void);
uint16_t he36_adc_calibration(void);
int he36_adc_channel_pin(uint8_t channel, char *port, uint8_t *pin);

#endif
