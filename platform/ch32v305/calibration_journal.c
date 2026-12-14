#include "he36_calibration_journal.h"

#include <string.h>
#include "he36_platform.h"
#include "he36_store.h"

enum { DATA_MAGIC = 0x31433648u, COMMIT_MAGIC = 0x314B3648u, SCHEMA = 1,
       HEADER = 24, CRC_OFFSET = 252, RECORD_BYTES = 6 };
_Static_assert(HEADER + HE36_CAL_KEYS * RECORD_BYTES <= CRC_OFFSET, "data page fit");
_Static_assert(20 <= CRC_OFFSET, "commit page fit");

typedef union {
    uint32_t words[HE36_CAL_PAGE_BYTES / 4u];
    uint8_t bytes[HE36_CAL_PAGE_BYTES];
} cal_page_t;

static cal_page_t staged;
static uint32_t map_signature, tuning_signature, generation;
static unsigned newest, target, step;
static uint16_t replaceable;
static he36_cal_save_t status;
static bool protected;

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)get16(p) | ((uint32_t)get16(p + 2) << 16);
}

static void put16(uint8_t *p, uint16_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

static void put32(uint8_t *p, uint32_t value)
{
    put16(p, (uint16_t)value);
    put16(p + 2, (uint16_t)(value >> 16));
}

static uint32_t slot_address(unsigned slot)
{
    return HE36_CAL_FLASH_START + slot * HE36_CAL_SLOT_BYTES;
}

bool he36_cal_page_address(uint32_t address)
{
    return address >= HE36_CAL_FLASH_START &&
           address <= HE36_CAL_FLASH_END - HE36_CAL_PAGE_BYTES &&
           address % HE36_CAL_PAGE_BYTES == 0;
}

static const uint8_t *flash(uint32_t address)
{
#ifdef HE36_CAL_TEST
    return he36_cal_test_address(address);
#else
    return (const uint8_t *)(uintptr_t)address;
#endif
}

static bool blank(const uint8_t *page)
{
    for (unsigned i = 0; i < HE36_CAL_PAGE_BYTES; i += 4) {
        const uint32_t word = get32(page + i);
        if (word != UINT32_MAX && word != 0xE339E339u)
            return false;
    }
    return true;
}

static bool decode(unsigned slot, he36_cal_snapshot_t *snapshot)
{
    const uint8_t *data = flash(slot_address(slot));
    const uint8_t *commit = data + HE36_CAL_PAGE_BYTES;
    if (get32(data) != DATA_MAGIC || get16(data + 4) != SCHEMA ||
        data[6] != RECORD_BYTES || data[7] != HE36_CAL_KEYS ||
        get16(data + 20) != HE36_CAL_CURVE_ID || data[22] > 1 || data[23] != 0 ||
        get32(data + CRC_OFFSET) != he36_crc32(data, CRC_OFFSET) ||
        get32(commit) != COMMIT_MAGIC || get16(commit + 4) != SCHEMA ||
        get16(commit + 6) != slot || get32(commit + 8) != get32(data + 8) ||
        get32(commit + 12) != get32(data + CRC_OFFSET) ||
        get32(commit + CRC_OFFSET) != he36_crc32(commit, CRC_OFFSET))
        return false;

    for (unsigned key = 0; key < HE36_CAL_KEYS; ++key) {
        const uint8_t *p = data + HEADER + key * RECORD_BYTES;
        const he36_cal_record_t record = {get16(p), get16(p + 2), get16(p + 4)};
        if (!he36_cal_valid(record))
            return false;
        if (snapshot)
            snapshot->keys[key] = record;
    }
    if (snapshot)
        snapshot->automatic = data[22] != 0;
    return true;
}

bool he36_cal_journal_load(he36_cal_snapshot_t *snapshot, uint32_t mapping, uint32_t tuning)
{
    map_signature = mapping;
    tuning_signature = tuning;
    newest = HE36_CAL_SLOTS;
    generation = 0;
    status = HE36_CAL_SAVE_NONE;
    replaceable = 0;
    protected = false;
    for (unsigned slot = 0; slot < HE36_CAL_SLOTS; ++slot) {
        const uint8_t *data = flash(slot_address(slot));
        const uint8_t *commit = data + HE36_CAL_PAGE_BYTES;
        /* A recognized torn journal page may be reused. Preserve unknown
         * contents, including both documented legacy-store sector headers. */
        const bool data_owned = get32(data) == DATA_MAGIC || blank(data);
        const bool commit_owned = get32(commit) == COMMIT_MAGIC || blank(commit);
        if (data_owned && commit_owned)
            replaceable |= (uint16_t)(1u << slot);
        if (get32(data) == HE36_STORE_MAGIC ||
            (!data_owned || !commit_owned))
            protected = true;
        if (!decode(slot, NULL))
            continue;
        const uint32_t sequence = get32(data + 8);
        const uint32_t delta = sequence - generation;
        if (newest == HE36_CAL_SLOTS || (delta != 0u && delta < 0x80000000u)) {
            newest = slot;
            generation = sequence;
        }
    }
    if (newest == HE36_CAL_SLOTS)
        return false;
    const uint8_t *data = flash(slot_address(newest));
    return get32(data + 12) == mapping && get32(data + 16) == tuning &&
           decode(newest, snapshot);
}

bool he36_cal_journal_has_record(void) { return newest < HE36_CAL_SLOTS; }

bool he36_cal_journal_writable(void)
{
#if defined(HE36_CALIBRATION_FLASH_WRITES) || defined(HE36_CAL_TEST)
    const uint16_t keep = newest < HE36_CAL_SLOTS ? (uint16_t)(1u << newest) : 0u;
    return !protected && (replaceable & (uint16_t)~keep) != 0u;
#else
    return false;
#endif
}

bool he36_cal_journal_begin(const he36_cal_snapshot_t *snapshot)
{
    if (status == HE36_CAL_SAVE_BUSY)
        return false;
    if (!he36_cal_journal_writable()) {
        status = HE36_CAL_SAVE_PROTECTED;
        return false;
    }
    memset(staged.bytes, 0, sizeof(staged));
    put32(staged.bytes, DATA_MAGIC);
    put16(staged.bytes + 4, SCHEMA);
    staged.bytes[6] = RECORD_BYTES;
    staged.bytes[7] = HE36_CAL_KEYS;
    put32(staged.bytes + 8, generation + 1u);
    put32(staged.bytes + 12, map_signature);
    put32(staged.bytes + 16, tuning_signature);
    put16(staged.bytes + 20, HE36_CAL_CURVE_ID);
    staged.bytes[22] = snapshot->automatic;
    for (unsigned key = 0; key < HE36_CAL_KEYS; ++key) {
        const he36_cal_record_t record = snapshot->keys[key];
        uint8_t *p = staged.bytes + HEADER + key * RECORD_BYTES;
        if (!he36_cal_valid(record)) {
            status = HE36_CAL_SAVE_ERROR;
            return false;
        }
        put16(p, record.rest);
        put16(p + 2, record.bottom);
        put16(p + 4, record.flags);
    }
    if (newest < HE36_CAL_SLOTS &&
        memcmp(staged.bytes + 12, flash(slot_address(newest)) + 12, CRC_OFFSET - 12) == 0) {
        status = HE36_CAL_SAVE_DONE;
        return true;
    }
    put32(staged.bytes + CRC_OFFSET, he36_crc32(staged.bytes, CRC_OFFSET));
    target = newest < HE36_CAL_SLOTS ? newest : HE36_CAL_SLOTS - 1u;
    do {
        target = (target + 1u) % HE36_CAL_SLOTS;
    } while ((replaceable & (1u << target)) == 0u);
    step = 0;
    status = HE36_CAL_SAVE_BUSY;
    return true;
}

he36_cal_save_t he36_cal_journal_status(void) { return status; }
uint32_t he36_cal_journal_generation(void) { return generation; }

void he36_cal_journal_step(void)
{
#if defined(HE36_CALIBRATION_FLASH_WRITES) || defined(HE36_CAL_TEST)
    if (status != HE36_CAL_SAVE_BUSY)
        return;
    const uint32_t address = slot_address(target);
    const uint32_t commit_address = address + HE36_CAL_PAGE_BYTES;
    int result;
    switch (step++) {
    case 0:
        result = he36_flash_calibration_page(commit_address, NULL);
        if (!blank(flash(commit_address)))
            result = -1;
        break;
    case 1:
        result = he36_flash_calibration_page(address, NULL);
        if (!blank(flash(address)))
            result = -1;
        break;
    case 2:
        result = he36_flash_calibration_page(address, staged.words);
        if (memcmp(flash(address), staged.bytes, sizeof(staged)) != 0)
            result = -1;
        break;
    default: {
        cal_page_t commit = {0};
        put32(commit.bytes, COMMIT_MAGIC);
        put16(commit.bytes + 4, SCHEMA);
        put16(commit.bytes + 6, (uint16_t)target);
        put32(commit.bytes + 8, generation + 1u);
        put32(commit.bytes + 12, get32(staged.bytes + CRC_OFFSET));
        put32(commit.bytes + CRC_OFFSET, he36_crc32(commit.bytes, CRC_OFFSET));
        result = he36_flash_calibration_page(commit_address, commit.words);
        if (result == 0 && memcmp(flash(commit_address), commit.bytes, sizeof(commit)) == 0 &&
            decode(target, NULL)) {
            newest = target;
            ++generation;
            status = HE36_CAL_SAVE_DONE;
        } else {
            result = -1;
        }
        break;
    }
    }
    if (result != 0) {
        /* Reassess ownership on the next boot rather than touching a slot
         * with a partially erased or unrecognizable header again this boot. */
        replaceable &= (uint16_t)~(1u << target);
        status = HE36_CAL_SAVE_ERROR;
    }
#endif
}
