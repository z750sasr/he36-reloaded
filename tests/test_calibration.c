#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "he36_calibration_journal.h"
#include "he36_platform.h"
#include "he36_store.h"

static uint8_t flash_bytes[HE36_CAL_FLASH_END - HE36_CAL_FLASH_START];
static unsigned operations, interrupt_at, interrupted_bytes;
static uint32_t clock_ms;
static const uint32_t mapping = 12, tuning = 34;

static void blank_bytes(uint8_t *bytes, unsigned length)
{
    for (unsigned i = 0; i < length; ++i)
        bytes[i] = (i & 1u) ? 0xe3 : 0x39;
}

static void clear_flash(void)
{
    blank_bytes(flash_bytes, sizeof(flash_bytes));
    operations = interrupt_at = interrupted_bytes = 0;
}

const uint8_t *he36_cal_test_address(uint32_t address)
{
    assert(he36_cal_page_address(address));
    return flash_bytes + address - HE36_CAL_FLASH_START;
}

int he36_flash_calibration_page(uint32_t address, const uint32_t *page)
{
    assert(he36_cal_page_address(address));
    const bool interrupted = ++operations == interrupt_at;
    const unsigned bytes = interrupted ? interrupted_bytes : HE36_CAL_PAGE_BYTES;
    uint8_t *destination = flash_bytes + address - HE36_CAL_FLASH_START;
    if (page)
        memcpy(destination, page, bytes);
    else
        blank_bytes(destination, bytes);
    return interrupted ? -1 : 0;
}

static void put32(uint8_t *p, uint32_t word)
{
    for (unsigned i = 0; i < 4; ++i)
        p[i] = (uint8_t)(word >> (8u * i));
}

static he36_cal_snapshot_t snapshot(uint16_t rest)
{
    he36_cal_snapshot_t set = {.automatic = true};
    for (unsigned i = 0; i < HE36_CAL_KEYS; ++i) {
        set.keys[i] = (he36_cal_record_t){rest, (uint16_t)(rest + 900u),
                                        HE36_CAL_REST | HE36_CAL_BOTTOM};
    }
    return set;
}

static void commit_snapshot(const he36_cal_snapshot_t *set)
{
    assert(he36_cal_journal_begin(set));
    for (unsigned step = 0; step < 4; ++step)
        he36_cal_journal_step();
    assert(he36_cal_journal_status() == HE36_CAL_SAVE_DONE);
}

static void init(const uint16_t legacy[HE36_CAL_KEYS])
{
    clock_ms = 0;
    he36_cal_init(1355, 900, legacy, mapping, tuning, clock_ms);
}

static bool reading(unsigned key, uint16_t logical, unsigned duration, bool active)
{
    bool ready = false;
    for (unsigned i = 0; i < duration; i += 2u) {
        clock_ms += 2u;
        he36_cal_tick(clock_ms);
        const he36_cal_input_t sample = he36_cal_input(key, HE36_CAL_ADC_MAX - logical,
                                                       logical, logical, active);
        const he36_cal_record_t record = he36_cal_record(key);
        assert(sample.rest == record.rest && sample.bottom == record.bottom);
        assert(sample.distance == (sample.armed ? he36_cal_distance(key, logical) : 0u));
        ready = sample.armed;
    }
    return ready;
}

static void cycle(unsigned key, uint16_t rest, uint16_t peak)
{
    reading(key, peak, 20, true);
    reading(key, rest, 24, false);
}

static unsigned command(uint8_t op, uint8_t key, uint8_t arg, uint8_t result[64])
{
    const uint8_t req[64] = {HE36_CAL_COMMAND, HE36_CAL_VERSION, op, 7, 0, 0, 0, key, arg};
    he36_cal_command(req, result);
    assert(result[0] == HE36_CAL_COMMAND && result[1] == HE36_CAL_VERSION);
    assert(result[2] == op && result[4] == 7);
    return result[3];
}

