/*
 * HE36 Reloaded - board description and pin policy.
 */
#include "he36_board.h"
#include "he36_platform.h"

/*
 * Hall sensor array (36 keys). Verified on this board: the OEM image programs a
 * 12-channel ADC1 scan in one fixed order through three one-hot, active-low bank
 * enables, and that order/channel assignment is confirmed by the operator for
 * the HE36 PCB (docs/SENSORS.md). "slot" is the position in that conversion
 * order; key index = bank * 12 + slot (bsp/he36/sensor_map.c).
 */
const he36_pin_desc_t he36_pins[] = {
    { "HALL_ADC0",  'A', 4u,  "hall slot 4 (ADC1_IN4)",   HE36_EVIDENCE_VERIFIED },
    { "HALL_ADC1",  'A', 5u,  "hall slot 5 (ADC1_IN5)",   HE36_EVIDENCE_VERIFIED },
    { "HALL_ADC2",  'A', 6u,  "hall slot 6 (ADC1_IN6)",   HE36_EVIDENCE_VERIFIED },
    { "HALL_ADC3",  'A', 7u,  "hall slot 7 (ADC1_IN7)",   HE36_EVIDENCE_VERIFIED },
    { "HALL_ADC4",  'B', 0u,  "hall slot 10 (ADC1_IN8)",  HE36_EVIDENCE_VERIFIED },
    { "HALL_ADC5",  'B', 1u,  "hall slot 11 (ADC1_IN9)",  HE36_EVIDENCE_VERIFIED },
    { "HALL_ADC6",  'C', 0u,  "hall slot 0 (ADC1_IN10)",  HE36_EVIDENCE_VERIFIED },
    { "HALL_ADC7",  'C', 1u,  "hall slot 1 (ADC1_IN11)",  HE36_EVIDENCE_VERIFIED },
    { "HALL_ADC8",  'C', 2u,  "hall slot 2 (ADC1_IN12)",  HE36_EVIDENCE_VERIFIED },
    { "HALL_ADC9",  'C', 3u,  "hall slot 3 (ADC1_IN13)",  HE36_EVIDENCE_VERIFIED },
    { "HALL_ADC10", 'C', 4u,  "hall slot 8 (ADC1_IN14)",  HE36_EVIDENCE_VERIFIED },
    { "HALL_ADC11", 'C', 5u,  "hall slot 9 (ADC1_IN15)",  HE36_EVIDENCE_VERIFIED },

    { "BANK0_EN",   'C', 13u, "hall bank 0 enable, active low", HE36_EVIDENCE_VERIFIED },
    { "BANK1_EN",   'C', 14u, "hall bank 1 enable, active low", HE36_EVIDENCE_VERIFIED },
    { "BANK2_EN",   'B', 10u, "hall bank 2 enable, active low", HE36_EVIDENCE_VERIFIED },

    { "KEY_SDATA",  'B', 15u, "key matrix shift-register data (SPI2 MOSI)", HE36_EVIDENCE_PROBABLE },
    { "BAR_SDATA",  'B', 5u,  "RGB bar data (software GPIO; SPI1 route probable)", HE36_EVIDENCE_PROBABLE },

    { "USB_FS_DM",  'A', 11u, "USB1 DM (full speed PHY)", HE36_EVIDENCE_PROBABLE },
    { "USB_FS_DP",  'A', 12u, "USB1 DP (full speed PHY)", HE36_EVIDENCE_PROBABLE },
    { "USB_HS_DM",  'B', 6u,  "USB2 DM (high speed PHY)", HE36_EVIDENCE_PROBABLE },
    { "USB_HS_DP",  'B', 7u,  "USB2 DP (high speed PHY)", HE36_EVIDENCE_PROBABLE },

    { "DIAG_TX",    'A', 9u,  "USART1 TX, optional console", HE36_EVIDENCE_PROBABLE },
    { "DIAG_RX",    'A', 10u, "USART1 RX, optional console", HE36_EVIDENCE_PROBABLE },

    { "SWDIO",      'A', 13u, "debug data (WCH 2-wire)", HE36_EVIDENCE_PROBABLE },
    { "SWCLK",      'A', 14u, "debug clock (WCH 2-wire)", HE36_EVIDENCE_PROBABLE },
};

const unsigned he36_pin_count = sizeof(he36_pins) / sizeof(he36_pins[0]);

const he36_board_desc_t he36_board = {
    he36_pins,
    sizeof(he36_pins) / sizeof(he36_pins[0]),
    36u,  /* keys   (wiring.json) */
    12u,  /* ADC channels       */
    3u,   /* banks              */
    5u    /* RGB bar LEDs       */
};

const he36_pin_desc_t *he36_board_find(char port, uint8_t pin)
{
    for (unsigned i = 0; i < he36_pin_count; i++) {
        if (he36_pins[i].port == port && he36_pins[i].pin == pin) {
            return &he36_pins[i];
        }
    }
    return 0;
}

void board_init(void)
{
    /*
     * Only the diagnostic path. The sensor banks are configured and driven by
     * bsp/he36/sensor.c, which owns them; the LED and USB nets stay at their
     * reset state (input floating) until their phases confirm the pinout.
     */
    he36_diag_init();
}
