/*
 * HE36 Reloaded - phase 5 image: keyboard core, Hall scan and USB HID.
 *
 * Everything here is measurement-first. The two facts this image cannot know
 * from the OEM image are the Hall polarity and the travel-to-counts scale, so
 * press detection is written against the magnitude of the deviation from the
 * rest reference and the sign of that deviation is recorded instead of assumed.
 * Every key keeps its raw, filtered and rest value in the scan block at
 * 0x20007E00, so one memory dump after a key press measures the real travel
 * and the threshold below can be replaced by a measured number.
 *
 * The loop order is deliberate: USB is serviced, then one bank of Hall sensors
 * is advanced (about 280 us of blocking settle and conversion), then the twelve
 * keys that were just published are evaluated. A full scan is therefore three
 * USB service points, which is well inside a host's tolerance for a device that
 * answers a poll a few hundred microseconds late.
 */
#include <string.h>

#include "he36_adc.h"
#include "he36_board.h"
#include "he36_build.h"
#include "he36_clock_plan.h"
#include "he36_hid_keyboard.h"
#include "he36_hid_vendor.h"
#include "he36_iwdg.h"
#include "he36_keydiag.h"
#include "he36_keylogic.h"
#include "he36_usb_descriptors.h"
#include "he36_led_map.h"
#include "he36_led_strip.h"
#include "he36_mailbox.h"
#include "he36_platform.h"
#include "he36_sensor.h"
#include "he36_sensor_map.h"
#include "he36_usb_hs.h"
#include "he36_usb_session.h"

#include "tusb.h"

/*
 * The actuation thresholds are not defined here. They belong to the transition
 * rules in he36_keylogic.c, next to the host tests that pin their behaviour, and
 * the measurement they came from is D-044: 1172..1349 counts of travel across 35
 * keys, 5..8 counts of rest deviation, 400 to press and 250 to release. This file
 * feeds that unit one travel sample per key per scan and acts on the events it
 * returns, so there is exactly one definition of "pressed" on the board.
 */
/*
 * The rest-noise figure in the diagnostic report is only meaningful once the
 * references have stopped chasing the warm-up drift, so it starts accumulating
 * this long after the first evaluated bank, and only for keys that have never
 * been pressed. It is a bound on the noise floor, not a threshold.
 */
#define HE36_KBD_REST_ARM_MS 2000u

/* The report layout and the feature report must describe the same object. */
_Static_assert(HE36_KEYDIAG_REPORT_LEN == HE36_VDIAG_REPORT_LEN,
               "diagnostic report length differs from the HID feature report");

/* Key updates are rate limited; the separate bar GPIO frame repeats to keep
 * the serial LEDs latched and exercise PB5 instead of SPI1. */
#define HE36_KBD_LED_MIN_MS 40u
#define HE36_KBD_BAR_GPIO_REFRESH_MS 50u
/*
 * Unchanged frames are re-sent at this period. The strips latch the last frame
 * they were clocked, but they forget it when their own supply dips - and the
 * MCU and the strip rail do not power cycle together: the debug link's 3V3
 * keeps the chip running when the keyboard's cable is pulled, so plugging the
 * cable back restores the strip supply with the firmware still in its idle
 * state and dark LEDs until the next key press. Re-sending costs 1.2 ms per
 * interval and makes the lights return on their own.
 */
#define HE36_KBD_LED_IDLE_MS 2000u
/* How long a frame counter that stopped moving means "no host on the cable".
 * One frame is 1 ms at high speed, so this tolerates a stalled host without
 * ever mistaking a suspended-then-resumed port for an unplugged cable. */
#define HE36_KBD_HOST_ACTIVE_MS 100u
#define HE36_KBD_MAILBOX_MS 250u
/*
 * Watchdog timeout, nominal milliseconds (the LSI is an uncalibrated 40 kHz RC,
 * see he36_iwdg.h). Long enough for the slowest legitimate pause - the 200 ms
 * boot flash, a 3.5 ms strip frame, a host that has not been polled for a
 * moment - and short enough that a stalled core is back before an operator
 * reaches the cable. A normal loop iteration is under 5 ms.
 */

/*
 * Every level below is a 0..255 strip byte, scaled by one build knob
 * (HE36_LED_LEVEL, CMakeLists.txt). The strips are the board's largest load -
 * thirty-six addressable LEDs at the idle level draw more than a debug link's
 * 3V3 pin can supply - so a build with the strips off is the bring-up control
 * that separates "the firmware wedged" from "the supply sagged". A scale of 0
 * keeps the LED code running while the strips stay dark.
 */
