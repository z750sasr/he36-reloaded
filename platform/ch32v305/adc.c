/*
 * HE36 Reloaded - ADC1 + DMA1 scan driver (CH32V305).
 */
#include "he36_adc.h"
#include "he36_adc_sequence.h"
#ifdef HE36_ADC_DMA_IRQ_SCAN
#include "he36_sensor.h"
#endif
#include "he36_adc_failure.h"
#ifdef HE36_SCAN_DIAGNOSTICS
#include "he36_scan_telemetry.h"
#endif
#ifdef HE36_ADC_TIMER_TRIGGERED
#include "he36_adc_transaction.h"
#endif
#include "he36_platform.h"
#include <string.h>
#include "he36_regs.h"
#ifdef HE36_ADC_TIMER_TRIGGERED
#include "he36_adc_timing.h"
#endif

/*
 * ADC1 channel to GPIO mapping (CH32V30x pin definition table). Only the
 * channels this board uses are listed; the rest report "not bonded out" so a
 * configuration mistake fails loudly instead of silently reading a floating pin.
 */
typedef struct {
    uint8_t channel;
    uint8_t port; /* 0 = not bonded out, 'A' / 'B' / 'C' */
    uint8_t pin;
} adc_pin_t;

static const adc_pin_t s_adc_pins[] = {
    { 4u, 'A', 4u },  { 5u, 'A', 5u },  { 6u, 'A', 6u },  { 7u, 'A', 7u },
    { 8u, 'B', 0u },  { 9u, 'B', 1u },  { 10u, 'C', 0u }, { 11u, 'C', 1u },
    { 12u, 'C', 2u }, { 13u, 'C', 3u }, { 14u, 'C', 4u }, { 15u, 'C', 5u },
};

#if defined(HE36_FAST_SCAN) && \
    (defined(HE36_ADC_SETTLED_SCAN) || defined(HE36_RGB_EFFECTS))
static uint32_t s_rank_ticks;

/* ADC sampling time + 12.5 conversion cycles, by sample-time code. */
static const uint16_t k_adc_rank_cycles[8] = {
    14u, 20u, 26u, 41u, 54u, 68u, 84u, 252u
};
#endif

static volatile uint16_t *s_buffer;
static unsigned s_count;
static uint32_t s_errors;
static uint16_t s_calibration;
static uint32_t s_passes;
#ifdef HE36_SCAN_DIAGNOSTICS
static uint32_t s_last_boundary_flags;
#endif
static int s_running;
static uint32_t s_failure_current_bank;
static uint32_t s_failure_completed_banks;
#ifdef HE36_TARGET
__attribute__((section(".noinit.he36_adc_failure"), used, aligned(4)))
#endif
he36_adc_failure_record_t g_he36_adc_failure_record;
#ifdef HE36_ADC_TIMER_TRIGGERED
#define ADC_TIMER_CC4IF (1u << 4)
#define ADC_TIMER_DMA_FLAGS (HE36_DMA_INTFR_GIF1 | HE36_DMA_INTFR_HT1 | \
                             HE36_DMA_INTFR_TC1 | HE36_DMA_INTFR_TE1)
static uint32_t s_timer_trigger_hz;
#ifdef HE36_SCAN_DIAGNOSTICS
static uint32_t s_timer_armed_at;
static uint32_t s_timer_hz;
#endif
static he36_adc_tx_state_t s_timer_state;
static int s_timer_started;
static uint8_t s_channels[HE36_ADC_MAX_SEQUENCE];
static uint8_t s_sample_code;
static uint16_t s_settle_us;
static he36_adc_sequence_regs_t s_timer_sequence;
#endif

static void adc_failure_snapshot(he36_adc_failure_record_t *snapshot)
{
    memset(snapshot, 0, sizeof(*snapshot));
#ifdef HE36_ADC_TIMER_TRIGGERED
    snapshot->transaction_state = (uint32_t)s_timer_state;
    snapshot->timer_started = (uint32_t)s_timer_started;
#else
    snapshot->transaction_state = 0u;
    snapshot->timer_started = 0u;
#endif
    snapshot->dma_intfr = HE36_DMA1->INTFR;
    snapshot->dma_cfgr = HE36_DMA1_CH1->CFGR;
    snapshot->dma_cntr = HE36_DMA1_CH1->CNTR;
    snapshot->dma_maddr = HE36_DMA1_CH1->MADDR;
    snapshot->dma_paddr = HE36_DMA1_CH1->PADDR;
    snapshot->adc_statr = HE36_ADC1->STATR;
    snapshot->adc_ctlr1 = HE36_ADC1->CTLR1;
    snapshot->adc_ctlr2 = HE36_ADC1->CTLR2;
    snapshot->adc_samptr1 = HE36_ADC1->SAMPTR1;
    snapshot->adc_samptr2 = HE36_ADC1->SAMPTR2;
    snapshot->adc_rsqr1 = HE36_ADC1->RSQR1;
    snapshot->adc_rsqr2 = HE36_ADC1->RSQR2;
    snapshot->adc_rsqr3 = HE36_ADC1->RSQR3;
    snapshot->tim4_ctlr1 = HE36_TIM4->CTLR1;
    snapshot->tim4_intfr = HE36_TIM4->INTFR;
    snapshot->tim4_cnt = HE36_TIM4->CNT;
    snapshot->tim4_psc = HE36_TIM4->PSC;
    snapshot->tim4_arr = HE36_TIM4->ATRLR;
    snapshot->tim4_ccr4 = HE36_TIM4->CH4CVR;
    snapshot->rcc_cfgr0 = HE36_RCC->CFGR0;
    snapshot->requested_count = (uint32_t)s_count;
#ifdef HE36_ADC_TIMER_TRIGGERED
    snapshot->sample_code = (uint32_t)s_sample_code;
    snapshot->settle_us = (uint32_t)s_settle_us;
    snapshot->trigger_hz = s_timer_trigger_hz;
#else
    snapshot->sample_code = 0u;
    snapshot->settle_us = 0u;
    snapshot->trigger_hz = 0u;
#endif
    snapshot->current_bank = s_failure_current_bank;
    snapshot->completed_banks = s_failure_completed_banks;
}

void he36_adc_failure_clear(void)
{
    memset(&g_he36_adc_failure_record, 0, sizeof(g_he36_adc_failure_record));
    s_failure_current_bank = 0u;
    s_failure_completed_banks = 0u;
}

const he36_adc_failure_record_t *he36_adc_failure_get(void)
{
    return g_he36_adc_failure_record.magic == HE36_ADC_FAILURE_MAGIC
        ? &g_he36_adc_failure_record : 0;
}

void he36_adc_failure_set_context(uint32_t current_bank, uint32_t completed_banks)
{
    s_failure_current_bank = current_bank;
    s_failure_completed_banks = completed_banks;
}

