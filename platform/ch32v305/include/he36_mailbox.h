/*
 * HE36 Reloaded - debug mailbox.
 *
 * A fixed 256-byte window at 0x20007F00 (top of SRAM, immediately above the
 * stack) that a debugger can read or write without any pin, protocol or
 * running firmware cooperation. It is the primary observability channel for
 * phase 1: the console UART is optional and its pins are unverified, the
 * mailbox is not.
 */
#ifndef HE36_MAILBOX_H
#define HE36_MAILBOX_H

#include <stdint.h>

#define HE36_MAILBOX_MAGIC 0x484D4231u /* "HMB1" */
#define HE36_MAILBOX_ABI 1u
#define HE36_MAILBOX_ADDR 0x20007F00u
#define HE36_MAILBOX_SIZE 256u

#define HE36_CMD_NONE 0u
#define HE36_CMD_RUN_SELFTEST 0x53454C46u /* "SELF" */
#define HE36_CMD_CLEAR_LOG 0x434C4F47u    /* "CLOG" */
#define HE36_CMD_SCAN_ZERO 0x5A45524Fu    /* "ZERO": recapture rest values */

typedef struct {
    uint32_t magic;
    uint32_t abi;
    uint32_t seq;          /* bumped by the firmware on every update      */
    uint32_t fw_version;   /* 0xMMmmpp00                                   */
    uint32_t build_id;     /* first four bytes of the git commit id       */
    uint32_t clock_hz;
    uint32_t clock_src;    /* 0 = HSI, 1 = HSE                             */
    uint32_t clock_flags;  /* bit 0 degraded, 1 HSE present, 2 source = HSE,
                            * bit 3 USB reference fell back to HSI           */
    uint32_t uptime_ms;
    uint32_t heartbeat;
    uint32_t boot_count;
    uint32_t selftest_status;
    uint32_t selftest_detail[4];
    uint32_t fault_count;
    uint32_t fault_cause;
    uint32_t fault_epc;
    uint32_t fault_tval;
    uint32_t command;      /* written by the debugger, cleared by firmware  */
    uint32_t command_result;
    uint32_t reserved[2];
    char     log[64];
    /*
     * Words 40..47: live diagnostic counters. They used to be memcpy'd over
     * the end of the log, which truncated every fault record to 32 characters
     * - a record that hides the return address is worse than no record. The
     * log is now write-once text and the counters have their own words.
     *
     *   diag[0] HID reports offered     diag[4] pressed mask, keys  0..31
     *   diag[1] HID reports sent        diag[5] pressed mask, keys 32..35
     *   diag[2] HID reports completed   diag[6] last key | sign<<8 | |delta|<<16
     *   diag[3] press events            diag[7] largest |delta| seen
     */
    uint32_t diag[8];
    /*
     * Words 48..51: USB session recovery (see src/usb/he36_usb_session.h).
     *
     *   usb[0] pull-up re-attach cycles   usb[2] chip resets requested
     *   usb[1] device-stack rebuilds      usb[3] longest silence survived, ms
     */
    uint32_t usb[4];
    /*
     * Raw controller view, sampled with the counters above: this is what the
     * USBHS block itself reports about the cable, independent of what TinyUSB
     * believes. Without it "no device on the host" cannot be told apart from
     * "no host on the cable".
     *
     *   usbhs[0] FRAME_NO | SUSPEND << 16   usbhs[2] bus resets | irqs << 16
     *   usbhs[1] speed | MIS_ST << 8 | INT_FG << 16 | INT_ST << 24
     *   usbhs[3] DEV_AD | RX_LEN << 16
     */
    uint32_t usbhs[4];
    /*
     * Which descriptor the host actually asked for, and how often. This is the
     * finest honest granularity available without a bus analyser: TinyUSB calls
     * one of these callbacks per descriptor request, so a count that stops at
     * the device descriptor means the host gave up before it ever read the
     * configuration - a different bug from a device that configures and then
     * loses its address.
     *
     *   desc[0] device | qualifier << 16
     *   desc[1] config | other-speed << 16
     *   desc[2] string | last string index << 16
     *   desc[3] HID report | mounts << 16
     */
    uint32_t desc[4];
    /*
     * Words 61..63. Appended after the first layout was frozen, so a reader of
     * the first 60 words is unaffected; the sizeof assert in the linker script
     * keeps the whole record inside its 256-byte window.
     *
     *   boot_reboots  chip resets the cold-start ladder has spent. This one
     *                 survives a reset on purpose: it is the only thing that
     *                 stops "no host yet, reset and try again" from becoming a
     *                 reset loop. Cleared as soon as a host answers.
     *   boot_stage    last initialisation step reached (main_kbd.c kbd_stage).
     *   boot_actions  boot-phase re-attaches | boot-phase rebuilds << 8 |
     *                 chip resets (any phase) << 16; saturating byte counts.
     *                 Bit 24 is set while the independent watchdog is armed.
     *                 Bits 26..27 and 28..29 are the USB line state the
     *                 session sampled with the pull-up down and up again:
     *                 0 SE0, 1 J, 2 K, 3 SE1 (see he36_usbhs_line_state()).
     */
    uint32_t boot_reboots;
    uint32_t boot_stage;
    uint32_t boot_actions;
} he36_mailbox_t;

extern he36_mailbox_t g_he36_mailbox;

/* Pure helpers (also compiled into the host test suite). */
void he36_mailbox_reset(he36_mailbox_t *mb);
void he36_mailbox_begin(he36_mailbox_t *mb, uint32_t fw_version, uint32_t build_id);
uint32_t he36_mailbox_take_command(he36_mailbox_t *mb);
void he36_mailbox_log(he36_mailbox_t *mb, const char *text);

/* Target wrappers. */
void he36_mailbox_init(void);
void he36_mailbox_update(void);

#endif /* HE36_MAILBOX_H */