#ifndef HE36_LED_LEVEL
#define HE36_LED_LEVEL 100
#endif
#define HE36_KBD_SCALE(v) \
    ((uint8_t)(((unsigned)(v) * (unsigned)HE36_LED_LEVEL + 50u) / 100u))

#define HE36_KBD_BRIGHT HE36_KBD_SCALE(200u)
#define HE36_KBD_DIM HE36_KBD_SCALE(24u)
/*
 * 8 s nominal, not 2 s: the SDK's own IWDG statement is the only rate in this
 * tree (32 * 4000 / 3.2 s = 40 kHz) and it is a nominal RC, so a chip whose LSI
 * is fast would reach a 4 s setting at ~1.2 s. The boot path now legitimately
 * contains an HSE probe (up to ~1.1 s at the clock stage, 1 s more at the USB
 * stage), a 150 ms power settle, a 200 ms LED flash and the first sensor
 * calibration - about 2.7 s worst case, which a 4 s setting would not survive
 * at a fast LSI. At 8 s even a 3x LSI (2.6 s to timeout) still clears it, and a
 * real stall is still back within seconds.
 */
#define HE36_KBD_WATCHDOG_MS 8000u
/* Time between power-on and the first LED frame or USB attach. */
#define HE36_KBD_POWER_SETTLE_MS 150u

/*
 * Per-key actuation state. The transition rules live in he36_keylogic.c so they
 * can be tested on the host: `pressed` is owned by that unit and everything that
 * publishes or renders a key reads it from here.
 */
static he36_key_cfg_t s_keycfg[HE36_KEY_COUNT];
static he36_key_rt_t  s_keyrt[HE36_KEY_COUNT];
static uint8_t  s_reported[HE36_HID_REPORT_LEN];
static uint32_t s_press_events;
static uint32_t s_last_key;
static int32_t  s_last_delta;
static uint32_t s_max_delta;
static int      s_sensor_ok;
/*
 * Per-key measurement, for the vendor diagnostic report: the largest deviation
 * each key has ever shown (the travel of that key's magnet, once the operator
 * has pressed it), which keys have been pressed at all, and the largest
 * deviation seen on a key that never has (the rest-noise bound).
 */
static uint16_t s_peak[HE36_KEY_COUNT];
static uint32_t s_ever[2];
static uint16_t s_rest_delta;
static int      s_rest_armed;
static int      s_eval_started;
static uint32_t s_eval_start_ms;
static int      s_host_active;
/* Watchdog state, so a failed first arm is retried instead of forgotten. */
static int      s_iwdg_ok;
static uint32_t s_iwdg_try_ms;

/*
 * Bring-up ladder. `s_stage` holds the last initialisation step that started, so
 * a crash that parks the core in the fault handler still says where it was: the
 * debugger reads the symbol from the ELF and the value names the step. It costs
 * one store and no mailbox layout change; the stages are removed once the image
 * is stable.
 */
static volatile uint32_t s_stage;
/* Every ladder step is also a watchdog feed: the boot path is the one long
 * stretch of code with no loop iteration to kick the counter, and a step that
 * never returns is exactly what the watchdog exists to catch. */
#define kbd_stage(n) ((s_stage = (uint32_t)(n)), \
                      (g_he36_mailbox.boot_stage = (uint32_t)(n)), he36_iwdg_feed())

static void run_selftest(void)
{
    uint32_t detail[4];
    uint32_t status = he36_selftest_run(detail);

    g_he36_mailbox.selftest_status = status;
    for (unsigned i = 0; i < 4u; i++) {
        g_he36_mailbox.selftest_detail[i] = detail[i];
    }
    g_he36_mailbox.seq++;
}

/*
 * Magnitude, not direction. The Hall output may rise or fall as the magnet
 * approaches, and the sign is not a verified board fact, so both polarities
 * are treated as travel and the sign is published for the next measurement.
 */