void he36_adc_failure_report(he36_adc_failure_reason_t reason)
{
    he36_adc_failure_record_t snapshot;
    adc_failure_snapshot(&snapshot);
#ifdef HE36_ADC_DMA_IRQ_SCAN
    if (reason == HE36_ADC_FAIL_SCANNER_STALL && snapshot.dma_cntr == 0u &&
        (snapshot.dma_intfr & (HE36_DMA_INTFR_GIF1 | HE36_DMA_INTFR_TC1 | HE36_DMA_INTFR_TE1)) ==
            (HE36_DMA_INTFR_GIF1 | HE36_DMA_INTFR_TC1) &&
        (snapshot.tim4_intfr & ADC_TIMER_CC4IF) != 0u) {
        reason = HE36_ADC_FAIL_IRQ_DELIVERY;
    }
#endif
    (void)he36_adc_failure_capture(&g_he36_adc_failure_record, &snapshot, reason);
}

#ifdef HE36_ADC_TIMER_TRIGGERED
static int adc_timer_arm(void)
{
    HE36_TIM4->CTLR1 &= (uint16_t)~HE36_TIM_CEN;
    /* Status clear is write-zero-to-clear on TIM4. */
    HE36_TIM4->INTFR = 0u;
    HE36_TIM4->CNT = 0u;
    if ((HE36_TIM4->INTFR & ADC_TIMER_CC4IF) != 0u ||
        HE36_TIM4->CNT != 0u) {
        he36_adc_failure_report(HE36_ADC_FAIL_TIMER_CONFIGURATION);
        return -1;
    }
    s_timer_state = HE36_ADC_TX_ARMED;
#if defined(HE36_SCAN_DIAGNOSTICS) && HE36_DETAILED_PERF_TIMING
    s_timer_armed_at = HE36_SYSTICK->CNT_L;
#endif
    HE36_TIM4->CTLR1 |= HE36_TIM_CEN;
    if ((HE36_TIM4->CTLR1 & HE36_TIM_CEN) == 0u) {
        he36_adc_failure_report(HE36_ADC_FAIL_TIMER_CONFIGURATION);
        return -1;
    }
    s_timer_started = 1;
    return 0;
}

static int adc_dma_arm_finite(void)
{
    he36_dma_channel_regs_t *ch = HE36_DMA1_CH1;

    const uint32_t config = HE36_DMA_CFGR_MINC | HE36_DMA_CFGR_PSIZE_HW |
        HE36_DMA_CFGR_MSIZE_HW | HE36_DMA_CFGR_PL_HIGH
#ifdef HE36_ADC_DMA_IRQ_SCAN
        | HE36_DMA_CFGR_TCIE | HE36_DMA_CFGR_TEIE
#endif
        ;
    /* ADC owns CH1; write its entire invariant configuration with EN clear.
     * Keep reloading MADDR together with CNTR so each transaction owns the
     * original twelve-sample buffer after either completion or recovery. */
    ch->CFGR = config;
    HE36_DMA1->INTFCR = 0x0Fu; /* DMA1 channel 1 flags only. */
    ch->MADDR = (uint32_t)s_buffer;
    ch->CNTR = s_count;
    ch->CFGR = config | HE36_DMA_CFGR_EN;
    const uint32_t actual = ch->CFGR;
#ifdef HE36_ADC_DMA_IRQ_SCAN
    const uint32_t irq_mask = HE36_DMA_CFGR_TCIE | HE36_DMA_CFGR_HTIE | HE36_DMA_CFGR_TEIE;
    if ((actual & irq_mask) != (config & irq_mask)) {
        he36_adc_failure_report(HE36_ADC_FAIL_DMA_CONFIGURATION);
        return -1;
    }
#endif
    if (actual != (config | HE36_DMA_CFGR_EN) || ch->CNTR != s_count ||
        ch->PADDR != (uint32_t)&HE36_ADC1->RDATAR ||
        ch->MADDR != (uint32_t)s_buffer) {
        he36_adc_failure_report(HE36_ADC_FAIL_DMA_ARM);
        return -1;
    }
    return 0;
}
#endif

int he36_adc_channel_pin(uint8_t channel, char *port, uint8_t *pin)
{
    for (unsigned i = 0; i < sizeof(s_adc_pins) / sizeof(s_adc_pins[0]); i++) {
        if (s_adc_pins[i].channel == channel) {
            *port = (char)s_adc_pins[i].port;
            *pin = s_adc_pins[i].pin;
            return 1;
        }
    }
    return 0;
}

static he36_gpio_regs_t *port_regs(char port)
{
    switch (port) {
    case 'A': return HE36_GPIOA;
    case 'B': return HE36_GPIOB;
    case 'C': return HE36_GPIOC;
    default: return HE36_GPIOD;
    }
}

static void adc_set_sample_time(uint8_t channel, uint8_t sample_code)
{
    volatile uint32_t *reg;
    unsigned shift;

    if (channel >= 10u) {
        reg = &HE36_ADC1->SAMPTR1;
        shift = 3u * (channel - 10u);
    } else {
        reg = &HE36_ADC1->SAMPTR2;
        shift = 3u * channel;
    }
    *reg = (*reg & ~(7u << shift)) | ((uint32_t)(sample_code & 7u) << shift);
}

/*
 * Bounded wait for a self-clearing control bit. The RM documents RSTCAL and
 * CAL as completing in a few ADC cycles, but a converter whose clock is not
 * running would never clear them, so the wait is capped and counted instead of
 * spinning forever. 400000 iterations is roughly 14 ms at 144 MHz.
 */
static int adc_wait_clear(uint32_t bit, he36_adc_failure_reason_t reason)
{
    uint32_t spins = 400000u;

    while ((HE36_ADC1->CTLR2 & bit) != 0u) {
        if (spins-- == 0u) {
            s_errors++;
            he36_adc_failure_report(reason);
            return -1;
        }
    }
    return 0;
}

static void adc_busy_wait_short(void)
{
    /* tSTAB after ADON: well under a microsecond, but never assume a tick. */
    for (volatile unsigned i = 0; i < 64u; i++) {
        /* spin */
    }
}

#ifdef HE36_ADC_TIMER_TRIGGERED

static void adc_timer_update_ctlr2(
    uint32_t clear_mask,
    uint32_t set_mask)
{
    const uint32_t old_value = HE36_ADC1->CTLR2;

    const uint32_t new_value =
        (old_value & ~clear_mask) | set_mask;

    if (new_value != old_value) {
        HE36_ADC1->CTLR2 = new_value;
    }
}

