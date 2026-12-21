/*
 * HE36 Reloaded - pure validation for one finite ADC/DMA bank transaction.
 */
#ifndef HE36_ADC_TRANSACTION_H
#define HE36_ADC_TRANSACTION_H

#include <stdint.h>

typedef enum {
    HE36_ADC_TX_IDLE = 0,
    HE36_ADC_TX_ARMED = 1,
    HE36_ADC_TX_FIRED = 2,
    HE36_ADC_TX_DONE = 3,
    HE36_ADC_TX_FAULT = 4,
#ifdef HE36_ADC_EARLY_BANK_SELECT
    HE36_ADC_TX_COPY_PENDING = 5, /* DMA disabled, ISR owns completed samples */
#endif
} he36_adc_tx_state_t;

typedef enum {
    HE36_ADC_TX_INVALID = -1,
    HE36_ADC_TX_PENDING = 0,
    HE36_ADC_TX_COMPLETE = 1,
} he36_adc_tx_result_t;

typedef enum {
    HE36_ADC_TX_FAULT_NONE = 0,
    HE36_ADC_TX_FAULT_ARGUMENT = 1,
    HE36_ADC_TX_FAULT_STATE = 2,
    HE36_ADC_TX_FAULT_FLAGS = 3,
    HE36_ADC_TX_FAULT_PRETRIGGER_PROGRESS = 4,
    HE36_ADC_TX_FAULT_COUNT = 5,
    HE36_ADC_TX_FAULT_DMA_DISABLED = 6,
    HE36_ADC_TX_FAULT_COMPLETION = 7,
    HE36_ADC_TX_FAULT_HALF = 8,
} he36_adc_tx_fault_t;

/*
 * Validate one stable foreground snapshot of normal-mode DMA. A timer compare
 * must be observed before any DMA progress. TC with CNTR==0 is the authoritative
 * full-sequence completion; normal-mode channel EN behavior at TC is not assumed
 * because it is not established by host-side evidence. GIF/HT are accepted only
 * as consistent status.
 */
static inline he36_adc_tx_result_t he36_adc_tx_validate(
    he36_adc_tx_state_t *state,
    uint32_t flags,
    uint32_t gif_mask,
    uint32_t ht_mask,
    uint32_t tc_mask,
    uint32_t te_mask,
    uint32_t allowed_mask,
    uint32_t remaining,
    uint32_t expected_count,
    int dma_enabled,
    int compare_seen,
    he36_adc_tx_fault_t *fault)
{
    if (fault != 0) {
        *fault = HE36_ADC_TX_FAULT_NONE;
    }
    if (state == 0 || expected_count == 0u || remaining > expected_count) {
        if (fault != 0) *fault = HE36_ADC_TX_FAULT_ARGUMENT;
        if (state != 0) *state = HE36_ADC_TX_FAULT;
        return HE36_ADC_TX_INVALID;
    }
    if (*state != HE36_ADC_TX_ARMED && *state != HE36_ADC_TX_FIRED) {
        if (fault != 0) *fault = HE36_ADC_TX_FAULT_STATE;
        *state = HE36_ADC_TX_FAULT;
        return HE36_ADC_TX_INVALID;
    }

    if ((flags & ~allowed_mask) != 0u || (flags & te_mask) != 0u ||
        ((flags & gif_mask) != 0u &&
         (flags & (ht_mask | tc_mask | te_mask)) == 0u)) {
        if (fault != 0) *fault = HE36_ADC_TX_FAULT_FLAGS;
        *state = HE36_ADC_TX_FAULT;
        return HE36_ADC_TX_INVALID;
    }

    if (*state == HE36_ADC_TX_ARMED) {
        if (!compare_seen) {
            if (remaining != expected_count || flags != 0u || !dma_enabled) {
                if (fault != 0) {
                    *fault = !dma_enabled ? HE36_ADC_TX_FAULT_DMA_DISABLED :
                        HE36_ADC_TX_FAULT_PRETRIGGER_PROGRESS;
                }
                *state = HE36_ADC_TX_FAULT;
                return HE36_ADC_TX_INVALID;
            }
            return HE36_ADC_TX_PENDING;
        }
        *state = HE36_ADC_TX_FIRED;
    }

    if ((flags & tc_mask) != 0u) {
        if (remaining != 0u || (flags & (gif_mask | tc_mask)) !=
            (gif_mask | tc_mask)) {
            if (fault != 0) *fault = HE36_ADC_TX_FAULT_COMPLETION;
            *state = HE36_ADC_TX_FAULT;
            return HE36_ADC_TX_INVALID;
        }
        *state = HE36_ADC_TX_DONE;
        return HE36_ADC_TX_COMPLETE;
    }

    if ((flags & ht_mask) != 0u) {
        if ((flags & gif_mask) == 0u || remaining > expected_count / 2u) {
            if (fault != 0) *fault = HE36_ADC_TX_FAULT_HALF;
            *state = HE36_ADC_TX_FAULT;
            return HE36_ADC_TX_INVALID;
        }
    } else if ((flags & gif_mask) != 0u) {
        if (fault != 0) *fault = HE36_ADC_TX_FAULT_FLAGS;
        *state = HE36_ADC_TX_FAULT;
        return HE36_ADC_TX_INVALID;
    }

    if (remaining == 0u || !dma_enabled) {
        if (fault != 0) {
            *fault = remaining == 0u ? HE36_ADC_TX_FAULT_COUNT :
                HE36_ADC_TX_FAULT_DMA_DISABLED;
        }
        *state = HE36_ADC_TX_FAULT;
        return HE36_ADC_TX_INVALID;
    }
    return HE36_ADC_TX_PENDING;
}

#endif /* HE36_ADC_TRANSACTION_H */