static void kbd_eval_bank(uint8_t bank)
{
    if (bank >= HE36_BANK_COUNT) {
        return;
    }

    /* Arm the rest-noise window a couple of seconds after the first evaluated
     * bank, which is when the references have caught the warm-up drift. */
    if (s_eval_started == 0) {
        s_eval_started = 1;
        s_eval_start_ms = he36_millis();
        for (unsigned key = 0u; key < HE36_KEY_COUNT; key++) {
            he36_key_cfg_default(&s_keycfg[key]);
            he36_key_rt_reset(&s_keyrt[key]);
        }
    } else if (s_rest_armed == 0
               && (uint32_t)(he36_millis() - s_eval_start_ms) >= HE36_KBD_REST_ARM_MS) {
        s_rest_armed = 1;
    }

    for (unsigned slot = 0u; slot < HE36_COLUMN_COUNT; slot++) {
        unsigned key = bank * HE36_COLUMN_COUNT + slot;
        int32_t delta = (int32_t)g_he36_scan.filtered[key]
                      - (int32_t)g_he36_scan.baseline[key];
        uint32_t magnitude = (delta < 0) ? (uint32_t)(-delta) : (uint32_t)delta;

        if (magnitude > s_max_delta) {
            s_max_delta = magnitude;
        }

        /*
         * Measurement before actuation: the peak is recorded even for a
         * deviation too small to be a press, so the report shows a light touch
         * as well, and the rest bound only counts keys that never moved.
         */
        if (magnitude > (uint32_t)s_peak[key]) {
            s_peak[key] = (uint16_t)(magnitude > 0xFFFFu ? 0xFFFFu : magnitude);
        }
        {
            /* filtered and baseline are 16-bit, so the deviation fits one. */
            uint16_t travel = (uint16_t)(magnitude > 0xFFFFu ? 0xFFFFu : magnitude);
            int event = he36_key_update(&s_keycfg[key], &s_keyrt[key], travel);

            if (event == HE36_KEY_EVENT_PRESS) {
                s_press_events++;
                s_last_key = key;
                s_last_delta = delta;
                s_ever[key >> 5] |= 1u << (key & 31u);
            }
            if (event == HE36_KEY_EVENT_NONE && s_rest_armed
                && s_keyrt[key].pressed == 0u
                && (s_ever[key >> 5] & (1u << (key & 31u))) == 0u
                && magnitude > (uint32_t)s_rest_delta) {
                s_rest_delta = (uint16_t)magnitude;
            }
        }
    }
}

/*
 * Diagnostic report provider. Called from the USB control-transfer path, which
 * on this port runs inside he36_usbhs_poll() in the main loop and never in an
 * interrupt, so it reads the live scan block directly. The pressed mask is
 * rebuilt from the per-key state instead of being maintained in parallel: one
 * definition of "down" is worth more than the few hundred cycles saved.
 */
static void kbd_keydiag_fill(uint8_t const *request, uint16_t request_len,
                             uint8_t *out, uint16_t out_len)
{
    he36_keydiag_view_t view;
    uint32_t pressed_lo = 0u;
    uint32_t pressed_hi = 0u;

    for (unsigned key = 0u; key < HE36_KEY_COUNT; key++) {
        if (s_keyrt[key].pressed != 0u) {
            if (key < 32u) {
                pressed_lo |= 1u << key;
            } else {
                pressed_hi |= 1u << (key - 32u);
            }
        }
    }

    view.raw = g_he36_scan.raw;
    view.filtered = g_he36_scan.filtered;
    view.baseline = g_he36_scan.baseline;
    view.peak = s_peak;
    view.hid = he36_key_hid;
    view.pressed = pressed_lo;
    view.pressed_hi = pressed_hi;
    view.ever = s_ever[0];
    view.ever_hi = s_ever[1];
    view.presses = s_press_events;
    view.uptime_ms = he36_millis();
    view.scan_seq = g_he36_scan.seq;
    view.adc_errors = g_he36_scan.errors;
    view.sets = he36_vdiag_sets();
    view.gets = he36_vdiag_gets();
    view.max_delta = (uint16_t)(s_max_delta > 0xFFFFu ? 0xFFFFu : s_max_delta);
    view.rest_delta = s_rest_delta;
    view.key_count = (uint8_t)HE36_KEY_COUNT;
    view.bank_count = (uint8_t)HE36_BANK_COUNT;
    view.last_key = (uint8_t)s_last_key;
    view.last_delta = (int16_t)(s_last_delta > 32767 ? 32767
                                : (s_last_delta < -32768 ? -32768 : s_last_delta));
    view.flags = (uint8_t)((s_sensor_ok != 0 ? HE36_KEYDIAG_FLAG_SENSOR : 0u)
                           | (s_iwdg_ok != 0 ? HE36_KEYDIAG_FLAG_WATCHDOG : 0u)
                           | (tud_mounted() ? HE36_KEYDIAG_FLAG_MOUNTED : 0u)
                           | (s_host_active != 0 ? HE36_KEYDIAG_FLAG_HOST : 0u));

    he36_keydiag_build(request, request_len, out, out_len, &view);
}
/*
 * Boot keyboard report: modifiers in byte 0, up to six keycodes after the
 * reserved byte. Modifier usages (0xE0..0xE7) become modifier bits; Fn has no
 * HID usage at all and is reported only through the mailbox.
 */
