/*
 * HE36 Reloaded - Hall sensor bank scanning (CH32V305).
 */
#include "he36_sensor.h"

#include "he36_adc.h"
#include "he36_platform.h"
#include "he36_regs.h"

/*
 * Placed at HE36_SCAN_ADDR by the linker so a debugger can dump it without
 * symbols. It is not preserved across boots: he36_sensor_init() clears it, so
 * a block that was never re-initialised is visibly stale rather than wrong.
 */
he36_scan_block_t g_he36_scan __attribute__((section(".noinit.he36_scan"), aligned(4)));

#ifdef HE36_FAST_SCAN
static volatile uint16_t s_dma[2u * HE36_COLUMN_COUNT];
#else
static volatile uint16_t s_dma[HE36_COLUMN_COUNT];
#endif
static unsigned s_bank;
static int s_running;
static int s_baseline_valid;
static uint8_t s_last_bank = 0xFFu;

/* Pass bookkeeping for the free-running converter. */
static uint64_t s_filter_init;   /* per key: the filter holds a real sample      */
static uint32_t s_seen_passes;   /* passes already consumed                       */
#ifndef HE36_RGB_EFFECTS
static int s_flush;              /* 1: discard passes until the new bank settled   */
#endif
static uint32_t s_select_at;     /* time of the most recent bank change            */
static uint32_t s_pass_at;       /* time of the most recent completed pass         */
#ifdef HE36_FOUNDATION_APP
static uint32_t s_ticks_per_us;
#endif

static inline uint32_t scan_now(void)
{
#ifdef HE36_FOUNDATION_APP
    return HE36_SYSTICK->CNT_L;
#else
    return (uint32_t)he36_micros();
#endif
}

static inline uint32_t scan_time(uint32_t microseconds)
{
#ifdef HE36_FOUNDATION_APP
    return microseconds * s_ticks_per_us;
#else
    return microseconds;
#endif
}


/*
 * The settle wait is applied as "no boundary counts before SETTLE_US has
 * elapsed since the bank change", so a bank change that lands just before a
 * pass boundary cannot smuggle half-settled samples into the published pass.
 */

static he36_gpio_regs_t *port_regs(char port)
{
    switch (port) {
    case 'A': return HE36_GPIOA;
    case 'B': return HE36_GPIOB;
    case 'C': return HE36_GPIOC;
    default: return HE36_GPIOD;
    }
}

/*
 * Drive every bank enable high (inactive). Called before enabling any bank so
 * the previously selected bank is always released first, as the OEM firmware
 * does: two enabled banks would parallel two sensor columns.
 */
static void banks_disable_all(void)
{
    for (unsigned i = 0; i < HE36_BANK_COUNT; i++) {
        he36_gpio_regs_t *g = port_regs(he36_bank_pins[i].port);

        he36_gpio_write(g, 1u << he36_bank_pins[i].pin, 1u << he36_bank_pins[i].pin);
    }
}

/* Select one bank: all off, then the active-low line of that bank low. */
static void bank_select(unsigned bank)
{
    banks_disable_all();
    if (bank < HE36_BANK_COUNT) {
        he36_gpio_regs_t *g = port_regs(he36_bank_pins[bank].port);
        uint32_t mask = 1u << he36_bank_pins[bank].pin;

        he36_gpio_write(g, mask, 0u); /* 0 = enabled (active low) */
    }
}

static void publish_bank(unsigned bank, const volatile uint16_t *samples)
{
    for (unsigned slot = 0; slot < HE36_COLUMN_COUNT; slot++) {
        unsigned key = bank * HE36_COLUMN_COUNT + slot;
        uint16_t raw = samples[slot];

        g_he36_scan.raw[key] = raw;
        if (g_he36_scan.baseline[key] != 0u) {
            /*
             * Rest tracking. The Hall outputs drift with temperature (measured:
             * ~65 counts over the first seconds after a cold power-on, i.e.
             * small but well above sensor noise), so a baseline captured once
             * at boot would slowly turn into false presses. A key that is
             * within the tracking band is at rest by definition, so its
             * reference is pulled towards the live value by 1/64 per pass.
             */
            int32_t delta = (int32_t)raw - (int32_t)g_he36_scan.baseline[key];

            if (delta > -(int32_t)HE36_SENSOR_TRACK_BAND &&
                delta < (int32_t)HE36_SENSOR_TRACK_BAND) {
                /* 1/16 per pass with a minimum step of one count, so the
                 * residual settles to zero instead of stalling at the
                 * truncation step of the division. */
                int32_t step = delta / 16;

                if (step == 0 && delta != 0) {
                    step = (delta > 0) ? 1 : -1;
                }
                g_he36_scan.baseline[key] =
                    (uint16_t)((int32_t)g_he36_scan.baseline[key] + step);
            }
        }
        if ((s_filter_init & (1ull << key)) == 0ull) {
            /* First sample for this key: seed the filter instead of decaying
             * towards it from zero, or the power-on baseline would be a
             * fraction of the real rest value and every key would read as
             * pressed. */
            g_he36_scan.filtered[key] = raw;
            s_filter_init |= 1ull << key;
        } else {
            g_he36_scan.filtered[key] = he36_smooth_u16(g_he36_scan.filtered[key], raw);
        }
    }
    g_he36_scan.banks++;
    g_he36_scan.stage = HE36_STAGE_SCANNING;
    s_last_bank = (uint8_t)bank;
}

