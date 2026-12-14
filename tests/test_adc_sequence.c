#include <stdint.h>
#include <string.h>

#include "he36_adc_sequence.h"
#include "he36_regs.h"
#include "he36_sensor_map.h"
#include "test_framework.h"

static const uint8_t k_expected_channels[HE36_COLUMN_COUNT] = {
    10u, 11u, 12u, 13u, 4u, 5u, 6u, 7u, 14u, 15u, 8u, 9u,
};

static void test_he36_board_sequence(void)
{
    const uint8_t rotated[HE36_COLUMN_COUNT] = {
        6u, 7u, 14u, 15u, 8u, 9u, 10u, 11u, 12u, 13u, 4u, 5u,
    };
    he36_adc_sequence_regs_t regs;

    HE36_CHECK_EQ(he36_adc_sequence_pack(he36_scan_channels,
                                          HE36_COLUMN_COUNT, &regs), 0);
    HE36_CHECK_EQ(regs.rsqr1, 0x00B00000u); /* L=11 => 12 ranks */
    HE36_CHECK_EQ(regs.rsqr2, 0x1287B8E6u); /* ranks 7..12 */
    HE36_CHECK_EQ(regs.rsqr3, 0x0A46B16Au); /* ranks 1..6 */

    /* A six-rank displacement swaps the register groups and must not pass. */
    he36_adc_sequence_regs_t wrong;
    HE36_CHECK_EQ(he36_adc_sequence_pack(rotated, HE36_COLUMN_COUNT, &wrong), 0);
    HE36_CHECK_EQ(wrong.rsqr1, regs.rsqr1);
    HE36_CHECK_EQ(wrong.rsqr2, regs.rsqr3);
    HE36_CHECK_EQ(wrong.rsqr3, regs.rsqr2);
    HE36_CHECK(wrong.rsqr2 != regs.rsqr2);
    HE36_CHECK(wrong.rsqr3 != regs.rsqr3);

    /* Every bank's slot order is the same canonical 12-rank order. */
    for (unsigned bank = 0; bank < HE36_BANK_COUNT; ++bank) {
        const unsigned code = he36_bank_select_code[bank];
        for (unsigned slot = 0; slot < HE36_COLUMN_COUNT; ++slot) {
            HE36_CHECK_EQ(he36_mux_matrix[code][slot],
                          bank * HE36_COLUMN_COUNT + slot + 1u);
            HE36_CHECK_EQ(he36_scan_channels[slot],
                          k_expected_channels[slot]);
        }
    }
}

static void test_sequence_rejection_and_length(void)
{
    const uint8_t full_sequence[HE36_ADC_SEQUENCE_MAX_RANKS] = {
        0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u,
        8u, 9u, 10u, 11u, 12u, 13u, 14u, 15u,
    };
    const uint8_t invalid_channel[] = { 1u, 32u };
    he36_adc_sequence_regs_t regs;

    HE36_CHECK_EQ(he36_adc_sequence_pack(full_sequence,
                                          HE36_ADC_SEQUENCE_MAX_RANKS,
                                          &regs), 0);
    HE36_CHECK_EQ((regs.rsqr1 & HE36_ADC_SEQUENCE_LENGTH_MASK),
                  15u << HE36_ADC_SEQUENCE_LENGTH_SHIFT);
    HE36_CHECK_EQ((regs.rsqr1 >> 20u) & 0xFu, 15u);
    HE36_CHECK_EQ((regs.rsqr1 >> 15u) & 0x1Fu, 15u);
    HE36_CHECK_EQ((regs.rsqr2 >> 25u) & 0x1Fu, 11u);
    HE36_CHECK_EQ((regs.rsqr3 >> 25u) & 0x1Fu, 5u);

    regs.rsqr1 = 0x12345678u;
    regs.rsqr2 = 0x23456789u;
    regs.rsqr3 = 0x3456789Au;
    const he36_adc_sequence_regs_t unchanged = regs;
    HE36_CHECK(he36_adc_sequence_pack(invalid_channel, 2u, &regs) != 0);
    HE36_CHECK_EQ(memcmp(&regs, &unchanged, sizeof(regs)), 0);
    HE36_CHECK(he36_adc_sequence_pack(full_sequence, 0u, &regs) != 0);
    HE36_CHECK(he36_adc_sequence_pack(full_sequence,
                                      HE36_ADC_SEQUENCE_MAX_RANKS + 1u,
                                      &regs) != 0);
    HE36_CHECK(he36_adc_sequence_pack(0, 1u, &regs) != 0);
    HE36_CHECK(he36_adc_sequence_pack(full_sequence, 1u, 0) != 0);
}

static void test_adon_guard(void)
{
    HE36_CHECK(he36_adc_power_on_required(0u, HE36_ADC_CTLR2_ADON));
    HE36_CHECK(!he36_adc_power_on_required(HE36_ADC_CTLR2_ADON,
                                           HE36_ADC_CTLR2_ADON));
    HE36_CHECK(!he36_adc_power_on_required(HE36_ADC_CTLR2_ADON |
                                           HE36_ADC_CTLR2_DMA,
                                           HE36_ADC_CTLR2_ADON));
}

void test_adc_sequence(void)
{
    test_he36_board_sequence();
    test_sequence_rejection_and_length();
    test_adon_guard();
}