static int adc_timer_reinitialize(void)
{
    /* Reset ADC1 itself to terminate uncertain activity and reset its rank phase. */
    const uint32_t before_reset = HE36_RCC->APB2PRSTR;
    HE36_RCC->APB2PRSTR = before_reset | HE36_RCC_APB2RST_ADC1;
    if ((HE36_RCC->APB2PRSTR & HE36_RCC_APB2RST_ADC1) == 0u) {
        he36_adc_failure_report(HE36_ADC_FAIL_ADC_REINITIALIZE);
        return -1;
    }
    HE36_RCC->APB2PRSTR = before_reset & ~HE36_RCC_APB2RST_ADC1;
    if ((HE36_RCC->APB2PRSTR & HE36_RCC_APB2RST_ADC1) != 0u) {
        he36_adc_failure_report(HE36_ADC_FAIL_ADC_REINITIALIZE);
        return -1;
    }
    HE36_ADC1->CTLR1 = 0u;
    HE36_ADC1->CTLR2 = 0u;
#ifdef HE36_FAST_SCAN
    HE36_ADC1->SAMPTR1 = 0x00924924u;
    HE36_ADC1->SAMPTR2 = 0x24924924u;
#else
    HE36_ADC1->SAMPTR1 = 0x00FFFFFFu;
    HE36_ADC1->SAMPTR2 = 0x3FFFFFFFu;
#endif
    for (unsigned i = 0; i < s_count; ++i) {
        adc_set_sample_time(s_channels[i], s_sample_code);
    }
    HE36_ADC1->RSQR1 = s_timer_sequence.rsqr1;
    HE36_ADC1->RSQR2 = s_timer_sequence.rsqr2;
    HE36_ADC1->RSQR3 = s_timer_sequence.rsqr3;
    HE36_ADC1->CTLR2 = HE36_ADC_CTLR2_ADON;
    adc_busy_wait_short();
    HE36_ADC1->CTLR2 |= HE36_ADC_CTLR2_RSTCAL;
    if (adc_wait_clear(HE36_ADC_CTLR2_RSTCAL,
                       HE36_ADC_FAIL_CAL_RESET_TIMEOUT) != 0) {
        return -1;
    }
    HE36_ADC1->CTLR2 |= HE36_ADC_CTLR2_CAL;
    if (adc_wait_clear(HE36_ADC_CTLR2_CAL,
                       HE36_ADC_FAIL_CAL_TIMEOUT) != 0) {
        return -1;
    }
    adc_timer_update_ctlr2(
        HE36_ADC_CTLR2_CONT |
        HE36_ADC_CTLR2_EXTSEL_MASK |
        HE36_ADC_CTLR2_EXTTRIG |
        HE36_ADC_CTLR2_SWSTART,

        HE36_ADC_CTLR2_DMA |
        HE36_ADC_CTLR2_EXTSEL_T4_CC4
    );

    HE36_ADC1->CTLR1 = HE36_ADC_CTLR1_SCAN;
    if (HE36_ADC1->RSQR1 != s_timer_sequence.rsqr1 ||
        HE36_ADC1->RSQR2 != s_timer_sequence.rsqr2 ||
        HE36_ADC1->RSQR3 != s_timer_sequence.rsqr3 ||
        (HE36_ADC1->CTLR2 & (HE36_ADC_CTLR2_ADON | HE36_ADC_CTLR2_DMA |
                             HE36_ADC_CTLR2_EXTSEL_MASK |
                             HE36_ADC_CTLR2_EXTTRIG | HE36_ADC_CTLR2_CONT)) !=
            (HE36_ADC_CTLR2_ADON | HE36_ADC_CTLR2_DMA |
             HE36_ADC_CTLR2_EXTSEL_T4_CC4) ||
        (HE36_ADC1->CTLR1 & HE36_ADC_CTLR1_SCAN) == 0u) {
        he36_adc_failure_report(HE36_ADC_FAIL_ADC_CONFIGURATION);
        return -1;
    }
    s_calibration = 0u;
    return 0;
}
#endif

