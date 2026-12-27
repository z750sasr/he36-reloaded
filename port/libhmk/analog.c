/*
 * HE36 Reloaded - libhmk hardware port for the HE36 (CH32V305RBT6).
 *
 * This program is free software: you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free Software
 * Foundation, either version 3 of the License, or (at your option) any later
 * version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE. See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program. If not, see <https://www.gnu.org/licenses/>.
 */
#include "hardware/hardware.h"

#include "eeconfig.h"
#include "he36_led_config.h"
#include "he36_usb_polling.h"
#include "he36_analog.h"
#include "layout.h"
#include "matrix.h"
#include "he36_platform.h"
#include "he36_adc.h"
#include "he36_mailbox.h"
#include "he36_iwdg.h"
#include "he36_sensor.h"
#ifdef HE36_PER_KEY_CALIBRATION
#include "he36_calibration.h"
#endif
#ifdef HE36_SCAN_DIAGNOSTICS
#include "he36_scan_telemetry.h"
#include "he36_regs.h"
#endif
#ifdef HE36_PERSISTENT_SETTINGS
#include "he36_settings.h"
#endif
#include "he36_usb_hs.h"
#include "he36_usb_session.h"

#include "tusb.h"
#include "he36_sensor_map.h"
#include "he36_led_strip.h"

/*
 * HE36 analog front end.
 *
 * The board does not use a binary-coded multiplexer. It has three Hall sensor
 * banks with one-hot, active-low enables (PC13, PC14, PB10) and twelve shared
 * ADC lines. libhmk's contract is phrased in terms of a multiplexer select code
 * with build-time combination of "(code >> pin) & 1", so this port keeps the
 * code abstraction but uses it as a row index only: code 1 enables bank 0,
 * code 2 bank 1 and code 4 bank 2. Codes 0, 3, 5, 6 and 7 are never generated,
 * because they would enable no bank or more than one, and two enabled banks
 * would parallel two sensor columns onto the same ADC input.
 *
 * The actual bank switching lives in bsp/he36/sensor.c; this file is the
 * adapter that exposes defensively published samples in libhmk's key order.
 */

_Static_assert(NUM_KEYS == HE36_KEY_COUNT, "NUM_KEYS does not match the HE36 key map");
_Static_assert(ADC_NUM_CHANNELS == HE36_COLUMN_COUNT, "ADC_NUM_CHANNELS does not match the board");
_Static_assert(ADC_NUM_MUX_INPUTS == HE36_COLUMN_COUNT,
               "ADC_NUM_MUX_INPUTS does not match the board");
_Static_assert(ADC_NUM_MUX_SELECT_PINS == HE36_BANK_COUNT,
               "ADC_NUM_MUX_SELECT_PINS does not match the three bank enables");
_Static_assert(ADC_RESOLUTION == 12, "the CH32V305 ADC is 12-bit");
_Static_assert(NUM_LAYERS == 1u + HE36_FN_LAYERS, "Layer RGB must cover the keymap");

static const uint16_t mux_input_matrix[][ADC_NUM_MUX_INPUTS] = ADC_MUX_INPUT_MATRIX;
static const uint8_t mux_channels[ADC_NUM_MUX_INPUTS] = ADC_MUX_INPUT_CHANNELS;

_Static_assert(M_ARRAY_SIZE(mux_input_matrix) == (1 << ADC_NUM_MUX_SELECT_PINS),
               "ADC_MUX_INPUT_MATRIX must have one row per select code");

#ifndef HE36_RGB_EFFECTS
static volatile uint16_t adc_values[NUM_KEYS];
#endif
#if HE36_RGB_DIAGNOSTIC || !defined(HE36_RGB_SMOOTH_30FPS)
static uint32_t s_last_led_refresh_ms;
#endif
static uint32_t s_last_mailbox_ms;
static int s_usb_pump_installed;
static int s_usb_session_started;
static int s_sensor_failed;
static uint32_t s_iwdg_retry_ms;
static uint32_t s_scan_window_ms;
static uint32_t s_scan_window_seq;
static uint32_t s_scan_hz;

void he36_scan_stats_command(uint8_t response[64])
{
    const uint32_t errors = g_he36_scan.errors;
    memset(response, 0, 64);
    response[0] = HE36_COMMAND_SCAN_STATS;
    memcpy(response + 1u, &s_scan_hz, sizeof(s_scan_hz));
    memcpy(response + 5u, &errors, sizeof(errors));
#if defined(HE36_RGB_EFFECTS) && !defined(HE36_SEVEN_PROFILES)
    response[9] = eeconfig->current_profile == HE36_FIFTH_PROFILE && he36_saved_fifth_profile;
#endif
}

