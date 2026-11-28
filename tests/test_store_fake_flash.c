#include <string.h>

#include "fake_store_flash.h"
#include "he36_flash.h"
#include "he36_platform.h"
#include "he36_store.h"
#include "test_framework.h"

static void check_loads(const uint8_t *expected, uint32_t expected_len, uint32_t expected_seq)
{
    uint8_t out[HE36_STORE_MAX_PAYLOAD];
    uint32_t length = 0u;
    uint32_t seq = 0u;

    HE36_CHECK_EQ(he36_store_load(out, sizeof(out), &length, &seq), 0);
    HE36_CHECK_EQ(length, expected_len);
    HE36_CHECK_EQ(seq, expected_seq);
    HE36_CHECK(memcmp(out, expected, expected_len) == 0);
}

static void test_store_fault_preserves_old(fake_store_fail_t failure, uint32_t prefix_halfwords)
{
    static const uint8_t old_data[] = {0x10u, 0x20u, 0x30u, 0x40u, 0x50u, 0x60u};
    static const uint8_t new_data[] = {0xA1u, 0xB2u, 0xC3u, 0xD4u, 0xE5u, 0xF6u};
    uint8_t prior_slot[sizeof(he36_store_header_t) + sizeof(old_data)];
    const uint8_t *raw;

    fake_store_flash_reset();
    HE36_CHECK_EQ(he36_store_save(old_data, sizeof(old_data)), 0);
    raw = fake_store_flash_ptr(HE36_STORE_SLOT_A, sizeof(prior_slot));
    HE36_CHECK(raw != NULL);
    if (raw == NULL) {
        return;
    }
    memcpy(prior_slot, raw, sizeof(prior_slot));

    fake_store_flash_fail_after(failure, prefix_halfwords);
    HE36_CHECK_EQ(he36_store_save(new_data, sizeof(new_data)), -1);

    /* The slot that was valid before this attempt is never the erase target. */
    raw = fake_store_flash_ptr(HE36_STORE_SLOT_A, sizeof(prior_slot));
    HE36_CHECK(raw != NULL);
    if (raw != NULL) {
        HE36_CHECK(memcmp(raw, prior_slot, sizeof(prior_slot)) == 0);
    }
    HE36_CHECK(he36_store_valid());
    uint32_t seq = he36_store_seq();
    HE36_CHECK(seq == 1u || seq == 2u);
    check_loads(seq == 1u ? old_data : new_data, sizeof(old_data), seq);
}

