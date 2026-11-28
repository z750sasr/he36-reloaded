/*
 * HE36 Reloaded - ADC stall probe (diagnostic image, not a product image).
 *
 * The Hall scan converts a few of twelve channels and then stops: the converter
 * reports STRT=1 (a sequence is in progress), EOC stays low and DMA1 channel 1
 * is left with a partial CNTR. This image isolates the three candidates - the
 * converter, the sequence list, and the re-arm path - by running the same
 * twelve channels in ways that differ in exactly one thing at a time.
 *
 *   stage 1  single conversions, SCAN off, DMA off, one channel per SWSTART
 *   stage 2  one sequence of twelve channels, SCAN on, DMA off, RDATAR polled
 *   stage 3  one sequence of twelve channels, SCAN on, DMA on
 *   stage 4  four sequences repeated with a full converter re-arm (mode 0)
 *   stage 5  four sequences repeated, DMA channel re-armed only (mode 1)
 *   stage 6  four sequences repeated, full re-arm after waiting for STRT=0
 *
 * Results live in a fixed block at 0x20007E00 so one memory dump is the whole
 * experiment, and the mailbox says how far it got.
 */
#include <stdint.h>

#include "he36_board.h"
#include "he36_mailbox.h"
#include "he36_platform.h"
#include "he36_regs.h"
#include "he36_sensor_map.h"

#define PROBE_MAGIC 0x41505242u /* "APRB" */

#define PROBE_CHANNELS 12u
#define PROBE_REPEAT 4u

typedef struct {
    uint32_t magic;
    uint32_t stage;
    uint32_t single_timeouts;
    uint32_t single_ok;
    uint32_t seq12_result;
    uint32_t seq12_read;
    uint32_t dma12_result;
    uint32_t dma12_cnter;
    uint32_t rep_mask[3];    /* success bits per mode, 4 attempts each   */
    uint32_t rep_cnter[3];   /* CNTR seen at the first failure, per mode */
    uint32_t adc_statr;
    uint32_t adc_ctlr2;
    uint32_t dma_intfr;
    uint32_t dma_cfgr;
    uint16_t single[PROBE_CHANNELS];
    uint16_t seq12[PROBE_CHANNELS];
    uint16_t dma12[PROBE_CHANNELS];
    /* stage 7: continuous conversion with a circular DMA, never stopped */
    uint32_t cont_passes;
    uint32_t cont_err;
    uint32_t cont_statr;
    uint32_t cont_cnter;
    uint16_t cont_first[PROBE_CHANNELS];
    uint16_t cont_last[PROBE_CHANNELS];
} he36_probe_t;

static he36_probe_t g_probe __attribute__((section(".noinit.he36_scan"), aligned(4)));

static uint16_t s_dma[PROBE_CHANNELS];

static he36_gpio_regs_t *port_of(char port)
{
    switch (port) {
    case 'A': return HE36_GPIOA;
    case 'B': return HE36_GPIOB;
    case 'C': return HE36_GPIOC;
    default: return HE36_GPIOD;
    }
}

typedef struct {
    uint8_t channel;
    char port;
    uint8_t pin;
} adc_pin_t;

static const adc_pin_t s_pins[] = {
    { 4u, 'A', 4u },  { 5u, 'A', 5u },  { 6u, 'A', 6u },  { 7u, 'A', 7u },
    { 8u, 'B', 0u },  { 9u, 'B', 1u },  { 10u, 'C', 0u }, { 11u, 'C', 1u },
    { 12u, 'C', 2u }, { 13u, 'C', 3u }, { 14u, 'C', 4u }, { 15u, 'C', 5u },
};

static int pin_of(uint8_t channel, char *port, uint8_t *pin)
{
    for (unsigned i = 0; i < sizeof(s_pins) / sizeof(s_pins[0]); i++) {
        if (s_pins[i].channel == channel) {
            *port = s_pins[i].port;
            *pin = s_pins[i].pin;
            return 1;
        }
    }
    return 0;
}