#ifdef HE36_FOUNDATION_APP
#ifdef HE36_SCAN_DIAGNOSTICS
_Static_assert(sizeof(he36_scan_perf_t) == 48u, "scan diagnostic response layout changed");
#endif

void he36_scan_diagnostics_command(uint8_t response[64])
{
    memset(response, 0, 64);
    response[0] = HE36_COMMAND_SCAN_DIAGNOSTICS;
    response[1] = 1u; /* response layout version */
    response[2] = he36_sensor_active_sample_code();
    const uint16_t settle_us = he36_sensor_active_settle_us();
    memcpy(response + 3u, &settle_us, sizeof(settle_us));
    const uint32_t adc_hz = he36_adc_clock_hz();
    const uint32_t tick_hz = he36_tick_hz();
    memcpy(response + 5u, &adc_hz, sizeof(adc_hz));
    memcpy(response + 9u, &tick_hz, sizeof(tick_hz));
#ifdef HE36_SCAN_DIAGNOSTICS
    memcpy(response + 13u, &g_he36_scan_perf, sizeof(g_he36_scan_perf));
#endif
    response[61] = he36_sensor_processing_available() ? 0u : 1u;
#ifdef HE36_FAST_SCAN
    response[62] = 1u;
#endif
#ifdef HE36_SCAN_DIAGNOSTICS
    response[63] = 1u; /* Bit 0: essential counters, as on existing firmware. */
#if !HE36_SCAN_POLL_PROFILING
    response[63] |= 2u; /* Bit 1: polling counters and gaps are unavailable. */
#endif
#endif
    /* Saved tuning is returned separately by the read-only 0x9E query. */
}

#ifdef HE36_SCAN_DIAGNOSTICS
void he36_scan_telemetry_command(const uint8_t request[64], uint8_t response[64])
{
    uint32_t words[15] = {0};
    const uint8_t page = request[1];
#ifdef HE36_ADC_DMA_IRQ_SCAN
    /* One coherent page even if acquisition is running in the DMA ISR. */
    uint32_t irq;
    const uint32_t irq_mask = 0x88u;
    __asm__ volatile("csrrc %0,0x800,%1" : "=r"(irq) : "r"(irq_mask) : "memory");
#endif
    switch (page) {
    case 0:
#ifdef HE36_ADC_TIMER_TRIGGERED
#ifdef HE36_ADC_DMA_IRQ_SCAN
        words[0] = 2u;
#else
        words[0] = 1u;
#endif
        words[1] = he36_adc_trigger_hz();
        words[2] = he36_adc_timer_clock_hz();
        words[3] = HE36_TIM4->PSC;
        words[4] = HE36_TIM4->ATRLR;
        words[5] = HE36_TIM4->CH4CVR;
        words[6] = HE36_TIM4->CTLR1;
        words[7] = HE36_TIM4->CHCTLR2;
        words[8] = HE36_TIM4->CCER;
#endif
        words[9] = HE36_ADC1->CTLR1;
        words[10] = HE36_ADC1->CTLR2;
        words[11] = g_he36_scan.errors;
        words[12] = he36_adc_errors_live();
        words[13] = he36_tick_hz();
        words[14] = g_he36_scan_counters.bank_target_overruns;
        break;
    case 1:
        words[0] = HE36_SYSTICK->CNT_L;
        /* The first fourteen counters occupy the rest of this page. */
        memcpy(words + 1, &g_he36_scan_counters, 14u * sizeof(uint32_t));
        words[12] += g_he36_scan_counters.consumer_resync_drops;
        break;
    case 2:
    case 3:
    case 4: {
#if HE36_DETAILED_PERF_TIMING
        /* Five count/total/max triples per page, with zero padding on page 4. */
        const size_t offset = (page - 2u) * sizeof(words);
        const size_t left = sizeof(g_he36_scan_timings) - offset;
        memcpy(words, (const uint8_t *)&g_he36_scan_timings + offset,
               left < sizeof(words) ? left : sizeof(words));
#endif
        if (page == 4u) {
            words[3] = g_he36_scan_counters.settings_pauses;
#ifdef HE36_ADC_DMA_IRQ_SCAN
            words[4] = irq;
            words[5] = (HE36_PFIC->ISR[HE36_IRQ_DMA1_CH1 >> 5] >>
                        (HE36_IRQ_DMA1_CH1 & 31u)) & 1u;
#endif
        }
        break;
    }
    case 5: {
        const he36_adc_failure_record_t *first = he36_adc_failure_get();
        if (first != NULL) {
            words[0] = first->reason;
            words[1] = first->completed_banks;
            words[2] = first->dma_intfr;
            words[3] = first->dma_cntr;
            words[4] = first->dma_cfgr;
            words[5] = first->tim4_intfr;
        }
        words[6] = HE36_DMA1->INTFR & 0x0fu;
        words[7] = HE36_DMA1_CH1->CNTR;
        words[8] = HE36_DMA1_CH1->CFGR;
        const unsigned dma = HE36_IRQ_DMA1_CH1;
        const unsigned usb = HE36_IRQ_USBHS;
        const uint32_t dma_line = 1u << (dma & 31u);
        const uint32_t usb_line = 1u << (usb & 31u);
        words[9] = (HE36_PFIC->ISR[dma >> 5] & dma_line) != 0u;
        words[10] = (HE36_PFIC->IPR[dma >> 5] & dma_line) != 0u;
        words[11] = (HE36_PFIC->IACTR[dma >> 5] & dma_line) != 0u;
        words[12] = HE36_PFIC->IPRIOR[dma];
        words[13] = (HE36_PFIC->IACTR[usb >> 5] & usb_line) != 0u;
        words[14] = HE36_PFIC->IPRIOR[usb];
        break;
    }
    default: break;
    }
#ifdef HE36_ADC_DMA_IRQ_SCAN
    __asm__ volatile("csrs 0x800,%0" :: "r"(irq & irq_mask) : "memory");
#endif
    response[0] = HE36_COMMAND_SCAN_TELEMETRY;
    response[1] = 1u;
    response[2] = page;
    response[3] = page <= 5u ? 0u : 1u;
    memcpy(response + 4, words, sizeof(words));
}
#endif
#endif