int he36_adc_init(const uint8_t *channels, unsigned count, volatile uint16_t *buffer,
                  uint8_t sample_code, uint16_t settle_us)
{
    if (channels == 0 || buffer == 0 || count == 0u || count > HE36_ADC_MAX_SEQUENCE ||
        sample_code > HE36_ADC_SMP_239_5) {
        he36_adc_failure_report(HE36_ADC_FAIL_DMA_CONFIGURATION);
        return -1;
    }
#ifdef HE36_ADC_TIMER_TRIGGERED
    if (settle_us == 0u || settle_us > HE36_ADC_TIMER_MAX_SETTLE_US) {
        he36_adc_failure_report(HE36_ADC_FAIL_TIMER_PLAN);
        return -1;
    }
#endif

    for (unsigned i = 0; i < count; i++) {
        char port;
        uint8_t pin;

        if (channels[i] > 15u || !he36_adc_channel_pin(channels[i], &port, &pin)) {
            he36_adc_failure_report(HE36_ADC_FAIL_ADC_CONFIGURATION);
            return -1;
        }
    }

    he36_adc_sequence_regs_t sequence;
    if (he36_adc_sequence_pack(channels, count, &sequence) != 0) {
        he36_adc_failure_report(HE36_ADC_FAIL_ADC_CONFIGURATION);
        return -1;
    }

    s_buffer = buffer;
    s_count = count;
    s_errors = 0u;
    s_calibration = 0u;
#ifdef HE36_ADC_TIMER_TRIGGERED
#endif
#ifdef HE36_ADC_TIMER_TRIGGERED
    memcpy(s_channels, channels, count);
    s_sample_code = sample_code;
    s_settle_us = settle_us;
    s_timer_sequence = sequence;
    s_timer_state = HE36_ADC_TX_IDLE;
    s_timer_started = 0;
#endif

    /* Clocks: ADC1 on APB2, DMA1 on AHB, and the GPIO ports behind the inputs. */
    HE36_RCC->APB2PCENR |= HE36_RCC_APB2_ADC1EN;
    HE36_RCC->AHBPCENR |= HE36_RCC_AHB_DMA1EN;
    for (unsigned i = 0; i < count; i++) {
        char port;
        uint8_t pin;

        (void)he36_adc_channel_pin(channels[i], &port, &pin);
        he36_gpio_regs_t *g = port_regs(port);

        he36_gpio_clock(g);
        he36_gpio_config(g, pin, HE36_GPIO_AIN);
    }

    uint32_t cfgr0 = HE36_RCC->CFGR0;
    cfgr0 &= ~HE36_RCC_CFGR0_ADCPRE_MASK;
#if defined(HE36_ADC_SETTLED_SCAN) || defined(HE36_RGB_EFFECTS)
    /* Keep PCLK2 at 72 MHz and ADC1 at 12 MHz for the settled scanner. */
    cfgr0 = (cfgr0 & ~HE36_RCC_CFGR0_PPRE2_MASK) |
        HE36_RCC_CFGR0_PPRE2_DIV2 | HE36_RCC_CFGR0_ADCPRE_DIV6;
#else
    /* Retained legacy divider; this configuration needs a separate audit. */
    cfgr0 |= HE36_RCC_CFGR0_ADCPRE_DIV8;
#endif
    HE36_RCC->CFGR0 = cfgr0;

#if defined(HE36_FAST_SCAN) && \
    (defined(HE36_ADC_SETTLED_SCAN) || defined(HE36_RGB_EFFECTS))
    const uint32_t adc_hz = he36_adc_clock_hz();
#if defined(HE36_FOUNDATION_APP)
    const uint32_t tick_hz = SystemCoreClock / 8u;
#else
    const uint32_t tick_hz = 1000000u; /* he36_micros() timebase */
#endif
    if (!adc_hz || !tick_hz) {
        he36_adc_failure_report(HE36_ADC_FAIL_ADC_CLOCK);
        return -1;
    }

    /* Round upward once during init; the scan loop only does integer compares. */
    s_rank_ticks = (uint32_t)(
        ((uint64_t)k_adc_rank_cycles[sample_code] * tick_hz + adc_hz - 1u) /
        adc_hz);
#endif

    /* Reset the converter into a known state. */
    HE36_ADC1->CTLR1 = 0u;
    HE36_ADC1->CTLR2 = 0u;

    /* Initialise all channels to the historical build default before the
     * selected sensor channels receive their validated test override. */
#ifdef HE36_FAST_SCAN
    HE36_ADC1->SAMPTR1 = 0x00924924u;
    HE36_ADC1->SAMPTR2 = 0x24924924u;
#else
    HE36_ADC1->SAMPTR1 = 0x00FFFFFFu;
    HE36_ADC1->SAMPTR2 = 0x3FFFFFFFu;
#endif
    for (unsigned i = 0; i < count; i++) {
        adc_set_sample_time(channels[i], sample_code);
    }
    HE36_ADC1->RSQR1 = sequence.rsqr1;
    HE36_ADC1->RSQR2 = sequence.rsqr2;
    HE36_ADC1->RSQR3 = sequence.rsqr3;

    /*
     * Order matters: power the converter up and calibrate it *before* the
     * continuous/DMA bits are set. Calibrating with CONT+DMA already set wedges
     * this converter - measured on this board: SWSTART stays pending, STATR
     * reads 0 and no conversion ever completes.
     */
    HE36_ADC1->CTLR2 = HE36_ADC_CTLR2_ADON;
    adc_busy_wait_short();

    int calibrated = 0;

    HE36_ADC1->CTLR2 |= HE36_ADC_CTLR2_RSTCAL;
    if (adc_wait_clear(HE36_ADC_CTLR2_RSTCAL,
                       HE36_ADC_FAIL_CAL_RESET_TIMEOUT) == 0) {
        HE36_ADC1->CTLR2 |= HE36_ADC_CTLR2_CAL;
        calibrated = (adc_wait_clear(HE36_ADC_CTLR2_CAL,
                                     HE36_ADC_FAIL_CAL_TIMEOUT) == 0);
    }
    /*
     * A failed calibration is not fatal here: the scan still runs and the error
     * counter says so. Refusing to start would hide the very measurement the
     * bring-up image exists to make.
     */
    s_calibration = calibrated ? (uint16_t)(HE36_ADC1->RDATAR & 0x0FFFu) : 0u;

#ifdef HE36_ADC_TIMER_TRIGGERED
    /* Configure TIM4 as a stopped one-pulse source for regular ADC triggers. */
    HE36_RCC->APB1PCENR |= HE36_RCC_APB1_TIM4EN;
    HE36_TIM4->CTLR1 = 0u;
    HE36_TIM4->CTLR2 = 0u;
    HE36_TIM4->DMAINTENR = 0u;
    HE36_TIM4->CCER = 0u;
    HE36_TIM4->CHCTLR2 = 0u;
    adc_timer_update_ctlr2(
        HE36_ADC_CTLR2_CONT |
        HE36_ADC_CTLR2_EXTSEL_MASK |
        HE36_ADC_CTLR2_EXTTRIG |
        HE36_ADC_CTLR2_SWSTART,

        HE36_ADC_CTLR2_DMA |
        HE36_ADC_CTLR2_EXTSEL_T4_CC4
    );

    HE36_ADC1->CTLR1 = HE36_ADC_CTLR1_SCAN;
    const uint32_t ppre1 = (HE36_RCC->CFGR0 & HE36_RCC_CFGR0_PPRE1_MASK) >> 8u;
    const uint32_t apb1_div = ppre1 < 4u ? 1u : (2u << (ppre1 - 4u));
    const uint32_t apb1_hz = SystemCoreClock / apb1_div;
    const uint32_t tim4_hz = apb1_div == 1u ? apb1_hz : (2u * apb1_hz);
    const uint32_t timer_adc_hz = he36_adc_clock_hz();
    he36_adc_timer_plan_t timer_plan;
    if (he36_adc_timer_plan_make(sample_code, settle_us, timer_adc_hz,
                                 tim4_hz, &timer_plan) != 0) {
        he36_adc_failure_report(HE36_ADC_FAIL_TIMER_PLAN);
        return -1;
    }
    s_timer_trigger_hz = timer_plan.trigger_hz;
#ifdef HE36_SCAN_DIAGNOSTICS
    s_timer_hz = tim4_hz;
#endif
    HE36_TIM4->PSC = timer_plan.prescaler;
    HE36_TIM4->ATRLR = timer_plan.autoreload;
    HE36_TIM4->CH4CVR = timer_plan.compare;
    HE36_TIM4->CHCTLR2 = HE36_TIM_OC4_PWM2;
    HE36_TIM4->CCER = HE36_TIM_CC4E;
    HE36_TIM4->CTLR2 = HE36_TIM_TRGO_OC4REF;
    HE36_TIM4->SWEVGR = HE36_TIM_UG;
    HE36_TIM4->CNT = 0u;
    HE36_TIM4->CTLR1 = HE36_TIM_OPM;
    s_timer_started = 0;
    if (HE36_TIM4->PSC != timer_plan.prescaler ||
        HE36_TIM4->ATRLR != timer_plan.autoreload ||
        HE36_TIM4->CH4CVR != timer_plan.compare ||
        HE36_TIM4->CHCTLR2 != HE36_TIM_OC4_PWM2 ||
        (HE36_TIM4->CCER & HE36_TIM_CC4E) == 0u ||
        (HE36_TIM4->CTLR2 & (7u << 4)) != HE36_TIM_TRGO_OC4REF ||
        (HE36_TIM4->CTLR1 & HE36_TIM_OPM) == 0u ||
        (HE36_TIM4->CTLR1 & HE36_TIM_CEN) != 0u) {
        he36_adc_failure_report(HE36_ADC_FAIL_TIMER_CONFIGURATION);
        return -1;
    }
#else
    /*
     * Free-running conversion: continuous mode with the DMA in circular mode,
     * started once and never stopped. This remains the fallback path.
     */
    HE36_ADC1->CTLR2 |= HE36_ADC_CTLR2_DMA | HE36_ADC_CTLR2_CONT;
    HE36_ADC1->CTLR1 = HE36_ADC_CTLR1_SCAN;
#endif

    /* DMA1 channel 1: ADC1 -> memory, 16-bit transfers. */
    he36_dma_channel_regs_t *ch = HE36_DMA1_CH1;

    ch->CFGR = 0u;
    HE36_DMA1->INTFCR = 0x0Fu;
    ch->PADDR = (uint32_t)&HE36_ADC1->RDATAR;
    ch->MADDR = (uint32_t)buffer;
    ch->CNTR = count;
#ifdef HE36_ADC_TIMER_TRIGGERED
    ch->CFGR = HE36_DMA_CFGR_MINC | HE36_DMA_CFGR_PSIZE_HW |
               HE36_DMA_CFGR_MSIZE_HW | HE36_DMA_CFGR_PL_HIGH;
    if (ch->CNTR != count || ch->PADDR != (uint32_t)&HE36_ADC1->RDATAR ||
        ch->MADDR != (uint32_t)buffer ||
        (ch->CFGR & (HE36_DMA_CFGR_CIRC | HE36_DMA_CFGR_DIR |
                     HE36_DMA_CFGR_MINC | HE36_DMA_CFGR_PSIZE_HW |
                     HE36_DMA_CFGR_MSIZE_HW)) !=
            (HE36_DMA_CFGR_MINC | HE36_DMA_CFGR_PSIZE_HW |
             HE36_DMA_CFGR_MSIZE_HW)) {
        he36_adc_failure_report(HE36_ADC_FAIL_DMA_CONFIGURATION);
        return -1;
    }
#else
    ch->CFGR = HE36_DMA_CFGR_MINC | HE36_DMA_CFGR_CIRC | HE36_DMA_CFGR_PSIZE_HW |
               HE36_DMA_CFGR_MSIZE_HW | HE36_DMA_CFGR_PL_HIGH;
#endif
    s_passes = 0u;
    s_running = 0;
#ifdef HE36_ADC_TIMER_TRIGGERED
    /* Keep the planned trigger rate available to diagnostics. */
#else
    (void)settle_us;
#endif
    return 0;
}

