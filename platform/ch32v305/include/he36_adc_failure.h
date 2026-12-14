/*
 * HE36 Reloaded - first-failure diagnostics for the experimental ADC path.
 *
 * The record lives in a dedicated NOLOAD SRAM section, separate from the fixed
 * scan and mailbox ABIs. It is first-writer-wins across resets until explicitly
 * cleared, so a startup failure remains inspectable after watchdog recovery.
 */
#ifndef HE36_ADC_FAILURE_H
#define HE36_ADC_FAILURE_H

#include <stdint.h>

#define HE36_ADC_FAILURE_MAGIC 0x41444631u /* "ADF1" */

typedef enum {
    HE36_ADC_FAIL_NONE = 0,
    HE36_ADC_FAIL_CAL_RESET_TIMEOUT = 1,
    HE36_ADC_FAIL_CAL_TIMEOUT = 2,
    HE36_ADC_FAIL_ADC_CLOCK = 3,
    HE36_ADC_FAIL_TIMER_PLAN = 4,
    HE36_ADC_FAIL_DMA_ARM = 5,
    HE36_ADC_FAIL_PRETRIGGER_PROGRESS = 6,
    HE36_ADC_FAIL_UNEXPECTED_TRIGGER = 7,
    HE36_ADC_FAIL_DMA_FLAGS = 8,
    HE36_ADC_FAIL_DMA_TRANSFER = 9,
    HE36_ADC_FAIL_DMA_COUNT = 10,
    HE36_ADC_FAIL_DMA_DISABLED = 11,
    HE36_ADC_FAIL_TRANSACTION_STATE = 12,
    HE36_ADC_FAIL_TIMER_TIMEOUT = 13,
    HE36_ADC_FAIL_ADC_TIMEOUT = 14,
    HE36_ADC_FAIL_REARM_STATE = 15,
    HE36_ADC_FAIL_REARM_PERIPHERAL = 16,
    HE36_ADC_FAIL_TRIGGER_STATE = 17,
    HE36_ADC_FAIL_ADC_REINITIALIZE = 18,
    HE36_ADC_FAIL_ADC_CONFIGURATION = 19,
    HE36_ADC_FAIL_TIMER_CONFIGURATION = 20,
    HE36_ADC_FAIL_DMA_CONFIGURATION = 21,
    HE36_ADC_FAIL_SCANNER_STALL = 22,
    HE36_ADC_FAIL_ANALOG_START_TIMEOUT = 23,
    HE36_ADC_FAIL_IRQ_COMPLETION = 24,
    HE36_ADC_FAIL_IRQ_DELIVERY = 25,
} he36_adc_failure_reason_t;

typedef struct {
    uint32_t magic;
    uint32_t transaction_state;
    uint32_t timer_started;
    uint32_t dma_intfr;
    uint32_t dma_cfgr;
    uint32_t dma_cntr;
    uint32_t dma_maddr;
    uint32_t dma_paddr;
    uint32_t adc_statr;
    uint32_t adc_ctlr1;
    uint32_t adc_ctlr2;
    uint32_t adc_samptr1;
    uint32_t adc_samptr2;
    uint32_t adc_rsqr1;
    uint32_t adc_rsqr2;
    uint32_t adc_rsqr3;
    uint32_t tim4_ctlr1;
    uint32_t tim4_intfr;
    uint32_t tim4_cnt;
    uint32_t tim4_psc;
    uint32_t tim4_arr;
    uint32_t tim4_ccr4;
    uint32_t rcc_cfgr0;
    uint32_t requested_count;
    uint32_t sample_code;
    uint32_t settle_us;
    uint32_t trigger_hz;
    uint32_t current_bank;
    uint32_t completed_banks;
    uint32_t reason;
} he36_adc_failure_record_t;

_Static_assert(sizeof(he36_adc_failure_record_t) == 30u * sizeof(uint32_t),
               "ADC failure record layout changed");

/* Pure first-writer-wins helper; the caller explicitly clears old records. */
static inline int he36_adc_failure_capture(
    he36_adc_failure_record_t *record,
    const he36_adc_failure_record_t *snapshot,
    he36_adc_failure_reason_t reason)
{
    if (record == 0 || snapshot == 0 || record->magic == HE36_ADC_FAILURE_MAGIC) {
        return 0;
    }
    *record = *snapshot;
    record->reason = (uint32_t)reason;
    record->magic = HE36_ADC_FAILURE_MAGIC;
    return 1;
}

#endif /* HE36_ADC_FAILURE_H */
