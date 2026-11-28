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
#ifdef HE36_PERSISTENT_SETTINGS
#include "he36_settings.h"
#endif
#include "he36_platform.h"
#include "he36_mailbox.h"
#include "he36_iwdg.h"
#include "he36_sensor.h"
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
 * adapter that scatters the published bank into libhmk's adc_values[].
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

static volatile uint16_t adc_values[NUM_KEYS];
static uint32_t s_last_led_refresh_ms;
static uint32_t s_last_mailbox_ms;
static int s_usb_pump_installed;
static int s_usb_session_started;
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
#ifdef HE36_RGB_EFFECTS
    response[9] = eeconfig->current_profile == HE36_FIFTH_PROFILE && he36_saved_fifth_profile;
#endif
}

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
    if (he36_sensor_poll() == 1) {
        analog_publish();
    }
}

static void analog_publish(void)
{
    const uint8_t bank = he36_sensor_last_bank();

    if (bank >= HE36_BANK_COUNT) {
        return;
    }

#ifdef HE36_RGB_EFFECTS
    const unsigned first = bank * HE36_COLUMN_COUNT;
    for (unsigned slot = 0; slot < HE36_COLUMN_COUNT; ++slot) {
        adc_values[first + slot] = g_he36_scan.raw[first + slot];
    }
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

    for (unsigned i = 0; i < NUM_KEYS; i++) {
        adc_values[i] = 0u;
    }

    if (he36_sensor_init() != 0) {
        board_error_handler();
    }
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

    while (g_he36_scan.seq == 0u) {
        if ((uint32_t)(he36_millis() - start_ms) > HE36_ANALOG_START_MS) {
            he36_mailbox_log(&g_he36_mailbox, "analog: no sample in 100 ms");
            board_error_handler();
        }
        he36_analog_scan();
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
    } else {
        he36_iwdg_feed();
    }

    he36_usb_service();
#ifdef HE36_RGB_EFFECTS
    he36_analog_scan();
#endif
#ifdef HE36_PERSISTENT_SETTINGS
    he36_settings_task();
#endif
    const uint32_t now = he36_millis();
    he36_mailbox_publish(now);
    he36_led_config_task(eeconfig->current_profile, layout_get_current_layer());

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
#else
    if ((uint32_t)(now - s_last_led_refresh_ms) >= HE36_LIBHMK_LED_REFRESH_MS) {
        s_last_led_refresh_ms = now;
        he36_led_show(); /* unchanged idle keys / solid-red bar, queued only */
    }
#endif
    he36_led_set_power(tud_mounted() && !tud_suspended());
    he36_led_poll();

#ifndef HE36_RGB_EFFECTS
    /* One bank per call: publish only when the sensor driver completed a new
     * bank; a zero return means the current DMA pass is still in flight. */
    he36_analog_scan();
#endif
}

uint16_t analog_read(uint8_t key) { return (key < NUM_KEYS) ? adc_values[key] : 0u; }
