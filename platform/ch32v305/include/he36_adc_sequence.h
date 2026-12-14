/*
 * HE36 Reloaded - pure ADC regular-sequence register construction.
 *
 * Keeping rank packing independent of MMIO lets host tests verify the exact
 * RSQR1/2/3 values used by the driver and catch rank-group rotations.
 */
#ifndef HE36_ADC_SEQUENCE_H
#define HE36_ADC_SEQUENCE_H

#include <stdint.h>

#define HE36_ADC_SEQUENCE_MAX_RANKS 16u
#define HE36_ADC_SEQUENCE_RANK_MASK 0x1Fu
#define HE36_ADC_SEQUENCE_LENGTH_SHIFT 20u
#define HE36_ADC_SEQUENCE_LENGTH_MASK (0xFu << HE36_ADC_SEQUENCE_LENGTH_SHIFT)

typedef struct {
    uint32_t rsqr1;
    uint32_t rsqr2;
    uint32_t rsqr3;
} he36_adc_sequence_regs_t;

/* Return nonzero only when ADON must transition from 0 to 1. */
static inline int he36_adc_power_on_required(uint32_t ctlr2,
                                             uint32_t adon_mask)
{
    return (ctlr2 & adon_mask) == 0u;
}

/*
 * Pack channels in conversion order into CH32V30x sequence registers:
 * SQ1..6 -> RSQR3, SQ7..12 -> RSQR2, SQ13..16 -> RSQR1.
 * On invalid input, return -1 without modifying *out.
 */
static inline int he36_adc_sequence_pack(const uint8_t *channels,
                                         unsigned count,
                                         he36_adc_sequence_regs_t *out)
{
    if (channels == 0 || out == 0 || count == 0u ||
        count > HE36_ADC_SEQUENCE_MAX_RANKS) {
        return -1;
    }

    he36_adc_sequence_regs_t packed = {0u, 0u, 0u};
    packed.rsqr1 = ((uint32_t)(count - 1u) <<
                    HE36_ADC_SEQUENCE_LENGTH_SHIFT) &
                   HE36_ADC_SEQUENCE_LENGTH_MASK;
    for (unsigned rank = 0; rank < count; ++rank) {
        const uint8_t channel = channels[rank];
        if (channel > HE36_ADC_SEQUENCE_RANK_MASK) {
            return -1;
        }
        const unsigned within_group = rank % 6u;
        const unsigned shift = 5u * within_group;
        if (rank < 6u) {
            packed.rsqr3 |= (uint32_t)channel << shift;
        } else if (rank < 12u) {
            packed.rsqr2 |= (uint32_t)channel << shift;
        } else {
            packed.rsqr1 |= (uint32_t)channel << shift;
        }
    }

    *out = packed;
    return 0;
}

#endif /* HE36_ADC_SEQUENCE_H */