#define HE36_LIBHMK_LED_REFRESH_MS 2000u

/* Bring-up allowance for one full bank pass; a bank takes about a millisecond. */
#define HE36_ANALOG_START_MS 100u

/*
 * Fail closed: if the generated configuration and the verified wiring tables
 * ever disagree, the keyboard must not report keys from the wrong columns.
 */
static void analog_verify_config(void)
{
    for (unsigned i = 0; i < ADC_NUM_MUX_INPUTS; i++) {
        if (mux_channels[i] != he36_scan_channels[i]) {
            board_error_handler();
        }
    }
    for (unsigned code = 0; code < M_ARRAY_SIZE(mux_input_matrix); code++) {
        for (unsigned i = 0; i < ADC_NUM_MUX_INPUTS; i++) {
            if (mux_input_matrix[code][i] != he36_mux_matrix[code][i]) {
                board_error_handler();
            }
        }
    }
#ifdef HE36_RGB_EFFECTS
    for (unsigned bank = 0; bank < HE36_BANK_COUNT; ++bank) {
        for (unsigned slot = 0; slot < HE36_COLUMN_COUNT; ++slot) {
            if (mux_input_matrix[he36_bank_select_code[bank]][slot] !=
                bank * HE36_COLUMN_COUNT + slot + 1u) {
                board_error_handler();
            }
        }
    }
#endif
}

static void analog_publish(void);
void he36_analog_scan(void)
{
    const uint32_t errors = g_he36_scan.errors;
    const int result = he36_sensor_poll();
#ifdef HE36_PER_KEY_CALIBRATION
    if (g_he36_scan.errors != errors || (result < 0 && !s_sensor_failed))
        he36_cal_discontinue();
#endif
    if (g_he36_scan.errors != errors && result >= 0) {
        layout_release_inputs();
    }
    if (result == 1) {
#if defined(HE36_SCAN_DIAGNOSTICS) && defined(HE36_RGB_EFFECTS) && HE36_DETAILED_PERF_TIMING
        const uint32_t start = HE36_SYSTICK->CNT_L;
#endif
        analog_publish();
#if defined(HE36_SCAN_DIAGNOSTICS) && defined(HE36_RGB_EFFECTS)
        g_he36_scan_counters.processed_banks++;
        if (he36_sensor_last_bank() == HE36_BANK_COUNT - 1u) {
            g_he36_scan_counters.processed_matrices++;
        }
#if HE36_DETAILED_PERF_TIMING
        he36_scan_timing_add(&g_he36_scan_timings.foreground_processing,
                             HE36_SYSTICK->CNT_L - start);
#endif
#endif
    } else if (result < 0 && !s_sensor_failed) {
        s_sensor_failed = 1;
        layout_input_fault();
#ifdef HE36_USB_REMOTE_WAKEUP
        he36_usb_wake_input_invalidated();
#endif
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 4
        he36_lighting_clear_held();
#endif
        he36_mailbox_log(&g_he36_mailbox, "analog: ADC acquisition failed");
    }
}