static void adc_clock_and_pins(void)
{
    uint32_t cfgr0;

    HE36_RCC->APB2PCENR |= HE36_RCC_APB2_ADC1EN;
    HE36_RCC->AHBPCENR |= HE36_RCC_AHB_DMA1EN;

    cfgr0 = HE36_RCC->CFGR0;
    cfgr0 &= ~HE36_RCC_CFGR0_ADCPRE_MASK;
    cfgr0 |= HE36_RCC_CFGR0_ADCPRE_DIV8;
    HE36_RCC->CFGR0 = cfgr0;

    for (unsigned i = 0; i < PROBE_CHANNELS; i++) {
        char port;
        uint8_t pin;

        if (pin_of(he36_scan_channels[i], &port, &pin)) {
            he36_gpio_regs_t *g = port_of(port);

            he36_gpio_clock(g);
            he36_gpio_config(g, pin, HE36_GPIO_AIN);
        }
    }

    HE36_ADC1->CTLR1 = 0u;
    HE36_ADC1->CTLR2 = 0u;
    HE36_ADC1->SAMPTR1 = 0x00FFFFFFu;
    HE36_ADC1->SAMPTR2 = 0x3FFFFFFFu;
    HE36_ADC1->CTLR2 |= HE36_ADC_CTLR2_ADON;
    for (volatile unsigned i = 0; i < 64u; i++) {
    }
    HE36_ADC1->CTLR2 |= HE36_ADC_CTLR2_RSTCAL;
    for (uint32_t spins = 400000u;
         (HE36_ADC1->CTLR2 & HE36_ADC_CTLR2_RSTCAL) != 0u && spins != 0u; spins--) {
    }
    HE36_ADC1->CTLR2 |= HE36_ADC_CTLR2_CAL;
    for (uint32_t spins = 400000u;
         (HE36_ADC1->CTLR2 & HE36_ADC_CTLR2_CAL) != 0u && spins != 0u; spins--) {
    }
}

static void adc_set_rank(unsigned rank, uint8_t channel)
{
    volatile uint32_t *reg;
    unsigned shift;

    if (rank <= 6u) {
        reg = &HE36_ADC1->RSQR3;
        shift = 5u * (rank - 1u);
    } else if (rank <= 12u) {
        reg = &HE36_ADC1->RSQR2;
        shift = 5u * (rank - 7u);
    } else {
        reg = &HE36_ADC1->RSQR1;
        shift = 5u * (rank - 13u);
    }
    *reg = (*reg & ~(0x1Fu << shift)) | ((uint32_t)(channel & 0x1Fu) << shift);
}

static void adc_sequence(const uint8_t *channels, unsigned count)
{
    for (unsigned i = 0; i < count; i++) {
        adc_set_rank(i + 1u, channels[i]);
    }
    HE36_ADC1->RSQR1 = (count - 1u) << 20;
}

static uint32_t probe_spins(uint32_t us)
{
    return us * 24u + 2000u;
}

static void adc_off(void)
{
    HE36_ADC1->CTLR2 &= ~(HE36_ADC_CTLR2_SWSTART | HE36_ADC_CTLR2_ADON);
}
/* ---- stage 1: one channel at a time, no scan, no DMA ------------------ */

static void stage1(void)
{
    g_probe.stage = 1u;
    HE36_ADC1->CTLR1 &= ~HE36_ADC_CTLR1_SCAN;
    HE36_ADC1->CTLR2 &= ~HE36_ADC_CTLR2_DMA;

    for (unsigned i = 0; i < PROBE_CHANNELS; i++) {
        uint8_t ch = he36_scan_channels[i];
        uint32_t spins;

        HE36_ADC1->RSQR1 = 0u;
        adc_set_rank(1u, ch);
        (void)HE36_ADC1->RDATAR;
        HE36_ADC1->CTLR2 |= HE36_ADC_CTLR2_SWSTART;

        spins = probe_spins(2000u);
        while ((HE36_ADC1->STATR & HE36_ADC_STATR_EOC) == 0u) {
            if (spins-- == 0u) {
                break;
            }
        }
        if ((HE36_ADC1->STATR & HE36_ADC_STATR_EOC) != 0u) {
            g_probe.single[i] = (uint16_t)(HE36_ADC1->RDATAR & 0x0FFFu);
            g_probe.single_ok++;
        } else {
            g_probe.single_timeouts |= 1u << i;
        }
        HE36_ADC1->CTLR2 &= ~HE36_ADC_CTLR2_SWSTART;
    }
    adc_off();
}

/* ---- stage 2: one twelve-channel sequence, DMA off, RDATAR polled ----- */

