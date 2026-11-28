#include <string.h>

#include "he36_mailbox.h"
#include "test_framework.h"

void test_mailbox(void)
{
    he36_mailbox_t mb;

    memset(&mb, 0xAA, sizeof(mb));
    he36_mailbox_reset(&mb);
    HE36_CHECK_EQ(mb.magic, HE36_MAILBOX_MAGIC);
    HE36_CHECK_EQ(mb.abi, HE36_MAILBOX_ABI);
    HE36_CHECK_EQ(mb.boot_count, 0u);
    HE36_CHECK_EQ(mb.command, HE36_CMD_NONE);

    /* The first boot starts the counter at 1 and stamps identity. */
    he36_mailbox_begin(&mb, 0x00010000u, 0xDEADBEEFu);
    HE36_CHECK_EQ(mb.boot_count, 1u);
    HE36_CHECK_EQ(mb.fw_version, 0x00010000u);
    HE36_CHECK_EQ(mb.build_id, 0xDEADBEEFu);
    HE36_CHECK_EQ(mb.magic, HE36_MAILBOX_MAGIC);

    /* A second boot keeps the count but clears volatile state. */
    mb.uptime_ms = 1234u;
    mb.heartbeat = 77u;
    he36_mailbox_begin(&mb, 0x00010000u, 0xDEADBEEFu);
    HE36_CHECK_EQ(mb.boot_count, 2u);
    HE36_CHECK_EQ(mb.uptime_ms, 0u);
    HE36_CHECK_EQ(mb.heartbeat, 0u);
    HE36_CHECK_EQ(mb.fault_count, 0u);

    /*
     * A fault record survives the reboot that follows the fault: the handler
     * restarts the core, and losing the record there would erase the only
     * evidence of the faulting site.
     */
    mb.fault_count = 3u;
    mb.fault_cause = 1u;
    mb.fault_epc = 0x00078000u;
    mb.fault_tval = 0x00078000u;
    he36_mailbox_begin(&mb, 0x00010000u, 0xDEADBEEFu);
    HE36_CHECK_EQ(mb.boot_count, 3u);
    HE36_CHECK_EQ(mb.fault_count, 3u);
    HE36_CHECK_EQ(mb.fault_cause, 1u);
    HE36_CHECK_EQ(mb.fault_epc, 0x00078000u);
    HE36_CHECK_EQ(mb.fault_tval, 0x00078000u);

    /* The log text is kept with the record, and a clean boot clears both. */
    he36_mailbox_log(&mb, "c=00000001 e=00078000");
    he36_mailbox_begin(&mb, 0x00010000u, 0xDEADBEEFu);
    HE36_CHECK_EQ(strcmp(mb.log, "c=00000001 e=00078000"), 0);
    mb.fault_count = 0u;
    he36_mailbox_begin(&mb, 0x00010000u, 0xDEADBEEFu);
    HE36_CHECK_EQ(mb.fault_count, 0u);
    HE36_CHECK_EQ(mb.log[0], '\0');

    /* Commands are consumed exactly once. */
    mb.command = HE36_CMD_RUN_SELFTEST;
    uint32_t seq = mb.seq;
    HE36_CHECK_EQ(he36_mailbox_take_command(&mb), HE36_CMD_RUN_SELFTEST);
    HE36_CHECK_EQ(mb.command, HE36_CMD_NONE);
    HE36_CHECK(mb.seq > seq);
    HE36_CHECK_EQ(he36_mailbox_take_command(&mb), HE36_CMD_NONE);

    /* Log is NUL terminated and truncated to the field. */
    he36_mailbox_log(&mb, "short");
    HE36_CHECK_EQ(strcmp(mb.log, "short"), 0);
    char big[128];
    memset(big, 'x', sizeof(big) - 1u);
    big[sizeof(big) - 1u] = '\0';
    he36_mailbox_log(&mb, big);
    HE36_CHECK_EQ(strlen(mb.log), sizeof(mb.log) - 1u);
}
