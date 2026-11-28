/*
 * HE36 Reloaded - debug mailbox implementation.
 */
#include <string.h>

#include "he36_platform.h"
#include "he36_clock_plan.h"
#include "he36_mailbox.h"

#if defined(HE36_TARGET)
#include "he36_build.h"

/*
 * Placed by the linker at HE36_MAILBOX_ADDR. It is .noinit: a soft reset keeps
 * the previous contents, which is what makes boot_count and fault reports
 * survive a crash.
 */
__attribute__((section(".noinit.he36_mailbox"), used, aligned(16)))
he36_mailbox_t g_he36_mailbox;
#else
he36_mailbox_t g_he36_mailbox;
#endif

void he36_mailbox_reset(he36_mailbox_t *mb)
{
    memset(mb, 0, sizeof(*mb));
    mb->magic = HE36_MAILBOX_MAGIC;
    mb->abi = HE36_MAILBOX_ABI;
}

void he36_mailbox_begin(he36_mailbox_t *mb, uint32_t fw_version, uint32_t build_id)
{
    /*
     * A new boot clears the record, except for a fault left by the boot that
     * just ended: the fault handler restarts the core, so without this the
     * evidence would be erased by the very restart that follows the fault and
     * the next reader would see a healthy mailbox and a keyboard that works
     * (or does not) for reasons nobody can name. boot_count is carried across
     * as before, so a reboot loop is visible as a boot_count that keeps
     * climbing.
     */
    uint32_t boots = mb->boot_count;
    uint32_t faults = mb->fault_count;
    uint32_t cause = mb->fault_cause;
    uint32_t epc = mb->fault_epc;
    uint32_t tval = mb->fault_tval;
    uint32_t boot_reboots = mb->boot_reboots;
    char log[sizeof(mb->log)];

    memcpy(log, mb->log, sizeof(log));
    memset(mb, 0, sizeof(*mb));
    mb->magic = HE36_MAILBOX_MAGIC;
    mb->abi = HE36_MAILBOX_ABI;
    mb->fw_version = fw_version;
    mb->build_id = build_id;
    mb->boot_count = boots + 1u;
    /* The cold-start ladder's spend must outlive the reset that spent it, or
     * the ladder would get a fresh budget every time and loop. */
    mb->boot_reboots = boot_reboots;
    mb->seq = 1u;

    if (faults != 0u) {
        mb->fault_count = faults;
        mb->fault_cause = cause;
        mb->fault_epc = epc;
        mb->fault_tval = tval;
        memcpy(mb->log, log, sizeof(log));
    }
}

uint32_t he36_mailbox_take_command(he36_mailbox_t *mb)
{
    uint32_t cmd = mb->command;

    if (cmd != HE36_CMD_NONE) {
        mb->command = HE36_CMD_NONE;
        mb->seq++;
    }
    return cmd;
}

void he36_mailbox_log(he36_mailbox_t *mb, const char *text)
{
    size_t i = 0;

    while (text[i] != '\0' && i < (sizeof(mb->log) - 1u)) {
        mb->log[i] = text[i];
        i++;
    }
    mb->log[i] = '\0';
}

#if defined(HE36_TARGET)
void he36_mailbox_init(void)
{
    if (g_he36_mailbox.magic != HE36_MAILBOX_MAGIC ||
        g_he36_mailbox.abi != HE36_MAILBOX_ABI) {
        he36_mailbox_reset(&g_he36_mailbox);
    }
    he36_mailbox_begin(&g_he36_mailbox, HE36_FW_VERSION, HE36_BUILD_ID);
    g_he36_mailbox.clock_hz = he36_clock_hz();
    g_he36_mailbox.clock_src = he36_clock_info()->source;
    g_he36_mailbox.clock_flags = (he36_clock_info()->degraded ? 1u : 0u) |
                                 (he36_clock_info()->hse_present ? 2u : 0u) |
                                 (he36_clock_info()->source == HE36_CLOCK_SRC_HSE ? 4u : 0u);
}

void he36_mailbox_update(void)
{
    g_he36_mailbox.uptime_ms = he36_millis();
    g_he36_mailbox.seq++;
}
#endif /* HE36_TARGET */