static void math_and_generation(void)
{
    const he36_cal_record_t a = {1195, 2095, 0}, b = {1355, 2055, 0};
    assert(HE36_CAL_ADC_MAX - a.rest == 2900 && HE36_CAL_ADC_MAX - b.rest == 2740);
    assert(he36_cal_normalize(1645, a, he36_cal_gain(900)) ==
           he36_cal_normalize(1705, b, he36_cal_gain(700)));
    assert(he36_cal_normalize(0, b, he36_cal_gain(700)) == 0);
    assert(he36_cal_normalize(4095, a, he36_cal_gain(900)) == 1023);
    assert(!he36_cal_valid((he36_cal_record_t){1000, 1000, 0}));
    assert(!he36_cal_valid((he36_cal_record_t){1000, 999, 0}));
    assert(!he36_cal_valid((he36_cal_record_t){1000, 1119, 0}));
    assert(!he36_cal_valid((he36_cal_record_t){1000, 4096, 0}));
    assert(!he36_cal_valid((he36_cal_record_t){1, HE36_CAL_MAX_SPAN + 2, 0}));
    assert(!he36_cal_valid((he36_cal_record_t){1000, 2000, HE36_CAL_BOTTOM}));
    assert(he36_cal_gain(0) == 0);
    for (unsigned span = HE36_CAL_MIN_SPAN; span <= HE36_CAL_ADC_MAX; ++span) {
        const he36_cal_record_t endpoints = {0, (uint16_t)span, 0};
        const uint32_t gain = he36_cal_gain((uint16_t)span);
        for (unsigned adc = 0; adc <= span; ++adc)
            assert(he36_cal_normalize((uint16_t)adc, endpoints, gain) == adc * 1023u / span);
    }

    const uint16_t legacy[HE36_CAL_KEYS] = {0};
    clear_flash();
    init(legacy);
    assert(he36_cal_bank(UINT32_MAX));
    assert(he36_cal_bank(0));
    assert(!he36_cal_bank(0));
    assert(!he36_cal_bank(UINT32_MAX));
    assert(he36_cal_bank(3));
    uint8_t report[64];
    assert(command(HE36_CAL_STATUS, 0, 0, report) == 0 && report[17] == 1);
    uint8_t distance = 0;
    for (uint16_t value = 0; value <= HE36_CAL_ADC_MAX; ++value) {
        assert(distance <= he36_cal_distance(0, value));
        distance = he36_cal_distance(0, value);
    }
    assert(distance == UINT8_MAX);
}

static void observation(void)
{
    uint16_t legacy[HE36_CAL_KEYS] = {0};
    uint8_t report[64];
    clear_flash();
    legacy[0] = 0x8000u | 760u;
    legacy[1] = 0x1000u | 930u;
    init(legacy);
    assert(he36_cal_legacy_span(0) == legacy[0] && !he36_cal_legacy_span(1));
    assert(!reading(0, 1800, 600, false));
    assert(!(he36_cal_record(0).flags & HE36_CAL_REST));
    assert(reading(0, 1195, 360, false));
    assert(he36_cal_record(0).rest == 1195 && he36_cal_record(0).bottom == 1955);
    assert(he36_cal_record(0).flags & HE36_CAL_MANUAL);
    assert(command(HE36_CAL_LOCK, 0, 0, report) == 0);
    assert(!he36_cal_legacy_span(0));
    assert(reading(0, 1195, 320, false));
    assert(command(HE36_CAL_LOCK, 0, 1, report) == 0);
    assert(reading(0, 1195, 320, false));
    for (unsigned i = 0; i < 3; ++i)
        cycle(0, 1195, 2150);
    assert(he36_cal_record(0).bottom == 1955);

    assert(reading(1, 1355, 340, false));
    assert(he36_cal_distance(1, 1355) == 0);
    const uint16_t bottom = he36_cal_record(1).bottom;
    reading(1, 1371, 2000, false);
    assert(he36_cal_record(1).rest > 1355 && he36_cal_record(1).rest <= 1359);
    reading(1, 1339, 5000, false);
    const uint16_t rest = he36_cal_record(1).rest;
    assert(rest < 1355);
    assert(he36_cal_record(1).bottom - rest == bottom - 1355);
    reading(1, 1700, 1500, false);
    reading(1, 2300, 2, true);
    reading(1, rest, 32, false);
    for (unsigned i = 0; i < 3; ++i)
        cycle(1, rest, 1910);
    assert(he36_cal_record(1).rest == rest);
    assert(he36_cal_record(1).bottom - rest == 900);
    for (unsigned i = 0; i < 3; ++i)
        cycle(1, rest, 2290);
    assert(he36_cal_record(1).bottom == 2290);
    assert(he36_cal_record(1).flags & HE36_CAL_BOTTOM);

    assert(he36_cal_start(1));
    assert(!reading(1, 1600, 250, false));
    assert(he36_cal_progress(1) == HE36_CAL_WAIT_PRESS);
    reading(1, 1320, 250, false);
    for (unsigned i = 0; i < 3; ++i)
        cycle(1, 1320, 2250);
    assert(he36_cal_progress(1) == HE36_CAL_COMPLETE);
    assert(he36_cal_apply());
    assert(he36_cal_record(1).rest == 1320 && he36_cal_record(1).bottom == 2250);
    assert(he36_cal_record(0).rest == 1195);
    assert(he36_cal_start(1));
    assert(!reading(1, HE36_CAL_ADC_MAX, 8, false));
    assert(he36_cal_progress(1) == HE36_CAL_INVALID);
    assert(!he36_cal_apply());
    he36_cal_cancel();
    assert(!he36_cal_guided() && he36_cal_record(1).rest == 1320);
    assert(he36_cal_start(HE36_CAL_KEYS));
    he36_cal_tick(clock_ms + 180000u);
    assert(!he36_cal_guided());
    assert(command(HE36_CAL_STATUS, 0, 0, report) == 0 && report[13] == 1);
    assert(command(HE36_CAL_PAGE, 35, 0, report) == 0 && report[13] == 1);
    assert(command(HE36_CAL_KEY, 36, 0, report) == 1);
    assert(command(HE36_CAL_KEY, 0, 9, report) == 1);
}

