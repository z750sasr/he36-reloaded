/*
 * HE36 Reloaded - read-only libhmk flash port for the HE36 (CH32V305RBT6).
 *
 * Flash persistence is intentionally disabled. The reserved settings window
 * starts at 0x0801E000, while libhmk's upstream wear-levelling layout would
 * erase below that boundary. The board's flash erase/program behavior is also
 * not understood. Never issue a flash-controller write from this port until a
 * separately reviewed and verified persistence implementation exists.
 */
#include "hardware/hardware.h"

#include "he36_mailbox.h"
#include "he36_regs.h"

#define HE36_FLASH_BASE 0x08000000u

static bool flash_range_ok(uint32_t addr, uint32_t len)
{
    if (len == 0u || (len & 3u) != 0u || (addr & 3u) != 0u) {
        return false;
    }
    return addr <= FLASH_SIZE && len <= FLASH_SIZE - addr;
}

void flash_init(void)
{
    /* No flash peripheral setup is needed for the read-only API. */
    g_he36_mailbox.boot_stage = 3u;
}

uint32_t flash_sector_size(uint32_t sector)
{
    return (sector < FLASH_NUM_SECTORS) ? HE36_FLASH_SECTOR_SIZE : 0u;
}

bool flash_erase(uint32_t sector)
{
    (void)sector;
    return false;
}

bool flash_read(uint32_t addr, void *buf, uint32_t len)
{
    if (buf == NULL || len > UINT32_MAX / 4u ||
        !flash_range_ok(addr, len * 4u)) {
        return false;
    }
    __builtin_memcpy(buf, (const void *)(HE36_FLASH_BASE + addr), len * 4u);
    return true;
}

bool flash_write(uint32_t addr, const void *buf, uint32_t len)
{
    (void)addr;
    (void)buf;
    (void)len;
    return false;
}
