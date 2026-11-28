#include "he36_flash.h"
#include "he36_regs.h"
#include "test_framework.h"
#include "fake_flash_controller.h"

#include <stdint.h>
#include <string.h>

void test_flash_controller(void)
{
    const uint32_t base = HE36_CONFIG_START;
    const uint32_t sector_b = HE36_STORE_SLOT_B;
    uint8_t bytes[8] = {0x00u, 0x00u, 0x35u, 0x12u,
                        0xFFu, 0xFFu, 0x39u, 0xE3u};
    uint8_t readback[sizeof(bytes)] = {0};
    uint8_t halfword[2] = {0x00u, 0x00u};
    const he36_flash_stats_t *stats;
    uint32_t erases_before;
    uint32_t programs_before;

    fake_flash_controller_reset();

    HE36_CHECK_EQ(he36_flash_writable(base, 1u), 1);
    HE36_CHECK_EQ(he36_flash_writable(HE36_FAST_FLASH_START, 1u), 0);
    HE36_CHECK_EQ(he36_flash_writable(HE36_SLOW_FLASH_END - 1u, 2u), 0);
    HE36_CHECK_EQ(he36_flash_erase_sector(base + 1u), -1);
    HE36_CHECK_EQ(he36_flash_erase_page(base + 1u), -1);
    HE36_CHECK_EQ(he36_flash_program(base, bytes, 3u), -1);
    HE36_CHECK_EQ(he36_flash_program(base + 1u, bytes, 2u), -1);
    HE36_CHECK_EQ(he36_flash_program(base, NULL, 2u), -1);
    HE36_CHECK_EQ(he36_flash_program(HE36_FAST_FLASH_START, bytes, 2u), -1);

    HE36_CHECK_EQ(he36_flash_blank(base, sizeof(bytes)), 1);
    HE36_CHECK_EQ(he36_flash_program(base, bytes, sizeof(bytes)), 0);
    HE36_CHECK_EQ(fake_flash_controller_program_count(), 3);
    HE36_CHECK_EQ(he36_flash_read(base, readback, sizeof(readback)), 0);
    HE36_CHECK(memcmp(bytes, readback, sizeof(bytes)) == 0);
    HE36_CHECK_EQ(he36_flash_verify(base, bytes, sizeof(bytes)), 0);
    readback[3] ^= 1u;
    HE36_CHECK_EQ(he36_flash_verify(base, readback, sizeof(readback)), 1);
    HE36_CHECK_EQ(he36_flash_verify(base, bytes, 0u), -1);
    HE36_CHECK_EQ(he36_flash_read(base, NULL, sizeof(readback)), -1);

    programs_before = fake_flash_controller_program_count();
    HE36_CHECK_EQ(he36_flash_program(base, halfword, sizeof(halfword)), 0);
    HE36_CHECK_EQ(fake_flash_controller_program_count(), programs_before);
    HE36_CHECK_EQ(fake_flash_controller_is_locked(), 1);
    HE36_CHECK_EQ(fake_flash_controller_operation_bits_clear(), 1);

    HE36_CHECK_EQ(he36_flash_erase_sector(base), 0);
    HE36_CHECK_EQ(fake_flash_controller_erase_count(), 1);
    HE36_CHECK_EQ(fake_flash_controller_last_address(), base);
    HE36_CHECK_EQ(he36_flash_blank(base, HE36_STORE_SECTOR_SIZE), 1);
    HE36_CHECK_EQ(fake_flash_controller_is_locked(), 1);
    HE36_CHECK_EQ(fake_flash_controller_operation_bits_clear(), 1);

    HE36_CHECK_EQ(he36_flash_erase_page(sector_b), 0);
    HE36_CHECK_EQ(fake_flash_controller_erase_count(), 2);
    HE36_CHECK_EQ(he36_flash_blank(sector_b, HE36_FLASH_PAGE_SIZE), 1);

    fake_flash_controller_reset();
    fake_flash_controller_mode(FAKE_FLASH_MODE_LOCK_FAILURE);
    HE36_CHECK_EQ(he36_flash_erase_sector(base), -1);
    HE36_CHECK_EQ(fake_flash_controller_key_count(), 2);
    HE36_CHECK_EQ(fake_flash_controller_is_locked(), 1);

    fake_flash_controller_reset();
    fake_flash_controller_mode(FAKE_FLASH_MODE_ERASE_NEVER_START);
    erases_before = fake_flash_controller_erase_count();
    HE36_CHECK_EQ(he36_flash_erase_sector(base), -1);
    HE36_CHECK_EQ(fake_flash_controller_erase_count(), erases_before);
    HE36_CHECK_EQ(fake_flash_controller_is_locked(), 1);
    HE36_CHECK_EQ(fake_flash_controller_operation_bits_clear(), 1);

    fake_flash_controller_reset();
    fake_flash_controller_mode(FAKE_FLASH_MODE_PROGRAM_NEVER_START);
    HE36_CHECK_EQ(he36_flash_program(base, halfword, sizeof(halfword)), -1);
    HE36_CHECK_EQ(fake_flash_controller_is_locked(), 1);
    HE36_CHECK_EQ(fake_flash_controller_operation_bits_clear(), 1);

    fake_flash_controller_reset();
    fake_flash_controller_mode(FAKE_FLASH_MODE_ERASE_WRITE_PROTECT);
    HE36_CHECK_EQ(he36_flash_erase_sector(base), -1);
    HE36_CHECK_EQ(fake_flash_controller_is_locked(), 1);
    HE36_CHECK_EQ(fake_flash_controller_operation_bits_clear(), 1);

    fake_flash_controller_reset();
    fake_flash_controller_mode(FAKE_FLASH_MODE_PROGRAM_WRITE_PROTECT);
    HE36_CHECK_EQ(he36_flash_program(base, halfword, sizeof(halfword)), -1);
    HE36_CHECK_EQ(fake_flash_controller_is_locked(), 1);
    HE36_CHECK_EQ(fake_flash_controller_operation_bits_clear(), 1);

    fake_flash_controller_reset();
    fake_flash_controller_mode(FAKE_FLASH_MODE_ERASE_STUCK_BUSY);
    HE36_CHECK_EQ(he36_flash_erase_page(sector_b), -1);
    HE36_CHECK_EQ(fake_flash_controller_is_locked(), 1);
    HE36_CHECK_EQ(fake_flash_controller_operation_bits_clear(), 1);

    fake_flash_controller_reset();
    fake_flash_controller_mode(FAKE_FLASH_MODE_PROGRAM_STUCK_BUSY);
    HE36_CHECK_EQ(he36_flash_program(base, halfword, sizeof(halfword)), -1);
    HE36_CHECK_EQ(fake_flash_controller_is_locked(), 1);
    HE36_CHECK_EQ(fake_flash_controller_operation_bits_clear(), 1);

    stats = he36_flash_stats();
    HE36_CHECK(stats != NULL);
    if (stats != NULL) {
        HE36_CHECK_EQ(stats->timeouts, 2);
        HE36_CHECK_EQ(stats->wprot_errors, 2);
        HE36_CHECK_EQ(stats->operation_errors, 3);
        HE36_CHECK(stats->start_spins_max >= 200000u);
        HE36_CHECK_EQ(he36_flash_errors(), 7);
    }
}
