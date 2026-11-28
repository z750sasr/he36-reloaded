/*
 * HE36 Reloaded - ADC1 + DMA1 scan driver (CH32V305).
 */
#include "he36_adc.h"
#include "he36_platform.h"
#include "he36_regs.h"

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

static volatile uint16_t *s_buffer;
static unsigned s_count;
static uint32_t s_errors;
static uint16_t s_calibration;
static uint32_t s_passes;
static int s_running;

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

/*
 * Bounded wait for a self-clearing control bit. The RM documents RSTCAL and
 * CAL as completing in a few ADC cycles, but a converter whose clock is not
 * running would never clear them, so the wait is capped and counted instead of
 * spinning forever. 400000 iterations is roughly 14 ms at 144 MHz.
 */
static int adc_wait_clear(uint32_t bit)
{
    uint32_t spins = 400000u;

    while ((HE36_ADC1->CTLR2 & bit) != 0u) {
        if (spins-- == 0u) {
            s_errors++;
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

int he36_adc_init(const uint8_t *channels, unsigned count, volatile uint16_t *buffer)
{
    if (channels == 0 || buffer == 0 || count == 0u || count > HE36_ADC_MAX_SEQUENCE) {
        return -1;
    }

    for (unsigned i = 0; i < count; i++) {
        char port;
        uint8_t pin;

        if (channels[i] > 15u || !he36_adc_channel_pin(channels[i], &port, &pin)) {
            return -1;
        }
    }

    s_buffer = buffer;
    s_count = count;
    s_errors = 0u;
    s_calibration = 0u;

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
#ifdef HE36_RGB_EFFECTS
    /* HE30 v0.28 uses PCLK2 / 6 with PCLK2 at 72 MHz. The LEDs use APB1. */
    cfgr0 = (cfgr0 & ~HE36_RCC_CFGR0_PPRE2_MASK) |
        HE36_RCC_CFGR0_PPRE2_DIV2 | HE36_RCC_CFGR0_ADCPRE_DIV6;
#else
    /* Keep the existing 18 MHz configuration for the other build variants. */
    cfgr0 |= HE36_RCC_CFGR0_ADCPRE_DIV8;
#endif
    HE36_RCC->CFGR0 = cfgr0;

    /* Reset the converter into a known state. */
    HE36_ADC1->CTLR1 = 0u;
    HE36_ADC1->CTLR2 = 0u;

#ifdef HE36_FAST_SCAN
#ifdef HE36_RGB_EFFECTS
    /* SMP=1: 7.5 sample clocks plus 12.5 conversion clocks at 12 MHz. */
    HE36_ADC1->SAMPTR1 = 0x00249249u;
    HE36_ADC1->SAMPTR2 = 0x09249249u;
#elif defined(HE36_FOUNDATION_APP)
    /* SMP=2: 13.5 sample clocks plus 12.5 conversion clocks. */
    HE36_ADC1->SAMPTR1 = 0x00492492u;
    HE36_ADC1->SAMPTR2 = 0x12492492u;
#else
    HE36_ADC1->SAMPTR1 = 0x00924924u;
    HE36_ADC1->SAMPTR2 = 0x24924924u;
#endif
#else
    /* Long sampling time makes the reading insensitive to source impedance. */
    HE36_ADC1->SAMPTR1 = 0x00FFFFFFu; /* SMP10..SMP17 */
    HE36_ADC1->SAMPTR2 = 0x3FFFFFFFu; /* SMP0..SMP9   */
#endif

    for (unsigned i = 0; i < count; i++) {
        adc_set_rank(i + 1u, channels[i]);
    }
    HE36_ADC1->RSQR1 = HE36_ADC_RSQR1_L(count - 1u);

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
    if (adc_wait_clear(HE36_ADC_CTLR2_RSTCAL) == 0) {
        HE36_ADC1->CTLR2 |= HE36_ADC_CTLR2_CAL;
        calibrated = (adc_wait_clear(HE36_ADC_CTLR2_CAL) == 0);
    }
    /*
     * A failed calibration is not fatal here: the scan still runs and the error
     * counter says so. Refusing to start would hide the very measurement the
     * bring-up image exists to make.
     */
    s_calibration = calibrated ? (uint16_t)(HE36_ADC1->RDATAR & 0x0FFFu) : 0u;

    /*
     * Free-running conversion: continuous mode with the DMA in circular mode,
     * started once and never stopped. This is not a stylistic choice.
     *
     * Measured on this board (tools + src/app/main_adcprobe.c, 2026-02): a
     * converter that is started, allowed to finish and then restarted with
     * SWSTART completes only every other sequence - one attempt reports STRT=1,
     * EOC never rises and the DMA channel is left with CNTR=12, i.e. zero
     * transfers - whatever state is cleared in between (ADON, the flag registers
     * or a fresh STRT wait). The same twelve channels converted singly (no scan,
     * no DMA) always succeed, and a free-running circular scan completed 10 of
     * 10 passes. So the unreliable operation is *starting a stopped converter
     * sequence*, and the firmware never performs it.
     */
    HE36_ADC1->CTLR2 |= HE36_ADC_CTLR2_DMA | HE36_ADC_CTLR2_CONT;
    HE36_ADC1->CTLR1 = HE36_ADC_CTLR1_SCAN;

    /* DMA1 channel 1: peripheral -> memory, half-word, memory increment. */
    he36_dma_channel_regs_t *ch = HE36_DMA1_CH1;

    ch->CFGR = 0u;
    HE36_DMA1->INTFCR = 0x0Fu;
    ch->PADDR = (uint32_t)&HE36_ADC1->RDATAR;
    ch->MADDR = (uint32_t)buffer;
    ch->CNTR = count;
    ch->CFGR = HE36_DMA_CFGR_MINC | HE36_DMA_CFGR_CIRC | HE36_DMA_CFGR_PSIZE_HW |
               HE36_DMA_CFGR_MSIZE_HW | HE36_DMA_CFGR_PL_HIGH;
    s_passes = 0u;
    s_running = 0;
    return 0;
}

/*
 * Start free-running conversion. Called once; the converter is not stopped for
 * the lifetime of the image, so bank changes cost nothing but the sensor settle
 * time and a pass that is discarded while the DMA buffer still holds samples
 * from the previous bank.
 */
int he36_adc_start(void)
{
    he36_dma_channel_regs_t *ch = HE36_DMA1_CH1;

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
    /* ADON is written again so a stop/start cycle re-powers the converter. */
    HE36_ADC1->CTLR2 |= HE36_ADC_CTLR2_ADON;
    adc_busy_wait_short();
    HE36_ADC1->CTLR2 |= HE36_ADC_CTLR2_SWSTART;
    s_running = 1;
    return 0;
}

/*
 * Non-blocking: consume the transfer-complete flag if the DMA has wrapped since
 * the last call and return the number of completed passes since start. A caller
 * that only needs "has a fresh pass landed?" compares against its own copy.
 */
uint32_t he36_adc_passes(void)
{
#ifdef HE36_FAST_SCAN
    const uint32_t flags = HE36_DMA1->INTFR & (HE36_DMA_INTFR_HT1 | HE36_DMA_INTFR_TC1);
    if (flags) {
        HE36_DMA1->INTFCR = flags;
        s_passes += (flags & HE36_DMA_INTFR_HT1 ? 1u : 0u) +
                    (flags & HE36_DMA_INTFR_TC1 ? 1u : 0u);
    }
#else
    if ((HE36_DMA1->INTFR & HE36_DMA_INTFR_TC1) != 0u) {
        HE36_DMA1->INTFCR = HE36_DMA_INTFCR_CTC1 | HE36_DMA_INTFCR_CGIF1;
        s_passes++;
    }
#endif
    return s_passes;
}

#ifdef HE36_FAST_SCAN
#ifndef HE36_RGB_EFFECTS
uint32_t he36_adc_pass_age_us(void)
{
    const uint32_t left = HE36_DMA1_CH1->CNTR;
    const uint32_t pass_left = left > s_count ? left - s_count : left;
    /* 54 ADC clocks per rank at 18 MHz; include the rank still converting. */
#ifdef HE36_FOUNDATION_APP
    return ((s_count - pass_left + 1u) * 26u + 17u) / 18u;
#else
    return (s_count - pass_left + 1u) * 3u;
#endif
}
#endif

#ifdef HE36_RGB_EFFECTS
int he36_adc_copy_settled_pass(uint16_t *destination, uint32_t selected_at, uint32_t settle)
#else
int he36_adc_copy_last_pass(uint16_t *destination)
#endif
{
#ifdef HE36_RGB_EFFECTS
    const uint32_t elapsed = HE36_SYSTICK->CNT_L - selected_at;
#endif
    const uint32_t before = HE36_DMA1_CH1->CNTR;
    if (!before || before > 2u * s_count) {
        return 0;
    }
#ifdef HE36_RGB_EFFECTS
    const unsigned remaining = before > s_count ? before - s_count : before;
    if (!he36_adc_pass_settled(elapsed, settle, s_count, remaining)) {
        return 0;
    }
#endif
    const unsigned offset = before > s_count ? s_count : 0u;
    for (unsigned i = 0; i < s_count; ++i) {
        destination[i] = s_buffer[offset + i];
    }
    const uint32_t after = HE36_DMA1_CH1->CNTR;
    const uint32_t boundary = HE36_DMA1->INTFR & (HE36_DMA_INTFR_HT1 | HE36_DMA_INTFR_TC1);
    return !boundary && after && after <= before &&
           (after > s_count) == (before > s_count);
}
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
    HE36_ADC1->CTLR2 &= ~(HE36_ADC_CTLR2_SWSTART | HE36_ADC_CTLR2_ADON);
    HE36_DMA1_CH1->CFGR &= ~HE36_DMA_CFGR_EN;
    s_running = 0;
}

int he36_adc_running(void) { return s_running; }
uint32_t he36_adc_errors_live(void) { return s_errors; }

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
