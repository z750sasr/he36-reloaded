/*
 * HE36 Reloaded - boot self test.
 *
 * Phase 1 has no verified I/O to exercise, so the self test concentrates on
 * the parts of the system that can be checked without assuming anything about
 * the board: SRAM integrity in the unused region, the CRC implementation, the
 * FPU, the time base, the achieved clock and the linker layout.
 */
#include "he36_regs.h"
#include "he36_platform.h"
#include "he36_mailbox.h"

/* Provided by the linker script. Declared as arrays so the compiler does not
 * assume the symbols address a single object (the vector table has 104 slots). */
extern uint32_t _ebss[];
extern uint32_t __stack_floor[];
extern const uint32_t _vector_base[104];

static const char k_crc_vector[] = "123456789";

static uint32_t test_ram(uint32_t *detail)
{
    uintptr_t start = ((uintptr_t)_ebss + 3u) & ~(uintptr_t)3u;
    uintptr_t end = ((uintptr_t)__stack_floor) & ~(uintptr_t)3u;
    uint32_t words = (uint32_t)((end - start) / 4u);
    uint32_t errors = 0u;

    if (words < 16u) {
        return 0u;
    }

    for (uintptr_t a = start; a < end; a += 4u) {
        *(volatile uint32_t *)a = 0xAAAAAAAAu;
    }
    for (uintptr_t a = start; a < end; a += 4u) {
        if (*(volatile uint32_t *)a != 0xAAAAAAAAu) {
            errors++;
        }
    }
    for (uintptr_t a = start; a < end; a += 4u) {
        *(volatile uint32_t *)a = 0x55555555u;
    }
    for (uintptr_t a = start; a < end; a += 4u) {
        if (*(volatile uint32_t *)a != 0x55555555u) {
            errors++;
        }
    }
    for (uintptr_t a = start; a < end; a += 4u) {
        *(volatile uint32_t *)a = 0u;
    }

    detail[0] = words;
    detail[1] = errors;
    return errors == 0u ? HE36_SELFTEST_RAM : 0u;
}

static uint32_t test_crc(void)
{
    return he36_crc32(k_crc_vector, sizeof(k_crc_vector) - 1u) == 0xCBF43926u
               ? HE36_SELFTEST_CRC
               : 0u;
}

static uint32_t test_fpu(void)
{
    volatile float a = 1.5f;
    volatile float b = 2.25f;
    volatile float product = a * b;

    return product == 3.375f ? HE36_SELFTEST_FPU : 0u;
}

static uint32_t test_tick(uint32_t *detail)
{
    uint64_t t0 = he36_ticks();
    for (volatile uint32_t i = 0u; i < 1000u; i++) {
        /* burn a little time */
    }
    uint64_t t1 = he36_ticks();

    detail[2] = (uint32_t)(t1 - t0);
    if (t1 <= t0) {
        return 0u;
    }
    /* 1000 iterations must take well under 100 ms on any supported clock. */
    return ((t1 - t0) < (uint64_t)he36_clock_hz()) ? HE36_SELFTEST_TICK : 0u;
}

static uint32_t test_clock(void)
{
    const he36_clock_info_t *ci = he36_clock_info();

    if (ci->degraded != 0u) {
        return 0u;
    }
    return ci->sysclk_hz == HE36_SYSCLK_HZ ? HE36_SELFTEST_CLOCK : 0u;
}

static uint32_t test_layout(uint32_t *detail)
{
    uintptr_t bss_end = (uintptr_t)_ebss;
    uintptr_t floor = (uintptr_t)__stack_floor;
    uint32_t free_bytes;

    if (bss_end >= floor) {
        detail[3] = 0u;
        return 0u;
    }
    free_bytes = (uint32_t)(floor - bss_end);
    detail[3] = free_bytes;
    return free_bytes >= 1024u ? HE36_SELFTEST_LAYOUT : 0u;
}

static uint32_t test_vectors(void)
{
    /* Slots 2..103 must all point into fast flash. */
    for (unsigned slot = 2u; slot < 104u; slot++) {
        if (_vector_base[slot] < 0x08000000u || _vector_base[slot] >= 0x08020000u) {
            return 0u;
        }
    }
    return HE36_SELFTEST_VECTOR;
}

uint32_t he36_selftest_run(uint32_t detail[4])
{
    uint32_t status;

    for (unsigned i = 0; i < 4u; i++) {
        detail[i] = 0u;
    }

    status = test_ram(detail);
    status |= test_crc();
    status |= test_fpu();
    status |= test_tick(detail);
    status |= test_clock();
    status |= test_layout(detail);
    status |= test_vectors();
    return status;
}
