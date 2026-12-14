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

#include "he36_mailbox.h"
#include "he36_platform.h"
#include "he36_iwdg.h"
#include "he36_regs.h"
#include "he36_usb_hs.h"
#include "he36_led_strip.h"
#ifdef HE36_RGB_EFFECTS
#include "he36_rgb_effects.h"
#endif

/*
 * The CH32V30x exposes a 96-bit unique id in the extended signature block.
 * Address verified on this board with the WCH-LinkE: 0x1FFFF7E8 reads
 * 0xBEB7ABCD 0x27F6BD72 0xE339E339, and 0x1FFFF7E0 reads 0xFFFF0080, whose low
 * half (0x0080) is the 128 KiB flash size.
 */
#define HE36_UID_ADDR 0x1FFFF7E8u
#define HE36_UID_WORDS 3u

/* core_riscv.h: NVIC->CFGR = NVIC_KEY3 | (1 << 7) requests a system reset. */
#define HE36_NVIC_KEY3 0xBEEF0000u
#define HE36_NVIC_RESET_REQ (1u << 7)

void board_init(void)
{
    /* SystemInit has selected the clock; start the mailbox before any port
     * breadcrumb or USB recovery state writes into its .noinit storage. */
    he36_mailbox_init();
    he36_tick_init();
    if (he36_iwdg_start(8000u) != 0) {
        he36_mailbox_log(&g_he36_mailbox, "watchdog did not arm");
    } else {
        g_he36_mailbox.boot_actions |= 1u << 24;
    }
    he36_diag_init();

#ifdef HE36_RGB_EFFECTS
    /* Provision before USB attaches, ADC scanning starts or LED DMA runs. */
    if (!he36_rgb_install()) {
        he36_mailbox_log(&g_he36_mailbox, "RGB code flash verification failed");
    }
#endif

    /*
     * USBHS. TinyUSB's WCH high-speed driver programs the controller in
     * dcd_init() and asserts its pull-up. The port
     * enables the PHY clock before tud_init(), then the analog service starts
     * frame-based recovery once the stack is live. The crystal is the only
     * valid reference for the high-speed PHY: if it has not started, the port
     * stays silent, and the fallback is recorded in the mailbox.
     */
    if (he36_usbhs_clock_enable() != 0) {
        g_he36_mailbox.clock_flags |= 8u;
        he36_mailbox_log(&g_he36_mailbox, "usb ref: HSE absent, HSI fallback");
    } else {
        g_he36_mailbox.clock_flags &= ~8u;
    }
    he36_usbhs_soft_reset();

    /* Initialize asynchronous LED transports. RAM palettes are applied from
     * analog_init(), after libhmk has initialized its RAM-backed profile. */
    he36_led_init();

    /* Breadcrumb: the mailbox keeps this across a fault restart, so a boot that
     * never reaches the USB stage still says how far it got. */
    g_he36_mailbox.boot_stage = 1u;
}

void board_reset(void)
{
    HE36_PFIC->CFGR = HE36_NVIC_KEY3 | HE36_NVIC_RESET_REQ;
    for (;;) {
        __asm__ volatile("nop");
    }
}

void board_enter_bootloader(void)
{
    /*
     * The CH32V30x ROM ISP loader is selected by the BOOT pin during reset. No
     * software entry has been verified on this part, so this only reboots: use
     * the BOOT pad plus a power cycle when the ROM loader is really needed
     * (docs/RECOVERY.md).
     */
    he36_mailbox_log(&g_he36_mailbox, "bootloader: BOOT pin only");
    board_reset();
}

void board_error_handler(void)
{
    he36_board_error_handler("board_error_handler");
}

HE36_NORETURN void he36_board_error_handler(const char *message)
{
    he36_mailbox_log(&g_he36_mailbox, message);
    he36_mailbox_update();
    for (;;) {
        __asm__ volatile("nop");
    }
}

uint32_t board_serial(char *buf)
{
    static const char hex[] = "0123456789abcdef";
    const volatile uint32_t *uid = (const volatile uint32_t *)HE36_UID_ADDR;
    uint32_t n = 0;

    /* 3 words x 8 nibbles = 24 characters, no terminator (API contract). */
    for (unsigned i = 0; i < HE36_UID_WORDS; i++) {
        uint32_t word = uid[i];

        for (int shift = 28; shift >= 0; shift -= 4) {
            buf[n++] = hex[(word >> shift) & 0xFu];
        }
    }
    return n;
}

uint32_t board_cycle_count(void)
{
    /*
     * Free-running 64-bit system tick, HCLK/8 = 18 MHz on this board, truncated
     * to 32 bits exactly like a CPU cycle counter would be. The QingKe mcycle
     * counter was not validated on this silicon; this source is.
     */
    return (uint32_t)he36_ticks();
}