static void analog_publish(void)
{
    const uint8_t bank = he36_sensor_last_bank();

    if (bank >= HE36_BANK_COUNT) {
        return;
    }

#ifdef HE36_RGB_EFFECTS
#ifdef HE36_PER_KEY_CALIBRATION
    if (!he36_cal_bank(he36_sensor_last_generation()))
        return;
#endif
    const unsigned first = bank * HE36_COLUMN_COUNT;
    matrix_scan_bank(first, HE36_COLUMN_COUNT);
#else
    const uint8_t code = he36_bank_select_code[bank];
    const uint16_t *raw = &g_he36_scan.raw[bank * HE36_COLUMN_COUNT];

    for (unsigned i = 0; i < ADC_NUM_MUX_INPUTS; i++) {
        const uint16_t key = mux_input_matrix[code][i];

        if (key != 0u && key <= NUM_KEYS) {
            adc_values[key - 1] = raw[i];
        }
    }
#endif
}

void analog_init(void)
{
    g_he36_mailbox.boot_stage = 4u;

#if defined(HE36_RGB_EFFECTS) && defined(HE36_PERSISTENT_SETTINGS)
    he36_adc_tuning_init();
#endif
#ifndef HE36_RGB_EFFECTS
    for (unsigned i = 0; i < NUM_KEYS; i++) {
        adc_values[i] = 0u;
    }
#endif

#ifdef HE36_DIAGNOSTIC_FIXED_ADC_TUNING
    /* Keep saved 0x9E values intact while applying this image's explicit
     * experimental point; 0x9F reports the active rather than saved tuning. */
    const he36_adc_tuning_t tuning = he36_adc_tuning_fixed_diagnostic();
#else
    const he36_adc_tuning_t tuning = he36_adc_tuning_get();
#endif
    if (!he36_sensor_tuning_valid(tuning.sample_code, tuning.settle_us)) {
        he36_board_error_handler("analog: invalid ADC tuning; range 0-7/1-500us");
    }
    he36_adc_failure_clear();
    s_sensor_failed = 0;
    if (he36_sensor_init(tuning.sample_code, tuning.settle_us) != 0) {
        s_sensor_failed = 1;
        he36_mailbox_log(&g_he36_mailbox, "analog: sensor init failed");
    }
#ifdef HE36_PER_KEY_CALIBRATION
    /* Serialize wiring explicitly so signatures cannot depend on padding. */
    uint8_t wiring[HE36_COLUMN_COUNT + 2u * HE36_BANK_COUNT + 2u];
    for (unsigned rank = 0; rank < HE36_COLUMN_COUNT; ++rank)
        wiring[rank] = he36_scan_channels[rank];
    for (unsigned bank = 0; bank < HE36_BANK_COUNT; ++bank) {
        wiring[HE36_COLUMN_COUNT + 2u * bank] = (uint8_t)he36_bank_pins[bank].port;
        wiring[HE36_COLUMN_COUNT + 2u * bank + 1u] = he36_bank_pins[bank].pin;
    }
    wiring[sizeof(wiring) - 2u] = ADC_RESOLUTION;
    wiring[sizeof(wiring) - 1u] = 1u; /* Inverted logical coordinate. */
    const uint32_t clock = he36_adc_clock_hz();
    const uint8_t sample_config[] = {tuning.sample_code, (uint8_t)tuning.settle_us,
        (uint8_t)(tuning.settle_us >> 8), (uint8_t)clock, (uint8_t)(clock >> 8),
        (uint8_t)(clock >> 16), (uint8_t)(clock >> 24)};
    he36_cal_init(eeconfig->calibration.initial_rest_value,
                  eeconfig->calibration.initial_bottom_out_threshold,
                  eeconfig->bottom_out_threshold,
                  he36_crc32(wiring, sizeof(wiring)),
                  he36_crc32(sample_config, sizeof(sample_config)), he36_millis());
#endif
    g_he36_mailbox.boot_stage = 5u;
    analog_verify_config();

    /*
     * The contract: every key holds a fresh sample before analog_init returns.
     * The sensor poll is non-blocking, so this waits on the clock rather than
     * on an iteration count - a fixed number of polls completes in microseconds
     * and would declare failure before the first bank has even finished
     * converting (measured: the first boot of this image parked here).
     */
    const uint32_t start_ms = he36_millis();

    while (g_he36_scan.seq == 0u && !s_sensor_failed) {
        if ((uint32_t)(he36_millis() - start_ms) > HE36_ANALOG_START_MS) {
            he36_adc_failure_report(HE36_ADC_FAIL_ANALOG_START_TIMEOUT);
            s_sensor_failed = 1;
            he36_mailbox_log(&g_he36_mailbox, "analog: no sample in 100 ms");
            break;
        }
        he36_analog_scan();
    }
    if (s_sensor_failed) {
        layout_input_fault();
    }
    he36_usb_polling_init();
    s_scan_window_ms = he36_millis();
    s_scan_window_seq = g_he36_scan.seq;
    he36_led_config_init(eeconfig->current_profile);
    g_he36_mailbox.boot_stage = 6u;
}

