/*
 * HE36 Reloaded - trap recording and recovery.
 *
 * Reached from the default handler in startup_ch32v305.S with mcause/mepc/mtval
 * in a0/a1/a2 and the interrupted return address and stack pointer in a3/a4.
 *
 * Two rules:
 *
 *  1. Record everything that can identify the faulting site - cause, epc, tval,
 *     ra and sp - in the debug mailbox. A fault with only a cause is a rumour.
 *  2. Then restart the chip instead of parking. A parked keyboard is a dead
 *     keyboard, and the record survives the restart because the mailbox lives in
 *     SRAM: he36_mailbox_begin() carries the fault words and the log text across
 *     the boot, so the next reader still sees what happened and boot_count says
 *     how many times it happened.
 *
 * This only restarts the core (PFIC->CFGR, the same request libhmk's board_reset
 * uses). It does not touch the option bytes, the factory bootloader or flash.
 */
#include "he36_platform.h"
#include "he36_mailbox.h"
#include "he36_regs.h"

/* core_riscv.h: NVIC->CFGR = NVIC_KEY3 | (1 << 7) requests a system reset. */
#define HE36_NVIC_KEY3 0xBEEF0000u
#define HE36_NVIC_RESET_REQ (1u << 7)

static void put_hex(char *out, uint32_t value)
{
    static const char digits[] = "0123456789abcdef";

    for (unsigned i = 0u; i < 8u; i++) {
        out[i] = digits[(value >> (28u - 4u * i)) & 0xFu];
    }
}

/* "c=........ e=........ t=........ r=........ s=........", 56 characters. */
static void format_record(char *buf, const uint32_t values[5])
{
    static const char tags[5] = { 'c', 'e', 't', 'r', 's' };

    for (unsigned i = 0u; i < 5u; i++) {
        buf[0] = tags[i];
        buf[1] = '=';
        put_hex(&buf[2], values[i]);
        buf[10] = (i < 4u) ? ' ' : '\0';
        buf += 11;
    }
}

HE36_NORETURN void he36_fault_record(uint32_t mcause, uint32_t mepc, uint32_t mtval,
                                     uint32_t ra, uint32_t sp)
{
    uint32_t values[5];
    char text[60];

    values[0] = mcause;
    values[1] = mepc;
    values[2] = mtval;
    values[3] = ra;
    values[4] = sp;
    format_record(text, values);

    g_he36_mailbox.fault_count++;
    g_he36_mailbox.fault_cause = mcause;
    g_he36_mailbox.fault_epc = mepc;
    g_he36_mailbox.fault_tval = mtval;
    g_he36_mailbox.seq++;
    he36_mailbox_log(&g_he36_mailbox, text);

    /*
     * Restart the core; the mailbox keeps the record for the next reader. Two
     * restarts are allowed, the third fault parks instead. A crash that repeats
     * identically would otherwise reset forever, and a core that resets every few
     * milliseconds cannot be attached to, so the evidence would be unreadable as
     * well as unexplained. Parked, the debugger reads the record, the LED bar
     * blinks the count, and the operator sees a dead keyboard instead of a
     * flickering one.
     */
    if (g_he36_mailbox.fault_count < 3u) {
        HE36_PFIC->CFGR = HE36_NVIC_KEY3 | HE36_NVIC_RESET_REQ;
    }

    for (;;) {
        __asm__ volatile("nop");
    }
}