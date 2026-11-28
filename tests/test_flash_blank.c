/*
 * The erased-array rule for this die, tested where it can be tested: as a
 * predicate, on the host.
 *
 * Why this exists: he36_flash_blank() used to accept only 0xFF, but an
 * unprogrammed CH32V305 word reads 0xE339E339 (WCH CH32V30x flash example,
 * EVT/EXAM/FLASH/FLASH_Program). Every blank check on this part therefore
 * failed, and he36_store_erase() reported a failure on a sector that had in
 * fact been erased.
 */
#include "he36_flash.h"
#include "test_framework.h"

void test_flash_blank(void)
{
    /* 0xFF is what a "normal" flash part reads; accepted everywhere. */
    HE36_CHECK(he36_flash_blank_byte(0u, 0xFFu));
    HE36_CHECK(he36_flash_blank_byte(1u, 0xFFu));
    HE36_CHECK(he36_flash_blank_byte(4095u, 0xFFu));

    /* The pattern this die actually produces, byte by byte. */
    HE36_CHECK(he36_flash_blank_byte(0u, 0x39u));
    HE36_CHECK(he36_flash_blank_byte(1u, 0xE3u));
    HE36_CHECK(he36_flash_blank_byte(2u, 0x39u));
    HE36_CHECK(he36_flash_blank_byte(3u, 0xE3u));

    /* Swapped bytes are not the pattern: a blank check must not bless them. */
    HE36_CHECK(!he36_flash_blank_byte(0u, 0xE3u));
    HE36_CHECK(!he36_flash_blank_byte(1u, 0x39u));

    /* Any programmed byte makes the region non-blank. */
    for (unsigned value = 0u; value < 256u; value++) {
        uint8_t byte = (uint8_t)value;

        if (byte == 0xFFu || byte == 0x39u || byte == 0xE3u) {
            continue;
        }
        HE36_CHECK(!he36_flash_blank_byte(0u, byte));
        HE36_CHECK(!he36_flash_blank_byte(1u, byte));
    }

    /* The word the probe and the vendor note report, decoded little-endian. */
    uint32_t erased = 0xE339E339u;
    int all_blank = 1;

    for (uint32_t i = 0u; i < 4u; i++) {
        uint8_t byte = (uint8_t)(erased >> (8u * i));

        if (!he36_flash_blank_byte(i, byte)) {
            all_blank = 0;
        }
    }
    HE36_CHECK_EQ(all_blank, 1);

    /* A programmed word is not blank, byte order irrelevant. */
    uint32_t written = 0x5A5A5A5Au;
    int any_blank = 0;

    for (uint32_t i = 0u; i < 4u; i++) {
        uint8_t byte = (uint8_t)(written >> (8u * i));

        if (he36_flash_blank_byte(i, byte)) {
            any_blank = 1;
        }
    }
    HE36_CHECK_EQ(any_blank, 0);
}