static void journal(void)
{
    clear_flash();
    he36_cal_snapshot_t loaded;
    const he36_cal_snapshot_t original = snapshot(1200), next = snapshot(1210);
    assert(!he36_cal_journal_load(&loaded, mapping, tuning));
    assert(he36_cal_journal_writable());
    assert(!he36_cal_page_address(HE36_CAL_FLASH_START - HE36_CAL_PAGE_BYTES));
    assert(he36_cal_page_address(HE36_CAL_FLASH_START));
    assert(!he36_cal_page_address(HE36_CAL_FLASH_START + 1));
    assert(he36_cal_page_address(HE36_CAL_FLASH_END - HE36_CAL_PAGE_BYTES));
    assert(!he36_cal_page_address(HE36_CAL_FLASH_END));
    assert(!he36_cal_page_address(UINT32_MAX));
    commit_snapshot(&original);
    assert(operations == 4 && he36_cal_journal_generation() == 1);
    commit_snapshot(&original);
    assert(operations == 4 && he36_cal_journal_generation() == 1);

    uint8_t backup[sizeof(flash_bytes)];
    memcpy(backup, flash_bytes, sizeof(backup));
    const unsigned cuts[] = {0, 2, 64, 255};
    for (unsigned operation = 1; operation <= 4; ++operation) {
        for (unsigned cut = 0; cut < sizeof(cuts) / sizeof(cuts[0]); ++cut) {
            memcpy(flash_bytes, backup, sizeof(backup));
            assert(he36_cal_journal_load(&loaded, mapping, tuning));
            operations = 0;
            interrupt_at = operation;
            interrupted_bytes = cuts[cut];
            assert(he36_cal_journal_begin(&next));
            for (unsigned step = 0; step < 4; ++step)
                he36_cal_journal_step();
            assert(he36_cal_journal_status() == HE36_CAL_SAVE_ERROR);
            assert(he36_cal_journal_load(&loaded, mapping, tuning));
            assert(loaded.keys[0].rest == 1200 && he36_cal_journal_generation() == 1);
        }
    }
    memcpy(flash_bytes, backup, sizeof(backup));
    assert(he36_cal_journal_load(&loaded, mapping, tuning));
    interrupt_at = 0;
    for (unsigned i = 0; i < HE36_CAL_SLOTS + 4; ++i) {
        const he36_cal_snapshot_t newer = snapshot((uint16_t)(1210 + i));
        commit_snapshot(&newer);
    }
    assert(he36_cal_journal_generation() == HE36_CAL_SLOTS + 5);
    uint8_t full[sizeof(flash_bytes)];
    memcpy(full, flash_bytes, sizeof(full));
    for (unsigned op = 1; op <= 2; ++op) {
        interrupt_at = op;
        interrupted_bytes = 128;
        operations = 0;
        const he36_cal_snapshot_t fresh = snapshot(1255);
        assert(he36_cal_journal_begin(&fresh));
        for (unsigned step = 0; step < 4; ++step)
            he36_cal_journal_step();
        assert(he36_cal_journal_status() == HE36_CAL_SAVE_ERROR);
        assert(he36_cal_journal_load(&loaded, mapping, tuning));
        assert(loaded.keys[0].rest == 1229);
        memcpy(flash_bytes, full, sizeof(full));
        assert(he36_cal_journal_load(&loaded, mapping, tuning));
    }
    interrupt_at = 0;
    assert(!he36_cal_journal_load(&loaded, mapping, tuning + 1));
    assert(he36_cal_journal_load(&loaded, mapping, tuning));
    assert(loaded.keys[0].rest == 1229);
    flash_bytes[4 * HE36_CAL_SLOT_BYTES + 24] ^= 1;
    assert(he36_cal_journal_load(&loaded, mapping, tuning));
    assert(loaded.keys[0].rest == 1228);
    put32(flash_bytes + 5 * HE36_CAL_SLOT_BYTES, HE36_STORE_MAGIC);
    assert(he36_cal_journal_load(&loaded, mapping, tuning));
    assert(!he36_cal_journal_writable() && !he36_cal_journal_begin(&next));

    memcpy(flash_bytes, backup, sizeof(backup));
    put32(flash_bytes + 8, UINT32_MAX);
    const uint32_t crc = he36_crc32(flash_bytes, 252);
    put32(flash_bytes + 252, crc);
    uint8_t *commit = flash_bytes + HE36_CAL_PAGE_BYTES;
    put32(commit + 8, UINT32_MAX);
    put32(commit + 12, crc);
    put32(commit + 252, he36_crc32(commit, 252));
    assert(he36_cal_journal_load(&loaded, mapping, tuning));
    assert(he36_cal_journal_generation() == UINT32_MAX);
    commit_snapshot(&next);
    assert(he36_cal_journal_load(&loaded, mapping, tuning));
    assert(he36_cal_journal_generation() == 0 && loaded.keys[0].rest == 1210);

    const uint16_t legacy[HE36_CAL_KEYS] = {0};
    init(legacy);
    assert(!reading(0, 1600, 600, false));
    assert(he36_cal_record(0).rest == 1210);
    assert(!reading(0, 1225, 360, false));
    assert(reading(0, 1210, 360, false));
    assert(!reading(0, 0, 8, false));
    assert(he36_cal_record(0).flags & HE36_CAL_WARN);
    assert(reading(0, 1210, 360, false));
    he36_cal_discontinue();
    assert(!reading(0, 1600, 100, false));

    flash_bytes[0] ^= 1;
    flash_bytes[HE36_CAL_SLOT_BYTES] ^= 1;
    init(legacy);
    assert(!(he36_cal_record(0).flags & HE36_CAL_REST));
}