static void kbd_build_report(void)
{
    uint8_t report[HE36_HID_REPORT_LEN] = {0u};
    uint8_t modifiers = 0u;
    uint8_t count = 0u;

    for (unsigned key = 0u; key < HE36_KEY_COUNT; key++) {
        uint16_t hid;

        if (s_keyrt[key].pressed == 0u) {
            continue;
        }
        hid = he36_key_hid[key];
        if (hid == 0xFFFFu) {
            continue;
        }
        if (hid >= 0xE0u && hid <= 0xE7u) {
            modifiers |= (uint8_t)(1u << (hid - 0xE0u));
        } else if (count < 6u) {
            report[2u + count] = (uint8_t)hid;
            count++;
        }
    }

    report[0] = modifiers;

    if (memcmp(report, s_reported, HE36_HID_REPORT_LEN) != 0) {
        memcpy(s_reported, report, HE36_HID_REPORT_LEN);
        he36_hid_offer(report);
    }
}

static void kbd_led_apply(void)
{
    he36_led_rgb_t keys[HE36_LED_KEY_COUNT];

    for (unsigned led = 0u; led < HE36_LED_KEY_COUNT; led++) {
        uint8_t key = he36_led_key_order[led];
        uint8_t on = (key < HE36_KEY_COUNT) ? s_keyrt[key].pressed : 0u;

        keys[led] = (he36_led_rgb_t){
            .r = on ? (uint8_t)HE36_KBD_BRIGHT : (uint8_t)HE36_KBD_DIM,
            .g = 0u,
            .b = 0u,
        };
    }

    he36_led_set_keys(keys, HE36_LED_KEY_COUNT);
    he36_led_show_keys();
}

static void kbd_bar_gpio_refresh(uint32_t now)
{
    static uint32_t last_refresh;
    static int started;

    if (!started ||
        (uint32_t)(now - last_refresh) >= HE36_KBD_BAR_GPIO_REFRESH_MS) {
        started = 1;
        last_refresh = now;
        he36_led_show_bar_gpio();
    }
}

static uint32_t pressed_mask(unsigned base)
{
    uint32_t mask = 0u;

    for (unsigned i = 0u; i < 32u; i++) {
        unsigned key = base + i;

        if (key < HE36_KEY_COUNT && s_keyrt[key].pressed != 0u) {
            mask |= 1u << i;
        }
    }
    return mask;
}

