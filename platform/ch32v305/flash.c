/*
 * HE36 Reloaded - flash programming service.
 *
 * This program is free software: you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free Software
 * Foundation, either version 3 of the License, or (at your option) any later
 * version.
 */
#include "he36_flash.h"

#include <stddef.h>

#include "he36_regs.h"
#include "he36_flash_backend.h"

static he36_flash_stats_t s_stats;

/*
 * Writable range. Phase 7 remains blocked and this broad bounds check is not
 * a reviewed partition policy or an authorization boundary. The range is
 * expressed in terms of he36_memory.h so the linker script and this file
 * cannot drift apart.
 */
static int range_ok(uint32_t addr, uint32_t len)
{
    if (len == 0u || addr < HE36_CONFIG_START) {
        return 0;
    }
    if (addr >= HE36_SLOW_FLASH_END) {
        return 0;
    }
    if (len > HE36_SLOW_FLASH_END - addr) {
        return 0;
    }
    return 1;
}

int he36_flash_writable(uint32_t addr, uint32_t len) { return range_ok(addr, len); }

/* Bounded spin: this must not depend on the time base, and a stuck controller
 * must never hang the firmware. ~24 polls per microsecond at 144 MHz. */
static int wait_ready(uint32_t timeout_us)
{
    uint32_t limit = timeout_us * 24u + 2000u;
    uint32_t spins = 0u;
    int rc = 0;

    while ((he36_flash_hw_status() & HE36_FLASH_STATR_BSY) != 0u) {
        if (spins++ >= limit) {
            s_stats.timeouts++;
            rc = -1;
            break;
        }
    }
    if (spins > s_stats.busy_ticks_max) {
        s_stats.busy_ticks_max = spins;
    }
    return rc;
}

/*
 * Wait for the controller to *evidence* the operation, then for it to finish.
 * Polling only for "not busy" is not enough: the first poll can run before the
 * controller has asserted BSY, and the erase is then treated as complete while
 * it has not even started (or is aborted by the flag clear and lock that
 * follow). Every operation here therefore confirms that work started.
 */
static int wait_started(void)
{
    uint32_t spins = 0u;

    while ((he36_flash_hw_status() & HE36_FLASH_STATR_BSY) == 0u) {
        if (++spins > 200000u) {
            /* Never asserted: report it instead of pretending the operation ran. */
            if (spins > s_stats.start_spins_max) {
                s_stats.start_spins_max = spins;
            }
            if ((he36_flash_hw_status() & HE36_FLASH_STATR_WRPRTERR) != 0u) {
                s_stats.wprot_errors++;
            } else {
                s_stats.operation_errors++;
            }
            return -1;
        }
    }
    if (spins > s_stats.start_spins_max) {
        s_stats.start_spins_max = spins;
    }
    return 0;
}

static int unlock(void)
{
    if ((he36_flash_hw_control() & HE36_FLASH_CTLR_LOCK) != 0u) {
        he36_flash_hw_write_key(HE36_FLASH_KEY1);
        he36_flash_hw_write_key(HE36_FLASH_KEY2);
    }
    if ((he36_flash_hw_control() & HE36_FLASH_CTLR_LOCK) != 0u) {
        s_stats.operation_errors++;
        return -1;
    }
    return 0;
}

static void lock(void)
{
    he36_flash_hw_write_control(he36_flash_hw_control() | HE36_FLASH_CTLR_LOCK);
}

static void clear_flags(void)
{
    he36_flash_hw_write_status(HE36_FLASH_STATR_EOP | HE36_FLASH_STATR_WRPRTERR);
}

int he36_flash_erase_sector(uint32_t addr)
{
    if (!range_ok(addr, 1u) || (addr & (HE36_STORE_SECTOR_SIZE - 1u)) != 0u) {
        return -1;
    }
    if (unlock() != 0) {
        return -1;
    }
    if (wait_ready(200000u) != 0) {
        lock();
        return -1;
    }
    clear_flags();

    he36_flash_hw_write_control(he36_flash_hw_control() | HE36_FLASH_CTLR_PER);
    he36_flash_hw_write_address(addr);
    he36_flash_hw_write_control(he36_flash_hw_control() | HE36_FLASH_CTLR_STRT);

    int rc = wait_started();

    if (rc == 0) {
        s_stats.erases++;
        /* A 4 KiB sector erase is milliseconds, not microseconds. */
        rc = wait_ready(400000u);
    }
    he36_flash_hw_write_control(he36_flash_hw_control() & ~HE36_FLASH_CTLR_PER);
    if (rc == 0 && (he36_flash_hw_status() & HE36_FLASH_STATR_WRPRTERR) != 0u) {
        s_stats.wprot_errors++;
        rc = -1;
    }
    clear_flags();
    lock();
    return rc;
}