/*
 * Start acquisition. Continuous-DMA mode runs for the image lifetime; timer
 * mode resets/calibrates the ADC, then rearms one finite sequence per bank.
 */
#ifdef HE36_ADC_DMA_IRQ_SCAN
static void adc_dma_irq_clear_pending(void)
{
    HE36_PFIC->IPRR[HE36_IRQ_DMA1_CH1 >> 5] = 1u << (HE36_IRQ_DMA1_CH1 & 31u);
}

void he36_adc_dma_irq_enable(void)
{
    __asm__ volatile("fence iorw,iorw" ::: "memory");
    he36_irq_enable(HE36_IRQ_DMA1_CH1);
}

void he36_adc_dma_irq_disable(void)
{
    he36_irq_disable(HE36_IRQ_DMA1_CH1);
    __asm__ volatile("fence iorw,iorw\n\t"
                     ".option push\n\t.option arch, +zifencei\n\t"
                     "fence.i\n\t.option pop" ::: "memory");
}

int he36_adc_dma_irq_start(void)
{
    /* Arm PFIC before CEN. Mask CPU delivery just for this handoff, so an
     * unrelated IRQ cannot interrupt trigger validation or the CEN check. */
    uint32_t previous;
    const uint32_t mask = 0x88u;
    __asm__ volatile("csrrc %0,0x800,%1" : "=r"(previous) : "r"(mask) : "memory");
    he36_adc_dma_irq_enable();
    const uint32_t line = 1u << (HE36_IRQ_DMA1_CH1 & 31u);
    int result = -1;
    if ((HE36_PFIC->ISR[HE36_IRQ_DMA1_CH1 >> 5] & line) != 0u) {
        result = he36_adc_trigger_next();
    } else {
        he36_adc_failure_report(HE36_ADC_FAIL_IRQ_DELIVERY);
    }
    if (result != 0) {
        he36_adc_dma_irq_disable();
    }
    __asm__ volatile("csrs 0x800,%0" :: "r"(previous & mask) : "memory");
    return result;
}

/* Use the GNU machine-interrupt ABI with the existing QingKe startup. The
 * compiler saves its context and returns with mret, as required by PFIC. */
__attribute__((interrupt("machine")))
void DMA1_Channel1_IRQHandler(void)
{
#ifdef HE36_SCAN_DIAGNOSTICS
#if HE36_DETAILED_PERF_TIMING
    const uint32_t start = HE36_SYSTICK->CNT_L;
#endif
    g_he36_scan_counters.irq_entries++;
#endif
    /* HT may accompany TC, but a half transfer never authorizes collection. */
    if ((HE36_DMA1->INTFR & (HE36_DMA_INTFR_TC1 | HE36_DMA_INTFR_TE1)) != 0u) {
        he36_sensor_dma_irq();
    }
#if defined(HE36_SCAN_DIAGNOSTICS) && HE36_DETAILED_PERF_TIMING
    he36_scan_timing_add(&g_he36_scan_timings.isr_body,
                         HE36_SYSTICK->CNT_L - start);
#endif
}
#endif

