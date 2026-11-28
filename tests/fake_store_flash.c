#include "fake_store_flash.h"

#include <stddef.h>
#include <string.h>

#include "he36_flash.h"
#include "he36_memory.h"

enum { FAKE_FLASH_BYTES = 2u * HE36_STORE_SECTOR_SIZE };

static uint8_t s_flash[FAKE_FLASH_BYTES];
static fake_store_fail_t s_fail_next;
static int s_final_read_armed;
static uint32_t s_fail_after_halfwords;

static int map_range(uint32_t addr, uint32_t len, uint32_t *offset)
{
    if (addr < HE36_STORE_SLOT_A || len > FAKE_FLASH_BYTES ||
        addr - HE36_STORE_SLOT_A > FAKE_FLASH_BYTES - len) {
        return 0;
    }
    *offset = addr - HE36_STORE_SLOT_A;
    return 1;
}

static int fail_now(fake_store_fail_t point)
{
    if (s_fail_next != point) {
        return 0;
    }
    s_fail_next = FAKE_STORE_FAIL_NONE;
    return 1;
}

void fake_store_flash_reset(void)
{
    memset(s_flash, 0xFF, sizeof(s_flash));
    s_fail_next = FAKE_STORE_FAIL_NONE;
    s_final_read_armed = 0;
    s_fail_after_halfwords = 0u;
}

void fake_store_flash_fail_once(fake_store_fail_t failure)
{
    s_fail_next = failure;
    s_fail_after_halfwords = 0u;
}

void fake_store_flash_fail_after(fake_store_fail_t failure, uint32_t completed_halfwords)
{
    s_fail_next = failure;
    s_fail_after_halfwords = completed_halfwords;
}

const uint8_t *fake_store_flash_ptr(uint32_t addr, uint32_t len)
{
    uint32_t offset;

    return map_range(addr, len, &offset) ? &s_flash[offset] : NULL;
}

uint8_t *fake_store_flash_mut_ptr(uint32_t addr, uint32_t len)
{
    uint32_t offset;

    return map_range(addr, len, &offset) ? &s_flash[offset] : NULL;
}

int he36_flash_writable(uint32_t addr, uint32_t len)
{
    uint32_t offset;

    return map_range(addr, len, &offset);
}

int he36_flash_read(uint32_t addr, void *dst, uint32_t len)
{
    uint32_t offset;

    if (dst == NULL || !map_range(addr, len, &offset)) {
        return -1;
    }
    if (s_final_read_armed && fail_now(FAKE_STORE_FAIL_FINAL_READ)) {
        s_final_read_armed = 0;
        return -1;
    }
    memcpy(dst, &s_flash[offset], len);
    return 0;
}

int he36_flash_erase_sector(uint32_t addr)
{
    uint32_t offset;

    if ((addr & (HE36_STORE_SECTOR_SIZE - 1u)) != 0u ||
        !map_range(addr, HE36_STORE_SECTOR_SIZE, &offset)) {
        return -1;
    }
    if (fail_now(FAKE_STORE_FAIL_ERASE)) {
        uint32_t prefix = s_fail_after_halfwords < HE36_STORE_SECTOR_SIZE / 2u
            ? s_fail_after_halfwords : HE36_STORE_SECTOR_SIZE / 2u;
        memset(&s_flash[offset], 0xFF, prefix * 2u);
        s_fail_after_halfwords = 0u;
        return -1;
    }
    memset(&s_flash[offset], 0xFF, HE36_STORE_SECTOR_SIZE);
    return 0;
}

int he36_flash_erase_page(uint32_t addr)
{
    (void)addr;
    return -1;
}

int he36_flash_program(uint32_t addr, const void *src, uint32_t len)
{
    uint32_t offset;
    const uint8_t *bytes = (const uint8_t *)src;
    fake_store_fail_t point;

    if (src == NULL || (addr & 1u) != 0u || (len & 1u) != 0u ||
        !map_range(addr, len, &offset)) {
        return -1;
    }
    point = addr == HE36_STORE_SLOT_A || addr == HE36_STORE_SLOT_B
        ? FAKE_STORE_FAIL_PROGRAM_HEADER : FAKE_STORE_FAIL_PROGRAM_PAYLOAD;
    if (fail_now(point)) {
        /* Model power loss after a prefix of halfwords has reached NOR. */
        uint32_t prefix = s_fail_after_halfwords < len / 2u
            ? s_fail_after_halfwords : len / 2u;
        for (uint32_t i = 0; i < prefix * 2u; i++) {
            s_flash[offset + i] &= bytes[i];
        }
        s_fail_after_halfwords = 0u;
        return -1;
    }
    for (uint32_t i = 0; i < len; i++) {
        if ((s_flash[offset + i] & bytes[i]) != bytes[i]) {
            return -1;
        }
    }
    for (uint32_t i = 0; i < len; i++) {
        s_flash[offset + i] &= bytes[i];
    }
    return 0;
}

int he36_flash_verify(uint32_t addr, const void *src, uint32_t len)
{
    uint32_t offset;
    fake_store_fail_t point;

    if (src == NULL || !map_range(addr, len, &offset)) {
        return -1;
    }
    point = addr == HE36_STORE_SLOT_A || addr == HE36_STORE_SLOT_B
        ? FAKE_STORE_FAIL_VERIFY_HEADER : FAKE_STORE_FAIL_VERIFY_PAYLOAD;
    if (fail_now(point)) {
        return 1;
    }
    int rc = memcmp(&s_flash[offset], src, len) == 0 ? 0 : 1;
    if (rc == 0 && point == FAKE_STORE_FAIL_VERIFY_HEADER &&
        s_fail_next == FAKE_STORE_FAIL_FINAL_READ) {
        s_final_read_armed = 1;
    }
    return rc;
}

int he36_flash_blank(uint32_t addr, uint32_t len)
{
    uint32_t offset;

    if (!map_range(addr, len, &offset)) {
        return 0;
    }
    for (uint32_t i = 0; i < len; i++) {
        if (s_flash[offset + i] != 0xFFu) {
            return 0;
        }
    }
    return 1;
}

uint32_t he36_flash_errors(void)
{
    return 0u;
}

const he36_flash_stats_t *he36_flash_stats(void)
{
    return NULL;
}