/*
 * USB service hook.
 *
 * The CH32V305 USBHS controller on this board cannot be relied on to raise
 * IRQn 85 more than once per bus event (measured during bring-up; see the note
 * in platform/ch32v305/usb_hs.c), so the proven images drive TinyUSB's
 * dcd_int_handler() from the main loop instead. libhmk's main() only calls
 * tud_task() - there is no polling hook in its contract - and analog_task() is
 * the one function that loop calls on every iteration, so the service call
 * lives here rather than in a forked libhmk.
 *
 * Ordering matters more than it looks. main() calls analog_init() and
 * matrix_init() - which recalibrates every key and calls analog_task() for
 * seconds - BEFORE tud_init(). Nothing is attached by this service until
 * TinyUSB reports that the device stack is up; recovery state then starts from
 * the controller frame value at that point.
 */
static void he36_usb_service(void)
{
    /* Boot breadcrumbs, kept across a fault restart: they say whether main()
     * ever reached matrix_init() (which calls this) and tud_init(). */
    static uint32_t s_first_ms;
    static int s_stage_logged;

    if (s_stage_logged == 0) {
        s_first_ms = he36_millis();
        g_he36_mailbox.boot_stage = 7u;
        s_stage_logged = 1;
    }
    if (tusb_inited() == false) {
        if ((uint32_t)(he36_millis() - s_first_ms) > 2000u) {
            g_he36_mailbox.boot_stage = 8u;
        }
        return;
    }

    if (s_usb_pump_installed == 0) {
        /* Pump remains available to bounded platform waits; RGB is asynchronous. */
        he36_pump_set(he36_usbhs_poll);
        s_usb_pump_installed = 1;
    }

    if (s_usb_session_started == 0) {
        g_he36_mailbox.boot_stage = 9u;
        /* dcd_init() has run by now and cleared CONTROL, which is where the
         * pull-up lives, so the connection is made after it, not before. */
        he36_usbhs_pullup(1);
        he36_usb_session_begin((uint8_t)(g_he36_mailbox.boot_reboots & 0xFFu));
        s_usb_session_started = 1;
        return;
    }

    he36_usbhs_poll();
    he36_usb_session_poll();
}

static void he36_mailbox_publish(uint32_t now)
{
    he36_usb_session_stats_t stats;
    uint32_t usbhs[8];

    if ((uint32_t)(now - s_last_mailbox_ms) < 250u) {
        return;
    }
    s_last_mailbox_ms = now;

    he36_usb_session_stats(&stats);
    g_he36_mailbox.usb[0] = stats.reattaches;
    g_he36_mailbox.usb[1] = stats.rebuilds;
    g_he36_mailbox.usb[2] = stats.reboots;
    g_he36_mailbox.usb[3] = stats.longest_gap_ms;

    /* Keep the same mailbox view as he36_kbd so read_state.py can compare
     * controller state without special cases for this image. */
    he36_usbhs_snapshot(usbhs);
    g_he36_mailbox.usbhs[0] = usbhs[1];
    g_he36_mailbox.usbhs[1] = usbhs[2];
    g_he36_mailbox.usbhs[2] = usbhs[3];
    g_he36_mailbox.usbhs[3] = usbhs[7];

    g_he36_mailbox.boot_actions =
        (g_he36_mailbox.boot_actions & 0xFC000000u)
        | (stats.boot_reattaches > 255u ? 255u : stats.boot_reattaches)
        | ((stats.boot_rebuilds > 255u ? 255u : stats.boot_rebuilds) << 8)
        | ((stats.reboots > 255u ? 255u : stats.reboots) << 16);
    g_he36_mailbox.heartbeat++;
    g_he36_mailbox.reserved[0] = tud_mounted() ? 1u : 0u;
    g_he36_mailbox.reserved[1] = he36_led_frames();
    he36_mailbox_update();
}