static void save_coalescing(void)
{
    const uint16_t legacy[HE36_CAL_KEYS] = {0};
    clear_flash();
    init(legacy);
    for (unsigned t = 2; t <= 400; t += 2) {
        he36_cal_tick(t);
        for (unsigned i = 0; i < HE36_CAL_KEYS; ++i)
            he36_cal_sample(i, 2740, 1355, 1355, false);
    }
    uint8_t report[64];
    assert(command(HE36_CAL_SAVE, 0, 0, report) == 0);
    assert(command(HE36_CAL_SAVE, 0, 0, report) == 2);
    for (unsigned t = 402; t <= 700; t += 2) {
        he36_cal_tick(t);
        for (unsigned i = 0; i < HE36_CAL_KEYS; ++i)
            he36_cal_sample(i, 2740, 1355, 1355, false);
        if (he36_cal_page_ready())
            he36_cal_page_service();
    }
    assert(command(HE36_CAL_SAVE_STATUS, 0, 0, report) == 0);
    assert(report[12] == HE36_CAL_SAVE_DONE && report[13] == 7 && operations == 4);
    assert(command(HE36_CAL_STATUS, 0, 0, report) == 0 && report[15] == 0);
}

int main(void)
{
    math_and_generation();
    observation();
    journal();
    save_coalescing();
    puts("Adaptive calibration math, observation, protocol, and journal tests passed");
    return 0;
}