int he36_adc_start(void)
{
    he36_dma_channel_regs_t *ch = HE36_DMA1_CH1;

#ifdef HE36_ADC_TIMER_TRIGGERED
    /* Establish ADC rank 1 from a peripheral reset before every acquisition
     * start/recovery, then arm exactly one normal-mode sequence. */
    HE36_TIM4->CTLR1 &= (uint16_t)~HE36_TIM_CEN;
    adc_timer_update_ctlr2(HE36_ADC_CTLR2_EXTTRIG, 0u);
    ch->CFGR &= ~HE36_DMA_CFGR_EN;
    if (adc_timer_reinitialize() != 0) {
        s_errors++;
        s_timer_state = HE36_ADC_TX_FAULT;
        return -1;
    }
    if (adc_dma_arm_finite() != 0) {
        s_errors++;
        s_timer_state = HE36_ADC_TX_FAULT;
        return -1;
    }
    s_passes = 0u;
#ifdef HE36_ADC_DMA_IRQ_SCAN
    adc_dma_irq_clear_pending();
#endif
    adc_timer_update_ctlr2(0u, HE36_ADC_CTLR2_EXTTRIG);
    if ((HE36_ADC1->CTLR2 & HE36_ADC_CTLR2_EXTTRIG) == 0u) {
        s_errors++;
        s_timer_state = HE36_ADC_TX_FAULT;
        he36_adc_failure_report(HE36_ADC_FAIL_ADC_CONFIGURATION);
        return -1;
    }
    s_running = 1;
    s_timer_state = HE36_ADC_TX_ARMED;
    s_timer_started = 0;
#else
    ch->CFGR &= ~HE36_DMA_CFGR_EN;
    HE36_DMA1->INTFCR = 0x0Fu;
    ch->MADDR = (uint32_t)s_buffer;
#ifdef HE36_FAST_SCAN
    ch->CNTR = 2u * s_count;
#else
    ch->CNTR = s_count;
#endif
    s_passes = 0u;
    ch->CFGR |= HE36_DMA_CFGR_EN;
    if (he36_adc_power_on_required(HE36_ADC1->CTLR2,
                                  HE36_ADC_CTLR2_ADON)) {
        HE36_ADC1->CTLR2 |= HE36_ADC_CTLR2_ADON;
        adc_busy_wait_short();
    }
    HE36_ADC1->CTLR2 |= HE36_ADC_CTLR2_SWSTART;
    s_running = 1;
#endif
    return 0;
}


/*
 * Non-blocking: consume the transfer-complete flag if the DMA has wrapped since
 * the last call and return the number of completed passes since start. A caller
 * that only needs "has a fresh pass landed?" compares against its own copy.
 */
uint32_t he36_adc_passes(void)
{
#ifdef HE36_ADC_TIMER_TRIGGERED
    /* The finite acquisition API owns completion and error flags. */
    return s_passes;
#elif defined(HE36_FAST_SCAN)
    const uint32_t flags = HE36_DMA1->INTFR & (HE36_DMA_INTFR_HT1 | HE36_DMA_INTFR_TC1);
#ifdef HE36_SCAN_DIAGNOSTICS
    s_last_boundary_flags = flags;
#endif
    if (flags) {
        HE36_DMA1->INTFCR = flags;
        s_passes += (flags & HE36_DMA_INTFR_HT1 ? 1u : 0u) +
                    (flags & HE36_DMA_INTFR_TC1 ? 1u : 0u);
    }
#else
    const uint32_t flags = HE36_DMA1->INTFR & HE36_DMA_INTFR_TC1;
#ifdef HE36_SCAN_DIAGNOSTICS
    s_last_boundary_flags = flags;
#endif
    if (flags != 0u) {
        HE36_DMA1->INTFCR = HE36_DMA_INTFCR_CTC1 | HE36_DMA_INTFCR_CGIF1;
        s_passes++;
    }
#endif
    return s_passes;
}

#ifdef HE36_SCAN_DIAGNOSTICS
uint32_t he36_adc_last_boundary_flags(void) { return s_last_boundary_flags; }
#endif

#ifdef HE36_ADC_TIMER_TRIGGERED
static int adc_timer_incomplete(void)
{
#ifdef HE36_ADC_DMA_IRQ_SCAN
    /* A completion IRQ cannot leave this transaction waiting for a poll. */
    s_errors++;
    s_timer_state = HE36_ADC_TX_FAULT;
    g_he36_scan_counters.sync_errors++;
    he36_adc_failure_report(HE36_ADC_FAIL_IRQ_COMPLETION);
    return -1;
#else
    return 0;
#endif
}

