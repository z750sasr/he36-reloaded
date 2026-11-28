/*
 * HE36 Reloaded - USB + RGB bring-up image.
 *
 * Goal of this image: make the keyboard appear to the host as a real HID
 * keyboard on the USB2 high-speed controller (PB6 = D-, PB7 = D+, MCU pins
 * 58/59) and drive the RGB
 * strips, without
 * using any sensor or key-mapping fact that has not been verified yet. It is
 * a separate ELF from the sensor bring-up image so that a failed USB
 * experiment cannot regress the phase-2 measurements.
 *
 * LED behaviour (a deliberate, order-independent colour choice):
 *   - not enumerated: the strips alternate between two dim greys every 0.5 s
 *   - enumerated:     the strips hold a steady dim grey
 * Equal R/G/B values mean the result looks the same whether the parts are
 * wired GRB or RGB, and the brightness is low because the strip current
 * budget for this board is still unknown.
 */
#include <string.h>

#include "tusb.h"

#include "he36_board.h"
#include "he36_build.h"
#include "he36_hid_keyboard.h"
#include "he36_led_strip.h"
#include "he36_mailbox.h"
#include "he36_platform.h"
#include "he36_regs.h"
#include "he36_usb_hs.h"

#define HE36_LED_DIM_ON   24u
#define HE36_LED_DIM_OFF  6u
#define HE36_LED_PULSE_MS 500u
#define HE36_MAILBOX_MS   250u
#define HE36_HID_PROBE_MS 100u

static he36_led_rgb_t grey(uint8_t level)
{
    he36_led_rgb_t c;

    c.r = level;
    c.g = level;
    c.b = level;

    return c;
}

int main(void)
{
    uint32_t last_led = 0u;
    uint32_t last_mailbox = 0u;
    uint32_t last_hid = 0u;
    uint32_t heartbeat = 0u;
    uint32_t pulse = 0u;
    int usb_clk;
    bool usb_ok;

    he36_mailbox_init();
    he36_tick_init();
    board_init();

    usb_clk = he36_usbhs_clock_enable();
    he36_usbhs_soft_reset();

    /* Proof of life before USB exists: show a lit strip immediately. */
    he36_led_init();
    he36_led_fill(grey(HE36_LED_DIM_ON));
    he36_led_show();

    usb_ok = tusb_init();

    he36_diag_printf("\nHE36 Reloaded %s (%s%s) usb image\n", HE36_VERSION_STRING,
                     HE36_BUILD_GIT, HE36_BUILD_DIRTY ? "-dirty" : "");
    he36_diag_printf("usb: %s, controller status 0x%06x\n",
                     usb_ok ? "started" : "INIT FAILED", he36_usbhs_status());

    /*
     * selftest_status bit 1: the USB PLL is clocked from the crystal,
     * bit 0: TinyUSB initialised. selftest_detail carries the raw RCC
     * read-back so a warm restart that silently kept an old multiplier is
     * visible to the debugger instead of being assumed away.
     */
    g_he36_mailbox.selftest_status = (usb_clk == 0 ? 2u : 0u) | (usb_ok ? 1u : 0u);
    g_he36_mailbox.selftest_detail[0] = HE36_RCC->CFGR2;
    g_he36_mailbox.selftest_detail[1] = HE36_RCC->CFGR0;
    g_he36_mailbox.selftest_detail[2] = HE36_RCC->CTLR;
    g_he36_mailbox.selftest_detail[3] = he36_clock_info()->sysclk_hz;
    g_he36_mailbox.seq++;
    he36_mailbox_update();

    for (;;) {
        uint32_t now;

        /* Service the controller before the stack sees it: the main loop, not
         * the interrupt, is the delivery path (see he36_usbhs_poll()). */
        he36_usbhs_poll();
        he36_led_set_power(tud_mounted() && !tud_suspended());
        he36_led_poll();
        tud_task();
        he36_hid_pump();

        now = he36_millis();

        /*
         * Probe the interrupt IN endpoint with an empty report (no keys, no
         * modifiers). It types nothing, but a host that collects it exercises
         * the whole report path: EP1 arbitration, the data toggle, the
         * transfer-complete flag, and TinyUSB's completion callback. Until the
         * key scanner exists this is the only way to tell "the host accepted
         * our descriptors" apart from "the host is polling our endpoint".
         */
        if ((uint32_t)(now - last_hid) >= HE36_HID_PROBE_MS) {
            uint8_t empty[HE36_HID_REPORT_LEN] = {0};

            last_hid = now;
            if (tud_mounted()) {
                he36_hid_offer(empty);
            }
        }

        if ((uint32_t)(now - last_led) >= HE36_LED_PULSE_MS) {
            last_led = now;

            if (tud_mounted()) {
                he36_led_fill(grey(HE36_LED_DIM_ON));
            } else {
                pulse ^= 1u;
                he36_led_fill(grey(pulse ? HE36_LED_DIM_ON : HE36_LED_DIM_OFF));
            }
            he36_led_show();
        }

        if ((uint32_t)(now - last_mailbox) >= HE36_MAILBOX_MS) {
            uint32_t snap[8];
            uint32_t hid[3];

            last_mailbox = now;

            he36_usbhs_snapshot(snap);
            memcpy(&g_he36_mailbox.log[0], snap, sizeof(snap));
            /* log[] is a byte array; the USB image stores binary words here.
             * Words 8..10 (= mailbox +0x80..0x88) are the HID counters. */
            he36_hid_stats(&hid[0], &hid[1], &hid[2]);
            memcpy(&g_he36_mailbox.log[32], hid, sizeof(hid));

            g_he36_mailbox.heartbeat = ++heartbeat;
            g_he36_mailbox.uptime_ms = now;
            g_he36_mailbox.reserved[0] = tud_mounted() ? 1u : 0u;
            g_he36_mailbox.reserved[1] = he36_led_frames();
            he36_mailbox_update();
        }
    }
}