static void stage2(void)
{
    g_probe.stage = 2u;
    HE36_ADC1->CTLR2 = 0u;
    HE36_ADC1->CTLR1 = HE36_ADC_CTLR1_SCAN;
    adc_sequence(he36_scan_channels, PROBE_CHANNELS);
    HE36_ADC1->CTLR2 = HE36_ADC_CTLR2_ADON;
    for (volatile unsigned i = 0; i < 64u; i++) {
    }

    (void)HE36_ADC1->RDATAR;
    HE36_ADC1->CTLR2 |= HE36_ADC_CTLR2_SWSTART;

    for (unsigned i = 0; i < PROBE_CHANNELS; i++) {
        uint32_t spins = probe_spins(2000u);

        while ((HE36_ADC1->STATR & HE36_ADC_STATR_EOC) == 0u) {
            if (spins-- == 0u) {
                break;
            }
        }
        if ((HE36_ADC1->STATR & HE36_ADC_STATR_EOC) == 0u) {
            g_probe.seq12_result = 1u;
            break;
        }
        g_probe.seq12[i] = (uint16_t)(HE36_ADC1->RDATAR & 0x0FFFu);
        g_probe.seq12_read++;
    }
    if (g_probe.seq12_result == 0u && g_probe.seq12_read != PROBE_CHANNELS) {
        g_probe.seq12_result = 2u;
    }
    adc_off();
}

/* ---- DMA sequences, one re-arm strategy per mode --------------------- */

/*
 * mode 0: the converter is shut down and fully re-armed before every sequence
 *         (clear ADON, rewrite the sequence, ADON, short settle).
 * mode 1: the converter stays enabled; only the DMA channel and SWSTART are
 *         re-armed.
 * mode 2: mode 0, but the start waits for the previous STRT flag to clear.
 */
static int dma_scan(unsigned mode, const uint8_t *channels, unsigned count,
                    uint16_t *out, uint32_t *cnter)
{
    he36_dma_channel_regs_t *ch = HE36_DMA1_CH1;

    if (mode != 1u) {
        HE36_ADC1->CTLR2 &= ~(HE36_ADC_CTLR2_SWSTART | HE36_ADC_CTLR2_ADON);
        HE36_ADC1->CTLR1 = HE36_ADC_CTLR1_SCAN;
        adc_sequence(channels, count);
        HE36_ADC1->CTLR2 = HE36_ADC_CTLR2_ADON | HE36_ADC_CTLR2_DMA;
        for (volatile unsigned i = 0; i < 64u; i++) {
        }
        if (mode == 2u) {
            for (uint32_t spins = probe_spins(500u);
                 (HE36_ADC1->STATR & HE36_ADC_STATR_STRT) != 0u && spins != 0u;
                 spins--) {
            }
        }
    }

    ch->CFGR = 0u;
    HE36_DMA1->INTFCR = 0x0Fu;
    ch->PADDR = (uint32_t)&HE36_ADC1->RDATAR;
    ch->MADDR = (uint32_t)out;
    ch->CNTR = count;
    ch->CFGR = HE36_DMA_CFGR_MINC | HE36_DMA_CFGR_PSIZE_HW |
               HE36_DMA_CFGR_MSIZE_HW | HE36_DMA_CFGR_PL_HIGH | HE36_DMA_CFGR_EN;

    HE36_ADC1->CTLR2 |= HE36_ADC_CTLR2_SWSTART;

    for (uint32_t spins = probe_spins(5000u);
         (HE36_DMA1->INTFR & HE36_DMA_INTFR_TC1) == 0u; spins--) {
        if (spins == 0u) {
            *cnter = ch->CNTR;
            ch->CFGR &= ~HE36_DMA_CFGR_EN;
            adc_off();
            return 1;
        }
    }
    HE36_DMA1->INTFCR = HE36_DMA_INTFCR_CTC1 | HE36_DMA_INTFCR_CGIF1;
    ch->CFGR &= ~HE36_DMA_CFGR_EN;
    adc_off();
    *cnter = 0u;
    return 0;
}

static void stage_repeat(unsigned mode)
{
    g_probe.rep_mask[mode] = 0u;
    g_probe.rep_cnter[mode] = 0xFFFFFFFFu;

    for (unsigned i = 0; i < PROBE_REPEAT; i++) {
        uint32_t cnter = 0xFFFFFFFFu;

        if (dma_scan(mode, he36_scan_channels, PROBE_CHANNELS, s_dma, &cnter) == 0) {
            g_probe.rep_mask[mode] |= 1u << i;
        } else if (g_probe.rep_cnter[mode] == 0xFFFFFFFFu) {
            g_probe.rep_cnter[mode] = cnter;
        }
    }
}

/* ---- stage 7: free-running conversion, circular DMA ------------------- */

/*
 * The production shape the OEM image implies: the converter is started once
 * and never stopped, the DMA wraps, and the firmware simply reads the most
 * recent pass. If starting a stopped converter is what is unreliable, this
 * path never performs the failing operation at all.
 */