#ifdef HE36_ADC_EARLY_BANK_SELECT
int he36_adc_timer_finish(void)
#else
int he36_adc_timer_collect(uint16_t *destination)
#endif
{
    if (!s_running ||
#ifndef HE36_ADC_EARLY_BANK_SELECT
        destination == 0 ||
#endif
        s_timer_state == HE36_ADC_TX_FAULT ||
        s_timer_state == HE36_ADC_TX_IDLE) {
        he36_adc_failure_report(HE36_ADC_FAIL_TRANSACTION_STATE);
        return -1;
    }
    if (s_timer_state == HE36_ADC_TX_DONE) {
        if ((HE36_DMA1->INTFR & ADC_TIMER_DMA_FLAGS) != 0u ||
            (HE36_TIM4->INTFR & ADC_TIMER_CC4IF) != 0u) {
            s_errors++;
            s_timer_state = HE36_ADC_TX_FAULT;
            he36_adc_failure_report(HE36_ADC_FAIL_DMA_FLAGS);
            HE36_DMA1->INTFCR = 0x0Fu;
            HE36_TIM4->INTFR = 0u;
            return -1;
        }
        return adc_timer_incomplete();
    }

    if (s_timer_state == HE36_ADC_TX_ARMED && !s_timer_started) {
        he36_adc_failure_report(HE36_ADC_FAIL_TRIGGER_STATE);
        return -1;
    }
#if defined(HE36_SCAN_DIAGNOSTICS) && HE36_DETAILED_PERF_TIMING
    const uint32_t observed_at = HE36_SYSTICK->CNT_L;
#endif
    uint32_t flags;
    uint32_t remaining;
    uint32_t timer_flags;
#ifdef HE36_ADC_DMA_IRQ_SCAN
    unsigned attempts = 4u; /* Allow register propagation without spinning in the ISR. */
#else
    unsigned attempts = 1u;
#endif
    do {
        const uint32_t flags_before = HE36_DMA1->INTFR & ADC_TIMER_DMA_FLAGS;
        const uint32_t remaining_before = HE36_DMA1_CH1->CNTR;
        const uint32_t timer_flags_before = HE36_TIM4->INTFR & ADC_TIMER_CC4IF;
        flags = HE36_DMA1->INTFR & ADC_TIMER_DMA_FLAGS;
        remaining = HE36_DMA1_CH1->CNTR;
        timer_flags = HE36_TIM4->INTFR & ADC_TIMER_CC4IF;
        if (flags_before == flags && remaining_before == remaining &&
            timer_flags_before == timer_flags) {
            break;
        }
    } while (--attempts != 0u);
    if (attempts == 0u) {
        return adc_timer_incomplete();
    }
    const int dma_enabled =
        (HE36_DMA1_CH1->CFGR & HE36_DMA_CFGR_EN) != 0u;
    const int compare_seen = timer_flags != 0u;
    he36_adc_tx_fault_t fault = HE36_ADC_TX_FAULT_NONE;
    const he36_adc_tx_result_t result = he36_adc_tx_validate(
        &s_timer_state, flags,
        HE36_DMA_INTFR_GIF1, HE36_DMA_INTFR_HT1,
        HE36_DMA_INTFR_TC1, HE36_DMA_INTFR_TE1,
        ADC_TIMER_DMA_FLAGS, remaining, s_count, dma_enabled, compare_seen,
        &fault);
    if (result == HE36_ADC_TX_INVALID) {
        s_errors++;
        he36_adc_failure_reason_t reason = HE36_ADC_FAIL_TRANSACTION_STATE;
        switch (fault) {
        case HE36_ADC_TX_FAULT_FLAGS: reason = HE36_ADC_FAIL_DMA_FLAGS; break;
        case HE36_ADC_TX_FAULT_PRETRIGGER_PROGRESS:
            reason = HE36_ADC_FAIL_PRETRIGGER_PROGRESS; break;
        case HE36_ADC_TX_FAULT_COUNT: reason = HE36_ADC_FAIL_DMA_COUNT; break;
        case HE36_ADC_TX_FAULT_DMA_DISABLED:
            reason = HE36_ADC_FAIL_DMA_DISABLED; break;
        case HE36_ADC_TX_FAULT_COMPLETION:
            reason = HE36_ADC_FAIL_DMA_TRANSFER; break;
        case HE36_ADC_TX_FAULT_HALF: reason = HE36_ADC_FAIL_DMA_FLAGS; break;
        case HE36_ADC_TX_FAULT_ARGUMENT:
        case HE36_ADC_TX_FAULT_STATE:
        case HE36_ADC_TX_FAULT_NONE:
        default: break;
        }
#ifdef HE36_SCAN_DIAGNOSTICS
        if ((flags & HE36_DMA_INTFR_TE1) != 0u) {
            g_he36_scan_counters.dma_errors++;
        } else {
            g_he36_scan_counters.sync_errors++;
        }
        if (fault == HE36_ADC_TX_FAULT_PRETRIGGER_PROGRESS) {
            g_he36_scan_counters.unexpected_triggers++;
        }
#endif
        he36_adc_failure_report(reason);
        HE36_DMA1->INTFCR = 0x0Fu;
        HE36_TIM4->INTFR = 0u;
        return -1;
    }
    if (result != HE36_ADC_TX_COMPLETE) {
        return adc_timer_incomplete();
    }

    /* TC plus CNTR==0 proves the finite transfer; stop the trigger before
     * clearing its compare flag or copying data. */
#ifdef HE36_SCAN_DIAGNOSTICS
    s_last_boundary_flags = flags;
#if HE36_DETAILED_PERF_TIMING
    he36_scan_timing_add(&g_he36_scan_timings.snapshot_validation,
                         HE36_SYSTICK->CNT_L - observed_at);
    he36_scan_timing_add(&g_he36_scan_timings.arm_to_observation,
                         observed_at - s_timer_armed_at);
#endif
#endif
    HE36_TIM4->CTLR1 &= (uint16_t)~HE36_TIM_CEN;
    HE36_TIM4->INTFR = 0u;
    HE36_DMA1_CH1->CFGR &= ~HE36_DMA_CFGR_EN;
#ifdef HE36_ADC_DMA_IRQ_SCAN
    __asm__ volatile("fence iorw,iorw" ::: "memory");
#endif
#ifdef HE36_ADC_EARLY_BANK_SELECT
    /* The old samples must be immutable before the mux can move. Check the
     * disable took effect before acknowledging CH1 and returning to the ISR. */
    if ((HE36_DMA1_CH1->CFGR & HE36_DMA_CFGR_EN) != 0u ||
        (HE36_TIM4->CTLR1 & HE36_TIM_CEN) != 0u) {
        s_errors++;
        g_he36_scan_counters.sync_errors++;
        s_timer_state = HE36_ADC_TX_FAULT;
        he36_adc_failure_report(HE36_ADC_FAIL_REARM_STATE);
        return -1;
    }
    HE36_DMA1->INTFCR = 0x0Fu;
    s_timer_state = HE36_ADC_TX_COPY_PENDING;
    return 1;
}

int he36_adc_timer_copy_completed(uint16_t *destination)
{
    if (!s_running || destination == 0 || s_timer_state != HE36_ADC_TX_COPY_PENDING) {
        s_errors++;
        g_he36_scan_counters.sync_errors++;
        s_timer_state = HE36_ADC_TX_FAULT;
        he36_adc_failure_report(HE36_ADC_FAIL_TRANSACTION_STATE);
        return -1;
    }
#endif
#if defined(HE36_SCAN_DIAGNOSTICS) && HE36_DETAILED_PERF_TIMING
    const uint32_t copy_start = HE36_SYSTICK->CNT_L;
#endif
    for (unsigned i = 0; i < s_count; ++i) {
        destination[i] = s_buffer[i];
    }
#if defined(HE36_SCAN_DIAGNOSTICS) && HE36_DETAILED_PERF_TIMING
    he36_scan_timing_add(&g_he36_scan_timings.copying,
                         HE36_SYSTICK->CNT_L - copy_start);
#endif
#ifdef HE36_ADC_EARLY_BANK_SELECT
    /* Finish CPU reads before rearm can hand the buffer back to DMA. */
    __asm__ volatile("fence iorw,iorw" ::: "memory");
    s_timer_state = HE36_ADC_TX_DONE;
#else
    HE36_DMA1->INTFCR = 0x0Fu;
#endif
    s_passes++;
    return 1;
}

int he36_adc_timer_rearm(void)
{
    if (!s_running || s_timer_state != HE36_ADC_TX_DONE) {
        return -1;
    }
    if ((HE36_DMA1->INTFR & ADC_TIMER_DMA_FLAGS) != 0u ||
        HE36_TIM4->CNT != 0u ||
        (HE36_TIM4->INTFR & ADC_TIMER_CC4IF) != 0u ||
        HE36_DMA1_CH1->CNTR != 0u ||
        (HE36_DMA1_CH1->CFGR & HE36_DMA_CFGR_EN) != 0u) {
        s_errors++;
        s_timer_state = HE36_ADC_TX_FAULT;
        he36_adc_failure_report(HE36_ADC_FAIL_REARM_STATE);
        return -1;
    }
    /* The one-pulse compare already completed; rearm only the sequence DMA.
     * Triggering for the next bank is a separate operation after selection. */
    if (adc_dma_arm_finite() != 0) {
        s_timer_state = HE36_ADC_TX_FAULT;
        return -1;
    }
    s_timer_state = HE36_ADC_TX_ARMED;
    s_timer_started = 0;
    return 0;
}
#endif

#ifdef HE36_FAST_SCAN
#if !defined(HE36_ADC_SETTLED_SCAN) && !defined(HE36_RGB_EFFECTS)
uint32_t he36_adc_pass_age_us(void)
{
    const uint32_t left = HE36_DMA1_CH1->CNTR;
    const uint32_t pass_left = left > s_count ? left - s_count : left;
    /* Legacy estimate retained only for the non-settled scanner. */
#ifdef HE36_FOUNDATION_APP
    return ((s_count - pass_left + 1u) * 26u + 17u) / 18u;
#else
    return (s_count - pass_left + 1u) * 3u;
#endif
}
#endif