void analog_task(void)
{
    if (he36_iwdg_timeout_ms() == 0u) {
        uint32_t const now = he36_millis();
        if ((uint32_t)(now - s_iwdg_retry_ms) >= 1000u) {
            s_iwdg_retry_ms = now;
            if (he36_iwdg_start(8000u) == 0) {
                g_he36_mailbox.boot_actions |= 1u << 24;
                he36_mailbox_log(&g_he36_mailbox, "watchdog armed late");
            }
        }
    }

#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 5
    he36_usb_session_set_lamp(he36_lighting_lamp_enabled());
#endif
    he36_usb_service();
#ifdef HE36_RGB_EFFECTS
    if (!s_sensor_failed) {
        he36_analog_scan();
    }
#endif
    uint32_t now = he36_millis();
#ifdef HE36_PERSISTENT_SETTINGS
    if (he36_settings_task_at(now))
        now = he36_millis();
#endif
    /* The application requests an 8-second watchdog. Reuse the foreground
     * timestamp and keep the feed window small relative to the active reload. */
    static uint32_t last_feed_ms;
    const uint32_t timeout_ms = he36_iwdg_timeout_ms();
    if (timeout_ms != 0u &&
        now - last_feed_ms >= (timeout_ms < 200u ? timeout_ms / 4u : 50u)) {
        he36_iwdg_feed();
        last_feed_ms = now;
    }
    he36_mailbox_publish(now);
    /* Leave the idle deadline and per-zone masks to the lighting task. */
    const bool usb_active = tud_mounted() && !tud_suspended();
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 5
    he36_led_set_power(he36_lighting_update_power(
        usb_active && !he36_usb_session_lamp_silent()));
#else
    he36_led_set_power(usb_active);
#endif
#ifndef HE36_DIAGNOSTIC_SKIP_RGB_RENDER
    he36_led_config_task_at(eeconfig->current_profile, layout_get_current_layer(), now);
#endif

    const uint32_t scan_elapsed = now - s_scan_window_ms;
    if (scan_elapsed >= 1000u) {
        const uint32_t sequence = g_he36_scan.seq;
        s_scan_hz = (sequence - s_scan_window_seq) * 1000u / scan_elapsed;
        s_scan_window_seq = sequence;
        s_scan_window_ms = now;
    }
#if HE36_RGB_DIAGNOSTIC
    static uint32_t diagnostic_step;
    if ((uint32_t)(now - s_last_led_refresh_ms) >= 500u) {
        he36_led_rgb_t keys[HE36_LED_KEY_COUNT];
        he36_led_rgb_t bar[HE36_LED_BAR_COUNT];
        s_last_led_refresh_ms = now;
        he36_led_diagnostic_frame(diagnostic_step++, keys, bar);
        he36_led_set_keys(keys, HE36_LED_KEY_COUNT);
        he36_led_set_bar(bar, HE36_LED_BAR_COUNT);
        he36_led_show();
    }
#elif !defined(HE36_RGB_SMOOTH_30FPS)
    if ((uint32_t)(now - s_last_led_refresh_ms) >= HE36_LIBHMK_LED_REFRESH_MS) {
        s_last_led_refresh_ms = now;
        he36_led_show(); /* unchanged idle keys / solid-red bar, queued only */
    }
#endif
    he36_led_poll();

#ifndef HE36_RGB_EFFECTS
    /* One bank per call: publish only when the sensor driver completed a new
     * bank; a zero return means the current DMA pass is still in flight. */
    if (!s_sensor_failed) {
        he36_analog_scan();
    }
#endif
}

uint16_t analog_read(uint8_t key)
{
#ifdef HE36_RGB_EFFECTS
    /* Matrix processing runs after bank and calibration generation validation.
     * This array is published by foreground; IRQ and DMA own other buffers. */
    return (key < NUM_KEYS) ? g_he36_scan.raw[key] : 0u;
#else
    return (key < NUM_KEYS) ? adc_values[key] : 0u;
#endif
}