static void stage_cont(void)
{
    he36_dma_channel_regs_t *ch = HE36_DMA1_CH1;
    unsigned passes = 0u;

    HE36_ADC1->CTLR2 = 0u;
    HE36_ADC1->CTLR1 = HE36_ADC_CTLR1_SCAN;
    adc_sequence(he36_scan_channels, PROBE_CHANNELS);
    HE36_ADC1->CTLR2 = HE36_ADC_CTLR2_ADON | HE36_ADC_CTLR2_DMA | HE36_ADC_CTLR2_CONT;
    for (volatile unsigned i = 0; i < 64u; i++) {
    }

    ch->CFGR = 0u;
    HE36_DMA1->INTFCR = 0x0Fu;
    ch->PADDR = (uint32_t)&HE36_ADC1->RDATAR;
    ch->MADDR = (uint32_t)s_dma;
    ch->CNTR = PROBE_CHANNELS;
    ch->CFGR = HE36_DMA_CFGR_MINC | HE36_DMA_CFGR_CIRC | HE36_DMA_CFGR_PSIZE_HW |
               HE36_DMA_CFGR_MSIZE_HW | HE36_DMA_CFGR_PL_HIGH | HE36_DMA_CFGR_EN;
    HE36_ADC1->CTLR2 |= HE36_ADC_CTLR2_SWSTART;

    for (; passes < 10u; passes++) {
        uint32_t spins = probe_spins(5000u);

        while ((HE36_DMA1->INTFR & HE36_DMA_INTFR_TC1) == 0u) {
            if (spins-- == 0u) {
                break;
            }
        }
        if ((HE36_DMA1->INTFR & HE36_DMA_INTFR_TC1) == 0u) {
            g_probe.cont_err = 1u;
            break;
        }
        HE36_DMA1->INTFCR = HE36_DMA_INTFCR_CTC1 | HE36_DMA_INTFCR_CGIF1;
        if (passes == 0u) {
            for (unsigned i = 0; i < PROBE_CHANNELS; i++) {
                g_probe.cont_first[i] = s_dma[i];
            }
        }
    }
    g_probe.cont_passes = passes;
    for (unsigned i = 0; i < PROBE_CHANNELS; i++) {
        g_probe.cont_last[i] = s_dma[i];
    }
    g_probe.cont_statr = HE36_ADC1->STATR;
    g_probe.cont_cnter = ch->CNTR;

    ch->CFGR &= ~HE36_DMA_CFGR_EN;
    HE36_ADC1->CTLR2 &= ~(HE36_ADC_CTLR2_SWSTART | HE36_ADC_CTLR2_ADON);
}

int main(void)
{
    he36_mailbox_init();
    he36_tick_init();
    board_init();

    g_probe.magic = PROBE_MAGIC;
    g_probe.stage = 0u;
    g_probe.single_timeouts = 0u;
    g_probe.single_ok = 0u;
    g_probe.seq12_result = 0u;
    g_probe.seq12_read = 0u;
    g_probe.dma12_result = 0xFFFFFFFFu;
    g_probe.dma12_cnter = 0xFFFFFFFFu;

    adc_clock_and_pins();
    stage1();
    stage2();
    he36_mailbox_update();

    g_probe.stage = 3u;
    HE36_ADC1->CTLR1 = HE36_ADC_CTLR1_SCAN;
    adc_sequence(he36_scan_channels, PROBE_CHANNELS);
    g_probe.dma12_result = (dma_scan(2u, he36_scan_channels, PROBE_CHANNELS, s_dma,
                                   &g_probe.dma12_cnter) == 0) ? 0u : 1u;
    for (unsigned i = 0; i < PROBE_CHANNELS; i++) {
        g_probe.dma12[i] = s_dma[i];
    }
    he36_mailbox_update();

    g_probe.stage = 4u;
    stage_repeat(0u);
    he36_mailbox_update();

    g_probe.stage = 5u;
    adc_clock_and_pins();
    stage_repeat(1u);
    he36_mailbox_update();

    g_probe.stage = 6u;
    adc_clock_and_pins();
    stage_repeat(2u);

    g_probe.adc_statr = HE36_ADC1->STATR;
    g_probe.adc_ctlr2 = HE36_ADC1->CTLR2;
    g_probe.dma_intfr = HE36_DMA1->INTFR;
    g_probe.dma_cfgr = HE36_DMA1_CH1->CFGR;
    he36_mailbox_update();

    g_probe.stage = 7u;
    adc_clock_and_pins();
    stage_cont();
    g_probe.stage = 0xFFu;
    he36_mailbox_update();

    for (;;) {
        he36_mailbox_update();
        he36_delay_ms(200u);
    }
}