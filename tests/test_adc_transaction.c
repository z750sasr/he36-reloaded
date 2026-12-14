#include "test_framework.h"
#include "he36_adc_transaction.h"
#include "he36_adc_failure.h"
#include "he36_regs.h"

#define TX_ALLOWED (HE36_DMA_INTFR_GIF1 | HE36_DMA_INTFR_HT1 | \
                    HE36_DMA_INTFR_TC1 | HE36_DMA_INTFR_TE1)

static he36_adc_tx_result_t validate(he36_adc_tx_state_t *state,
                                     uint32_t flags, uint32_t remaining,
                                     int dma_enabled, int compare_seen,
                                     he36_adc_tx_fault_t *fault)
{
    return he36_adc_tx_validate(state, flags,
        HE36_DMA_INTFR_GIF1, HE36_DMA_INTFR_HT1,
        HE36_DMA_INTFR_TC1, HE36_DMA_INTFR_TE1,
        TX_ALLOWED, remaining, 12u, dma_enabled, compare_seen, fault);
}

void test_adc_transaction(void)
{
    he36_adc_tx_state_t state;
    he36_adc_tx_fault_t fault;

    state = HE36_ADC_TX_ARMED;
    HE36_CHECK_EQ(HE36_ADC_TX_PENDING, validate(&state, 0u, 12u, 1, 0, &fault));
    HE36_CHECK_EQ(HE36_ADC_TX_ARMED, state);
    HE36_CHECK_EQ(HE36_ADC_TX_FAULT_NONE, fault);

    /* Foreground may first poll after a trigger has already advanced DMA. */
    state = HE36_ADC_TX_ARMED;
    HE36_CHECK_EQ(HE36_ADC_TX_INVALID, validate(&state, 0u, 11u, 1, 0, &fault));
    HE36_CHECK_EQ(HE36_ADC_TX_FAULT_PRETRIGGER_PROGRESS, fault);
    HE36_CHECK_EQ(HE36_ADC_TX_FAULT, state);

    state = HE36_ADC_TX_ARMED;
    HE36_CHECK_EQ(HE36_ADC_TX_INVALID, validate(&state, 0u, 12u, 0, 0, &fault));
    HE36_CHECK_EQ(HE36_ADC_TX_FAULT_DMA_DISABLED, fault);

    state = HE36_ADC_TX_ARMED;
    HE36_CHECK_EQ(HE36_ADC_TX_PENDING, validate(&state, 0u, 12u, 1, 1, &fault));
    HE36_CHECK_EQ(HE36_ADC_TX_FIRED, state);
    HE36_CHECK_EQ(HE36_ADC_TX_FAULT_NONE, fault);

    /* Delayed foreground observation after the trigger remains valid. */
    state = HE36_ADC_TX_ARMED;
    HE36_CHECK_EQ(HE36_ADC_TX_PENDING, validate(&state, 0u, 9u, 1, 1, &fault));
    HE36_CHECK_EQ(HE36_ADC_TX_FIRED, state);

    state = HE36_ADC_TX_FIRED;
    HE36_CHECK_EQ(HE36_ADC_TX_PENDING, validate(&state, 0u, 7u, 1, 0, &fault));
    state = HE36_ADC_TX_FIRED;
    HE36_CHECK_EQ(HE36_ADC_TX_PENDING,
        validate(&state, HE36_DMA_INTFR_GIF1 | HE36_DMA_INTFR_HT1,
                 6u, 1, 0, &fault));

    state = HE36_ADC_TX_FIRED;
    HE36_CHECK_EQ(HE36_ADC_TX_COMPLETE,
        validate(&state, HE36_DMA_INTFR_GIF1 | HE36_DMA_INTFR_HT1 |
                         HE36_DMA_INTFR_TC1, 0u, 0, 0, &fault));
    HE36_CHECK_EQ(HE36_ADC_TX_DONE, state);

    state = HE36_ADC_TX_FIRED;
    HE36_CHECK_EQ(HE36_ADC_TX_INVALID,
        validate(&state, HE36_DMA_INTFR_GIF1 | HE36_DMA_INTFR_HT1 |
                         HE36_DMA_INTFR_TC1, 1u, 0, 0, &fault));
    HE36_CHECK_EQ(HE36_ADC_TX_FAULT_COMPLETION, fault);

    state = HE36_ADC_TX_ARMED;
    HE36_CHECK_EQ(HE36_ADC_TX_INVALID,
        validate(&state, HE36_DMA_INTFR_GIF1 | HE36_DMA_INTFR_HT1,
                 6u, 1, 0, &fault));
    HE36_CHECK_EQ(HE36_ADC_TX_FAULT_PRETRIGGER_PROGRESS, fault);

    state = HE36_ADC_TX_FIRED;
    HE36_CHECK_EQ(HE36_ADC_TX_INVALID,
        validate(&state, HE36_DMA_INTFR_GIF1 | HE36_DMA_INTFR_TE1,
                 4u, 1, 0, &fault));
    HE36_CHECK_EQ(HE36_ADC_TX_FAULT_FLAGS, fault);

    state = HE36_ADC_TX_FIRED;
    HE36_CHECK_EQ(HE36_ADC_TX_INVALID,
        validate(&state, HE36_DMA_INTFR_TC1, 0u, 0, 1, &fault));
    HE36_CHECK_EQ(HE36_ADC_TX_FAULT_COMPLETION, fault);

    state = HE36_ADC_TX_FIRED;
    HE36_CHECK_EQ(HE36_ADC_TX_INVALID, validate(&state, 0u, 0u, 1, 0, &fault));
    HE36_CHECK_EQ(HE36_ADC_TX_FAULT_COUNT, fault);

    state = HE36_ADC_TX_ARMED;
    HE36_CHECK_EQ(HE36_ADC_TX_INVALID,
        validate(&state, 1u << 8, 12u, 1, 0, &fault));
    HE36_CHECK_EQ(HE36_ADC_TX_FAULT_FLAGS, fault);

    state = HE36_ADC_TX_DONE;
    HE36_CHECK_EQ(HE36_ADC_TX_INVALID,
        validate(&state, 0u, 12u, 1, 1, &fault));
    HE36_CHECK_EQ(HE36_ADC_TX_FAULT_STATE, fault);

    state = HE36_ADC_TX_ARMED;
    HE36_CHECK_EQ(HE36_ADC_TX_INVALID,
        he36_adc_tx_validate(0, 0u, HE36_DMA_INTFR_GIF1,
            HE36_DMA_INTFR_HT1, HE36_DMA_INTFR_TC1, HE36_DMA_INTFR_TE1,
            TX_ALLOWED, 12u, 12u, 1, 0, &fault));
    HE36_CHECK_EQ(HE36_ADC_TX_FAULT_ARGUMENT, fault);

    he36_adc_failure_record_t record = {0};
    he36_adc_failure_record_t first = {0};
    he36_adc_failure_record_t later = {0};
    first.dma_cntr = 7u;
    later.dma_cntr = 3u;
    HE36_CHECK_EQ(1, he36_adc_failure_capture(
        &record, &first, HE36_ADC_FAIL_PRETRIGGER_PROGRESS));
    HE36_CHECK_EQ(HE36_ADC_FAILURE_MAGIC, record.magic);
    HE36_CHECK_EQ(HE36_ADC_FAIL_PRETRIGGER_PROGRESS, record.reason);
    HE36_CHECK_EQ(7u, record.dma_cntr);
    HE36_CHECK_EQ(0, he36_adc_failure_capture(
        &record, &later, HE36_ADC_FAIL_DMA_TRANSFER));
    HE36_CHECK_EQ(7u, record.dma_cntr);
    HE36_CHECK_EQ(HE36_ADC_FAIL_PRETRIGGER_PROGRESS, record.reason);
}