void test_store_fake_flash(void)
{
    static const uint8_t data_a[] = {1u, 3u, 5u, 7u};
    static const uint8_t data_b[] = {2u, 4u, 6u, 8u};
    uint8_t max_payload[HE36_STORE_MAX_PAYLOAD];
    uint8_t out[HE36_STORE_MAX_PAYLOAD];
    uint32_t length = 0u;
    uint32_t seq = 0u;

    fake_store_flash_reset();
    HE36_CHECK(!he36_store_valid());
    HE36_CHECK_EQ(he36_store_save(data_a, 3u), -1);
    HE36_CHECK_EQ(he36_store_save(data_a, HE36_STORE_MAX_PAYLOAD + 2u), -1);
    HE36_CHECK_EQ(he36_store_save(NULL, 0u), -1);

    /* Empty payload and maximum supported even payload use the production store. */
    HE36_CHECK_EQ(he36_store_save(data_a, 0u), 0);
    HE36_CHECK_EQ(he36_store_load(out, sizeof(out), &length, &seq), 0);
    HE36_CHECK_EQ(length, 0u);
    HE36_CHECK_EQ(seq, 1u);
    HE36_CHECK_EQ(he36_store_load(NULL, 0u, &length, &seq), 0);
    HE36_CHECK_EQ(length, 0u);
    HE36_CHECK_EQ(he36_store_load(out, 0u, &length, &seq), 0);
    HE36_CHECK_EQ(length, 0u);

    for (unsigned i = 0; i < sizeof(max_payload); i++) {
        max_payload[i] = (uint8_t)(i * 29u + 11u);
    }
    HE36_CHECK_EQ(he36_store_save(max_payload, sizeof(max_payload)), 0);
    HE36_CHECK_EQ(he36_store_load(out, sizeof(out), &length, &seq), 0);
    HE36_CHECK_EQ(length, sizeof(max_payload));
    HE36_CHECK_EQ(seq, 2u);
    HE36_CHECK(memcmp(out, max_payload, sizeof(max_payload)) == 0);
    HE36_CHECK_EQ(he36_store_load(out, sizeof(out) - 1u, &length, &seq), -1);

    /* Exercise the production dual-slot sequence ordering across uint32 wrap. */
    fake_store_flash_reset();
    HE36_CHECK_EQ(he36_store_save(data_a, sizeof(data_a)), 0);
    HE36_CHECK_EQ(he36_store_save(data_b, sizeof(data_b)), 0);
    he36_store_header_t header_a = {
        .magic = HE36_STORE_MAGIC,
        .version = HE36_STORE_VERSION,
        .length = sizeof(data_a),
        .seq = 0u,
        .crc = 0x78AD67C6u,
    };
    he36_store_header_t header_b = {
        .magic = HE36_STORE_MAGIC,
        .version = HE36_STORE_VERSION,
        .length = sizeof(data_b),
        .seq = 0u,
        .crc = 0xD4C590FFu,
    };
    memcpy(&header_a, fake_store_flash_ptr(HE36_STORE_SLOT_A, sizeof(header_a)), sizeof(header_a));
    memcpy(&header_b, fake_store_flash_ptr(HE36_STORE_SLOT_B, sizeof(header_b)), sizeof(header_b));
    header_a.seq = 0xFFFFFFFEu;
    header_b.seq = 1u;
    memcpy(fake_store_flash_mut_ptr(HE36_STORE_SLOT_A, sizeof(header_a)), &header_a, sizeof(header_a));
    memcpy(fake_store_flash_mut_ptr(HE36_STORE_SLOT_B, sizeof(header_b)), &header_b, sizeof(header_b));
    check_loads(data_b, sizeof(data_b), 1u);

    header_a.seq = 1u;
    header_b.seq = 0xFFFFFFFEu;
    memcpy(fake_store_flash_mut_ptr(HE36_STORE_SLOT_A, sizeof(header_a)), &header_a, sizeof(header_a));
    memcpy(fake_store_flash_mut_ptr(HE36_STORE_SLOT_B, sizeof(header_b)), &header_b, sizeof(header_b));
    check_loads(data_a, sizeof(data_a), 1u);

    header_a.seq = 7u;
    header_b.seq = 7u;
    memcpy(fake_store_flash_mut_ptr(HE36_STORE_SLOT_A, sizeof(header_a)), &header_a, sizeof(header_a));
    memcpy(fake_store_flash_mut_ptr(HE36_STORE_SLOT_B, sizeof(header_b)), &header_b, sizeof(header_b));
    check_loads(data_a, sizeof(data_a), 7u);

    /* A corrupt newest payload or malformed newer header falls back to old data. */
    fake_store_flash_reset();
    HE36_CHECK_EQ(he36_store_save(data_a, sizeof(data_a)), 0);
    HE36_CHECK_EQ(he36_store_save(data_b, sizeof(data_b)), 0);
    uint8_t *newest_payload = fake_store_flash_mut_ptr(
        HE36_STORE_SLOT_B + sizeof(he36_store_header_t), sizeof(data_b));
    HE36_CHECK(newest_payload != NULL);
    if (newest_payload != NULL) {
        newest_payload[0] ^= 1u;
    }
    check_loads(data_a, sizeof(data_a), 1u);

    fake_store_flash_reset();
    HE36_CHECK_EQ(he36_store_save(data_a, sizeof(data_a)), 0);
    HE36_CHECK_EQ(he36_store_save(data_b, sizeof(data_b)), 0);
    memcpy(&header_b, fake_store_flash_ptr(HE36_STORE_SLOT_B, sizeof(header_b)), sizeof(header_b));
    header_b.length = HE36_STORE_MAX_PAYLOAD + 1u;
    memcpy(fake_store_flash_mut_ptr(HE36_STORE_SLOT_B, sizeof(header_b)), &header_b, sizeof(header_b));
    check_loads(data_a, sizeof(data_a), 1u);

    /* Each fallible write/verify boundary must leave the prior valid slot intact. */
    for (uint32_t prefix = 0u; prefix <= HE36_STORE_SECTOR_SIZE / 2u; prefix++) {
        test_store_fault_preserves_old(FAKE_STORE_FAIL_ERASE, prefix);
    }
    test_store_fault_preserves_old(FAKE_STORE_FAIL_VERIFY_PAYLOAD, 0u);
    test_store_fault_preserves_old(FAKE_STORE_FAIL_VERIFY_HEADER, 0u);
    test_store_fault_preserves_old(FAKE_STORE_FAIL_FINAL_READ, 0u);
    for (uint32_t prefix = 0u; prefix <= 6u / 2u; prefix++) {
        test_store_fault_preserves_old(FAKE_STORE_FAIL_PROGRAM_PAYLOAD, prefix);
    }
    for (uint32_t prefix = 0u; prefix <= sizeof(he36_store_header_t) / 2u; prefix++) {
        test_store_fault_preserves_old(FAKE_STORE_FAIL_PROGRAM_HEADER, prefix);
    }

    fake_store_flash_reset();
    HE36_CHECK_EQ(he36_store_save(data_a, sizeof(data_a)), 0);
    HE36_CHECK_EQ(he36_store_erase(), 0);
    HE36_CHECK(!he36_store_valid());
    HE36_CHECK(!he36_flash_writable(HE36_FAST_FLASH_START, 2u));
    HE36_CHECK(he36_flash_writable(HE36_STORE_SLOT_A, 2u));
    HE36_CHECK(!he36_flash_writable(HE36_STORE_SLOT_B + HE36_STORE_SECTOR_SIZE - 1u, 2u));
}