int he36_sensor_init(void)
{
    g_he36_scan.magic = HE36_SCAN_MAGIC;
    g_he36_scan.seq = 0u;
    g_he36_scan.banks = 0u;
    g_he36_scan.errors = 0u;
    g_he36_scan.stage = HE36_STAGE_INIT;
    for (unsigned i = 0; i < HE36_KEY_COUNT; i++) {
        g_he36_scan.raw[i] = 0u;
        g_he36_scan.filtered[i] = 0u;
        g_he36_scan.baseline[i] = 0u;
    }
    s_bank = 0u;
    s_running = 0;
    s_baseline_valid = 0;
    s_last_bank = 0xFFu;
    s_filter_init = 0ull;

    /* Bank enables: push-pull outputs, all inactive before anything else. */
    for (unsigned i = 0; i < HE36_BANK_COUNT; i++) {
        he36_gpio_regs_t *g = port_regs(he36_bank_pins[i].port);

        he36_gpio_clock(g);
        he36_gpio_config(g, he36_bank_pins[i].pin, HE36_GPIO_OUT_PP_50);
    }
    banks_disable_all();
    g_he36_scan.stage = HE36_STAGE_BANKS;

    if (he36_adc_init(he36_scan_channels, HE36_COLUMN_COUNT, s_dma) != 0) {
        g_he36_scan.stage = HE36_STAGE_ADC_FAILED;
        return -1;
    }

#ifdef HE36_FOUNDATION_APP
    s_ticks_per_us = he36_clock_hz() / 8000000u;
    if (!s_ticks_per_us) {
        return -1;
    }
#endif
    bank_select(s_bank);
    he36_delay_us(HE36_SENSOR_SETTLE_US);
    g_he36_scan.stage = HE36_STAGE_ADC;
    he36_adc_start();
    s_seen_passes = he36_adc_passes();
    s_select_at = scan_now();
    s_pass_at = s_select_at;
#ifndef HE36_RGB_EFFECTS
    s_flush = 1;
#endif
    g_he36_scan.stage = HE36_STAGE_CONVERTING;
    s_running = 1;
    return 0;
}

int he36_sensor_poll(void)
{
    if (!s_running) {
        return -1;
    }

    uint32_t passes = he36_adc_passes();
    uint32_t now = scan_now();

    if (passes == s_seen_passes) {
        /* Nothing new: the free run may have died, which is worth counting. */
        if ((uint32_t)(now - s_pass_at) > scan_time(HE36_SENSOR_STALL_US)) {
            g_he36_scan.errors++;
            s_pass_at = now;
            he36_adc_stop();
            he36_adc_start();
            s_seen_passes = he36_adc_passes();
            s_select_at = now;
#ifndef HE36_RGB_EFFECTS
            s_flush = 1;
#endif
        }
        return 0;
    }
    s_seen_passes = passes;
    s_pass_at = now;

#ifndef HE36_RGB_EFFECTS
    if (s_flush != 0) {
        /* The pass that just ended still mixed both banks; keep discarding
         * until the settle window has passed as well. */
        uint32_t settle_limit = HE36_SENSOR_SETTLE_US;
#ifdef HE36_FAST_SCAN
        /* Account for polling after the DMA boundary instead of assuming
         * that the next pass began at the time we observed completion. */
        settle_limit += he36_adc_pass_age_us();
#endif
        const uint32_t elapsed = now - s_select_at;
        if (elapsed < scan_time(settle_limit)) {
            return 0;
        }
        s_flush = 0;
#ifdef HE36_FOUNDATION_APP
        /* If service was late by another whole ADC pass, its latest
         * completed snapshot was already taken after the settle window. */
        if (elapsed < scan_time(settle_limit + 18u)) {
            return 0;
        }
#else
        return 0;
#endif
    }
#endif

    const unsigned completed_bank = s_bank;
#ifdef HE36_FAST_SCAN
    uint16_t samples[HE36_COLUMN_COUNT];
#ifdef HE36_RGB_EFFECTS
    if (!he36_adc_copy_settled_pass(samples, s_select_at, scan_time(HE36_SENSOR_SETTLE_US))) {
#else
    if (!he36_adc_copy_last_pass(samples)) {
#endif
        return 0;
    }
    /* Switch immediately after taking a coherent snapshot. Processing the
     * completed bank can now overlap settling of the next bank. */
    bank_select((s_bank + 1u) % HE36_BANK_COUNT);
    s_select_at = scan_now();
    publish_bank(completed_bank, samples);
#else
    publish_bank(completed_bank, s_dma);
#endif
    s_bank++;
    if (s_bank >= HE36_BANK_COUNT) {
        s_bank = 0u;
        g_he36_scan.seq++;
        if (!s_baseline_valid) {
            for (unsigned i = 0; i < HE36_KEY_COUNT; i++) {
                g_he36_scan.baseline[i] = g_he36_scan.filtered[i];
            }
            s_baseline_valid = 1;
        }
    }

#ifndef HE36_FAST_SCAN
    bank_select(s_bank);
    s_select_at = now;
#endif
#ifndef HE36_RGB_EFFECTS
    s_flush = 1;
#endif
    return 1;
}

uint16_t he36_sensor_value(uint16_t key)
{
    return (key < HE36_KEY_COUNT) ? g_he36_scan.filtered[key] : 0u;
}

uint8_t he36_sensor_last_bank(void) { return s_last_bank; }

void he36_sensor_rezero(void)
{
    for (unsigned i = 0; i < HE36_KEY_COUNT; i++) {
        g_he36_scan.baseline[i] = g_he36_scan.filtered[i];
    }
    s_baseline_valid = 1;
}

int he36_sensor_baseline_valid(void) { return s_baseline_valid; }