#if defined(HE36_ADC_SETTLED_SCAN) || defined(HE36_RGB_EFFECTS)
int he36_adc_copy_settled_pass(uint16_t *destination, uint32_t selected_at,
                               uint32_t settle)
{
#ifdef HE36_FOUNDATION_APP
    const uint32_t elapsed = HE36_SYSTICK->CNT_L - selected_at;
#else
    const uint32_t elapsed = (uint32_t)he36_micros() - selected_at;
#endif
    const uint32_t before = HE36_DMA1_CH1->CNTR;
    if (!before || before > 2u * s_count) {
        return -1;
    }
    const unsigned remaining = before > s_count ? before - s_count : before;
    if (!he36_adc_pass_settled(elapsed, settle, s_count, remaining, s_rank_ticks)) {
        return 0;
    }

    /* Copy only the inactive DMA half, then reject a concurrent boundary or
     * a DMA position change that could have made the snapshot incoherent. */
    const unsigned offset = before > s_count ? s_count : 0u;
    for (unsigned i = 0; i < s_count; ++i) {
        destination[i] = s_buffer[offset + i];
    }
    const uint32_t after = HE36_DMA1_CH1->CNTR;
    const uint32_t boundary = HE36_DMA1->INTFR &
        (HE36_DMA_INTFR_HT1 | HE36_DMA_INTFR_TC1);
    return !boundary && after && after <= before &&
           (after > s_count) == (before > s_count) ? 1 : -1;
}
#else
int he36_adc_copy_last_pass(uint16_t *destination)
{
    const uint32_t before = HE36_DMA1_CH1->CNTR;
    if (!before || before > 2u * s_count) {
        return 0;
    }
    const unsigned offset = before > s_count ? s_count : 0u;
    for (unsigned i = 0; i < s_count; ++i) {
        destination[i] = s_buffer[offset + i];
    }
    const uint32_t after = HE36_DMA1_CH1->CNTR;
    const uint32_t boundary = HE36_DMA1->INTFR &
        (HE36_DMA_INTFR_HT1 | HE36_DMA_INTFR_TC1);
    return !boundary && after && after <= before &&
           (after > s_count) == (before > s_count);
}
#endif
#endif

/*
 * Bounded wait for one more completed pass. Kept for diagnostics and for code
 * paths that cannot be asynchronous; the scan loop itself never blocks here.
 * The spin constant is conservative (~24 polls per microsecond at 144 MHz), so
 * the effective timeout is longer than requested, never shorter.
 */
int he36_adc_wait(uint32_t timeout_us)
{
    uint32_t start = he36_adc_passes();
    uint32_t spins = timeout_us * 24u + 2000u;

    while (he36_adc_passes() == start) {
        if (spins-- == 0u) {
            s_errors++;
            return -1;
        }
    }
    return 0;
}

void he36_adc_stop(void)
{
#ifdef HE36_ADC_DMA_IRQ_SCAN
    he36_adc_dma_irq_disable();
#endif
#ifdef HE36_ADC_TIMER_TRIGGERED
    HE36_TIM4->CTLR1 &= (uint16_t)~HE36_TIM_CEN;
    adc_timer_update_ctlr2(HE36_ADC_CTLR2_EXTTRIG | HE36_ADC_CTLR2_SWSTART |
                           HE36_ADC_CTLR2_ADON, 0u);
    s_timer_state = HE36_ADC_TX_IDLE;
    s_timer_started = 0;
#else
    HE36_ADC1->CTLR2 &= ~(HE36_ADC_CTLR2_SWSTART | HE36_ADC_CTLR2_ADON);
#endif
    HE36_DMA1_CH1->CFGR &= ~HE36_DMA_CFGR_EN;
#ifdef HE36_ADC_DMA_IRQ_SCAN
    HE36_DMA1_CH1->CFGR &= ~(HE36_DMA_CFGR_TCIE | HE36_DMA_CFGR_TEIE);
    HE36_DMA1->INTFCR = ADC_TIMER_DMA_FLAGS;
    adc_dma_irq_clear_pending();
#endif
    s_running = 0;
}

int he36_adc_running(void) { return s_running; }
uint32_t he36_adc_errors_live(void) { return s_errors; }

#ifdef HE36_ADC_TIMER_TRIGGERED
uint32_t he36_adc_trigger_hz(void) { return s_timer_trigger_hz; }
#ifdef HE36_SCAN_DIAGNOSTICS
uint32_t he36_adc_timer_clock_hz(void) { return s_timer_hz; }
uint32_t he36_adc_timer_armed_at(void) { return s_timer_armed_at; }
#endif
int he36_adc_trigger_next(void)
{
    if (!s_running || s_timer_state != HE36_ADC_TX_ARMED ||
        s_timer_started) {
        s_errors++;
        s_timer_state = HE36_ADC_TX_FAULT;
        he36_adc_failure_report(HE36_ADC_FAIL_TRIGGER_STATE);
        return -1;
    }
    if ((HE36_DMA1->INTFR & ADC_TIMER_DMA_FLAGS) != 0u ||
        HE36_DMA1_CH1->CNTR != s_count ||
        (HE36_DMA1_CH1->CFGR & HE36_DMA_CFGR_EN) == 0u) {
        s_errors++;
        s_timer_state = HE36_ADC_TX_FAULT;
        he36_adc_failure_report(HE36_ADC_FAIL_REARM_STATE);
        return -1;
    }
    if (adc_timer_arm() != 0) {
        s_errors++;
        s_timer_state = HE36_ADC_TX_FAULT;
        return -1;
    }
    return 0;
}
#endif

uint32_t he36_adc_clock_hz(void)
{
    uint32_t div;
    const uint32_t cfgr = HE36_RCC->CFGR0;

    switch (cfgr & HE36_RCC_CFGR0_ADCPRE_MASK) {
    case HE36_RCC_CFGR0_ADCPRE_DIV4: div = 4u; break;
    case HE36_RCC_CFGR0_ADCPRE_DIV6: div = 6u; break;
    case HE36_RCC_CFGR0_ADCPRE_DIV8: div = 8u; break;
    default: div = 2u; break;
    }
    const unsigned prescaler = (cfgr & HE36_RCC_CFGR0_PPRE2_MASK) >> 11u;
    return (SystemCoreClock >> (prescaler < 4u ? 0u : prescaler - 3u)) / div;
}

uint32_t he36_adc_errors(void) { return s_errors; }
uint16_t he36_adc_calibration(void) { return s_calibration; }