int main(void)
{
    uint32_t last_led = 0u;
    uint32_t last_mailbox = 0u;
    uint32_t last_press_events = 0u;
    uint32_t heartbeat = 0u;
    uint32_t s_last_frame_no = 0u;
    uint32_t s_last_frame_ms = 0u;
    int host_active;
    int enumerating;
    uint8_t last_bank = 0xFFu;

    he36_mailbox_init();
    kbd_stage(1u);
    /*
     * Arm the watchdog before anything that can stall, and before any code that
     * might never return. A supply dip that does not reach the power-on reset
     * threshold leaves the core stopped with power still present; only a reset
     * issued from inside the chip brings the keyboard back, and the operator
     * should not need a debug link for that (D-040).
     */
    if ((he36_iwdg_reset_flags() & HE36_RSTF_IWDG) != 0u) {
        he36_mailbox_log(&g_he36_mailbox, "boot after watchdog reset");
    }
    he36_iwdg_clear_reset_flags();
    if (he36_iwdg_start(HE36_KBD_WATCHDOG_MS) != 0) {
        he36_mailbox_log(&g_he36_mailbox, "watchdog did not arm");
    } else {
        s_iwdg_ok = 1;
    }
    he36_tick_init();
    kbd_stage(2u);
    /*
     * Let the rail settle before the first load and the first USB attach. A
     * bus-powered board sees VBUS the instant the contact is made, while its
     * 3V3 rail, the crystal and the PHY are still ramping; 150 ms is far longer
     * than a linear regulator needs and far shorter than a user can perceive.
     * This is a mitigation, not a diagnosis: it removes the one difference
     * between a cold plug and the debugger reset that always worked.
     */
    he36_delay_ms(HE36_KBD_POWER_SETTLE_MS);
    board_init();
    kbd_stage(3u);
    run_selftest();

    kbd_stage(4u);
    /*
     * A failure here is the one that produces a keyboard Windows never sees:
     * the high-speed PHY needs HSE (RM: the USBHS PLL source can only be HSE),
     * so a cold crystal that has not started yet leaves the port permanently
     * silent. Record it - bit 3 of clock_flags - instead of discarding it.
     */
    if (he36_usbhs_clock_enable() != 0) {
        g_he36_mailbox.clock_flags |= 8u;
        he36_mailbox_log(&g_he36_mailbox, "usb ref: HSE absent, HSI fallback");
    }
    kbd_stage(5u);
    he36_usbhs_soft_reset();
    kbd_stage(6u);
    he36_led_init();
    kbd_stage(7u);
    /* Leave the known-good key strip red; send white to all five bar LEDs as
     * the keyboard-data-line bridge did, but through PB5 GPIO in firmware. */
    he36_led_fill((he36_led_rgb_t){HE36_KBD_DIM, 0u, 0u});
    he36_led_set_bar((he36_led_rgb_t[HE36_LED_BAR_COUNT]){
        {HE36_KBD_BRIGHT, HE36_KBD_BRIGHT, HE36_KBD_BRIGHT},
        {HE36_KBD_BRIGHT, HE36_KBD_BRIGHT, HE36_KBD_BRIGHT},
        {HE36_KBD_BRIGHT, HE36_KBD_BRIGHT, HE36_KBD_BRIGHT},
        {HE36_KBD_BRIGHT, HE36_KBD_BRIGHT, HE36_KBD_BRIGHT},
        {HE36_KBD_BRIGHT, HE36_KBD_BRIGHT, HE36_KBD_BRIGHT},
    }, HE36_LED_BAR_COUNT);
    he36_led_show_keys();
    he36_led_show_bar_gpio();

    kbd_stage(8u);
    he36_vdiag_set_provider(kbd_keydiag_fill);
    tusb_init();
    /* Only now: he36_usbhs_poll() drives the TinyUSB device stack, whose
     * queues do not exist before tusb_init(). */
    he36_pump_set(he36_usbhs_poll);
    /* From here on the cable may be pulled and put back at any time: the
       session watcher re-attaches, rebuilds or (as a last resort) restarts
       the chip when the host stops sending frames. */
    he36_usb_session_begin((uint8_t)(g_he36_mailbox.boot_reboots & 0xFFu));

    kbd_stage(9u);
    s_sensor_ok = (he36_sensor_init(HE36_SENSOR_ADC_SAMPLE_CODE,
                                   HE36_SENSOR_SETTLE_US) == 0) ? 1 : 0;
    if (!s_sensor_ok) {
        he36_mailbox_log(&g_he36_mailbox, "sensor init failed");
    }

    for (;;) {
        uint32_t now;

        /* The one place the watchdog is fed. Anything that stops this loop -
         * a stuck USB controller, a hang in the scan, a stall the host caused -
         * now ends in a reset instead of a keyboard that needs the cable pulled. */
        he36_iwdg_feed();

        /* The LSI can be slow to start on a cold rail. If the first attempt
         * failed, keep trying once a second: an unarmed watchdog is a silent
         * loss of the only recovery this board has without a debug link. */
        if (s_iwdg_ok == 0) {
            now = he36_millis();
            if ((uint32_t)(now - s_iwdg_try_ms) >= 1000u) {
                s_iwdg_try_ms = now;
                if (he36_iwdg_start(HE36_KBD_WATCHDOG_MS) == 0) {
                    s_iwdg_ok = 1;
                    he36_mailbox_log(&g_he36_mailbox, "watchdog armed late");
                }
            }
        }

        kbd_stage(10u);
        he36_usbhs_poll();
        he36_led_set_power(tud_mounted() && !tud_suspended());
        he36_led_poll();
        kbd_stage(17u);
        he36_usb_session_poll();
        kbd_stage(11u);
        tud_task();
        kbd_stage(12u);
        he36_hid_pump();

        /* Rest values are captured after the first full three-bank sequence;
         * before that there is no reference and every key would read pressed. */
        kbd_stage(13u);
        if (s_sensor_ok && he36_sensor_poll() == 1 && he36_sensor_baseline_valid()) {
            kbd_stage(14u);
            kbd_eval_bank(he36_sensor_last_bank());
            kbd_stage(15u);
            kbd_build_report();
            kbd_stage(16u);
        }

        now = he36_millis();

        /* Is a host on the cable? Frames flow even while it is only setting us
         * up, so a frame counter that moved recently is the honest test - the
         * mounted flag is exactly what is not set yet during enumeration. */
        {
            uint32_t const frame_no = he36_usbhs_frame();

            if (frame_no != s_last_frame_no) {
                s_last_frame_no = frame_no;
                s_last_frame_ms = now;
            }
        }
        host_active = ((uint32_t)(now - s_last_frame_ms) < HE36_KBD_HOST_ACTIVE_MS) ? 1 : 0;
        s_host_active = host_active;
        enumerating = (host_active && !tud_mounted()) ? 1 : 0;

        /* Key-strip frames are sent after a key change (rate limited) or as
         * a keepalive. The PB5 GPIO diagnostic is independent of those frames.
         *
         * Never while the host is still enumerating us. The frame takes about
         * 2 ms even with the pump servicing the controller inside it, and a
         * slow answer in the middle of the descriptor exchange is what makes
         * Windows disable the port - after which no firmware recovery can bring
         * the device back (D-038). Nothing is lost by waiting: the strips are
         * re-sent as soon as the device is configured. */
        if (!enumerating &&
            ((s_press_events != last_press_events &&
              (uint32_t)(now - last_led) >= HE36_KBD_LED_MIN_MS) ||
             (uint32_t)(now - last_led) >= HE36_KBD_LED_IDLE_MS)) {
            last_press_events = s_press_events;
            last_led = now;
            kbd_led_apply();
        }

        if (!enumerating) {
            kbd_bar_gpio_refresh(now);
        }

        if ((uint32_t)(now - last_mailbox) >= HE36_KBD_MAILBOX_MS) {
            he36_usb_session_stats_t usb_stats;
            uint32_t usbhs[8];

            last_mailbox = now;
            he36_hid_stats(&g_he36_mailbox.diag[0], &g_he36_mailbox.diag[1],
                           &g_he36_mailbox.diag[2]);
            g_he36_mailbox.diag[3] = s_press_events;
            g_he36_mailbox.diag[4] = pressed_mask(0u);
            g_he36_mailbox.diag[5] = pressed_mask(32u);
            g_he36_mailbox.diag[6] =
                (s_last_key & 0xFFu)
                | ((uint32_t)((s_last_delta < 0) ? 1u : 0u) << 8)
                | ((uint32_t)((s_last_delta < 0) ? (uint32_t)(-s_last_delta)
                                              : (uint32_t)s_last_delta) << 16);
            g_he36_mailbox.diag[7] = s_max_delta;

            he36_usb_session_stats(&usb_stats);
            g_he36_mailbox.usb[0] = usb_stats.reattaches;
            g_he36_mailbox.usb[1] = usb_stats.rebuilds;
            g_he36_mailbox.usb[2] = usb_stats.reboots;
            g_he36_mailbox.usb[3] = usb_stats.longest_gap_ms;
            /*
             * The cold-start ladder, separated from the steady-state one: if
             * these two counts are zero the device attached on the first try,
             * and if they climb the keyboard is recovering from something that
             * happens before any host speaks to it.
             */
            /* bits 26..31 are the D+/D- samples the session took during its
             * last detach; they must survive this refresh. */
            g_he36_mailbox.boot_actions =
                (g_he36_mailbox.boot_actions & 0xFC000000u)
                | (usb_stats.boot_reattaches > 255u ? 255u : usb_stats.boot_reattaches)
                | ((usb_stats.boot_rebuilds > 255u ? 255u : usb_stats.boot_rebuilds) << 8)
                | ((usb_stats.reboots > 255u ? 255u : usb_stats.reboots) << 16)
                | (s_iwdg_ok ? (1u << 24) : 0u);

            he36_usbhs_snapshot(usbhs);
            g_he36_mailbox.usbhs[0] = usbhs[1];
            g_he36_mailbox.usbhs[1] = usbhs[2];
            g_he36_mailbox.usbhs[2] = usbhs[3];
            g_he36_mailbox.usbhs[3] = usbhs[7];

            he36_usb_desc_stats(&g_he36_mailbox.desc[0]);

            g_he36_mailbox.heartbeat = ++heartbeat;
            g_he36_mailbox.reserved[0] = tud_mounted() ? 1u : 0u;
            g_he36_mailbox.reserved[1] = he36_led_frames();
            he36_mailbox_update();
        }

        (void)last_bank;
    }
}