int he36_flash_erase_page(uint32_t addr)
{
    if (!range_ok(addr, 1u) || (addr & (HE36_FLASH_PAGE_SIZE - 1u)) != 0u) {
        return -1;
    }
    if (unlock() != 0) {
        return -1;
    }
    if (wait_ready(200000u) != 0) {
        lock();
        return -1;
    }
    clear_flags();

    he36_flash_hw_write_control(he36_flash_hw_control() | HE36_FLASH_CTLR_PAGE_ER);
    he36_flash_hw_write_address(addr);
    he36_flash_hw_write_control(he36_flash_hw_control() | HE36_FLASH_CTLR_STRT);

    int rc = wait_started();

    if (rc == 0) {
        s_stats.erases++;
        rc = wait_ready(200000u);
    }
    he36_flash_hw_write_control(he36_flash_hw_control() & ~HE36_FLASH_CTLR_PAGE_ER);
    if (rc == 0 && (he36_flash_hw_status() & HE36_FLASH_STATR_WRPRTERR) != 0u) {
        s_stats.wprot_errors++;
        rc = -1;
    }
    clear_flags();
    lock();
    return rc;
}

int he36_flash_program(uint32_t addr, const void *src, uint32_t len)
{
    if (src == NULL || (len & 1u) != 0u || (addr & 1u) != 0u) {
        return -1;
    }
    if (!range_ok(addr, len)) {
        return -1;
    }
    if (unlock() != 0) {
        return -1;
    }
    if (wait_ready(20000u) != 0) {
        lock();
        return -1;
    }
    clear_flags();

    const uint16_t *half = (const uint16_t *)src;
    int rc = 0;

    he36_flash_hw_write_control(he36_flash_hw_control() | HE36_FLASH_CTLR_PG);
    for (uint32_t i = 0; i < len / 2u; i++) {
        uint32_t dst = addr + i * 2u;

        uint16_t current = (uint16_t)he36_flash_hw_read_byte(dst) |
                           ((uint16_t)he36_flash_hw_read_byte(dst + 1u) << 8);
        if (current == half[i]) {
            /* Nothing to change: skip, so a rewrite does not spend cycles it
               does not need. This used to test for 0xFFFF and treat it as
               "already erased", which is false on this die (an erased
               half-word reads 0xE339), so payload bytes of 0xFF were silently
               left unprogrammed. Compare against the array instead of guessing
               from the payload. */
            continue;
        }
        he36_flash_hw_program_halfword(dst, half[i]);
        if (wait_started() != 0 || wait_ready(20000u) != 0) {
            rc = -1;
            break;
        }
        s_stats.programs++;
    }
    he36_flash_hw_write_control(he36_flash_hw_control() & ~HE36_FLASH_CTLR_PG);

    if (rc == 0 && (he36_flash_hw_status() & HE36_FLASH_STATR_WRPRTERR) != 0u) {
        s_stats.wprot_errors++;
        rc = -1;
    }
    clear_flags();
    lock();
    return rc;
}

int he36_flash_read(uint32_t addr, void *dst, uint32_t len)
{
    if (dst == NULL || !range_ok(addr, len)) {
        return -1;
    }
    uint8_t *out = (uint8_t *)dst;

    for (uint32_t i = 0; i < len; i++) {
        out[i] = he36_flash_hw_read_byte(addr + i);
    }
    return 0;
}

int he36_flash_verify(uint32_t addr, const void *src, uint32_t len)
{
    if (src == NULL || !range_ok(addr, len)) {
        return -1;
    }
    const uint8_t *ref = (const uint8_t *)src;

    for (uint32_t i = 0; i < len; i++) {
        if (he36_flash_hw_read_byte(addr + i) != ref[i]) {
            return 1;
        }
    }
    return 0;
}

int he36_flash_blank(uint32_t addr, uint32_t len)
{
    if (!range_ok(addr, len)) {
        return 0;
    }
    for (uint32_t i = 0; i < len; i++) {
        if (!he36_flash_blank_byte(i, he36_flash_hw_read_byte(addr + i))) {
            return 0;
        }
    }
    return 1;
}

uint32_t he36_flash_errors(void)
{
    return s_stats.timeouts + s_stats.wprot_errors + s_stats.operation_errors;
}

const he36_flash_stats_t *he36_flash_stats(void) { return &s_stats; }