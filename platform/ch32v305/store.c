/*
 * HE36 Reloaded - experimental persistent settings records (host-testable implementation).
 *
 * This program is free software: you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free Software
 * Foundation, either version 3 of the License, or (at your option) any later
 * version.
 */
#include "he36_store.h"

#include <stddef.h>

#include "he36_flash.h"
#include "he36_platform.h"

static const uint32_t s_slots[2] = {HE36_STORE_SLOT_A, HE36_STORE_SLOT_B};

typedef struct {
    uint32_t addr;
    int valid;
    he36_store_header_t header;
} slot_state_t;

/*
 * Read one slot's header and decide whether it is a valid record. This current
 * experimental format checks header fields and the payload CRC only: metadata
 * is not CRC-protected and there is no final commit marker. It is not approved
 * for persistent device use.
 */
static void probe_slot(unsigned index, slot_state_t *out)
{
    out->addr = s_slots[index];
    out->valid = 0;

    if (he36_flash_read(out->addr, &out->header, sizeof(out->header)) != 0) {
        return;
    }
    if (out->header.magic != HE36_STORE_MAGIC ||
        out->header.version != HE36_STORE_VERSION ||
        out->header.length > HE36_STORE_MAX_PAYLOAD) {
        return;
    }
    /* The header is 16 bytes; the payload follows it. */
    uint32_t crc = 0xFFFFFFFFu;
    uint32_t remaining = out->header.length;
    uint32_t addr = out->addr + (uint32_t)sizeof(out->header);

    while (remaining > 0u) {
        uint8_t chunk[64];
        uint32_t take = remaining > sizeof(chunk) ? (uint32_t)sizeof(chunk) : remaining;

        if (he36_flash_read(addr, chunk, take) != 0) {
            return;
        }
        crc = he36_crc32_update(crc, chunk, take);
        addr += take;
        remaining -= take;
    }
    if ((crc ^ 0xFFFFFFFFu) != out->header.crc) {
        return;
    }
    out->valid = 1;
}

/* Sequence numbers advance by one, so modular ordering is unambiguous unless
 * records are separated by at least half the uint32_t space. Equal sequences
 * are not newer; that tie is resolved by keeping the earlier slot. */
static int seq_is_newer(uint32_t candidate, uint32_t current)
{
    uint32_t delta = candidate - current;

    return delta != 0u && delta < 0x80000000u;
}

/* Index of the newest valid slot, or -1. */
static int newest_slot(slot_state_t slots[2])
{
    int best = -1;

    for (unsigned i = 0; i < 2u; i++) {
        probe_slot(i, &slots[i]);
        if (slots[i].valid &&
            (best < 0 || seq_is_newer(slots[i].header.seq,
                                      slots[(unsigned)best].header.seq))) {
            best = (int)i;
        }
    }
    return best;
}

int he36_store_load(void *payload, uint32_t capacity, uint32_t *length, uint32_t *seq)
{
    slot_state_t slots[2];
    int best = newest_slot(slots);

    if (best < 0) {
        return -1;
    }
    if (payload != NULL) {
        if (slots[best].header.length > capacity) {
            return -1;
        }
        if (slots[best].header.length > 0u &&
            he36_flash_read(slots[best].addr + (uint32_t)sizeof(he36_store_header_t),
                            payload, slots[best].header.length) != 0) {
            return -1;
        }
    }
    if (length != NULL) {
        *length = slots[best].header.length;
    }
    if (seq != NULL) {
        *seq = slots[best].header.seq;
    }
    return 0;
}

int he36_store_save(const void *payload, uint32_t length)
{
    if (payload == NULL || length > HE36_STORE_MAX_PAYLOAD || (length & 1u) != 0u) {
        return -1;
    }

    slot_state_t slots[2];
    int best = newest_slot(slots);
    /* Write to the slot that is not the newest one; with no valid record yet,
       slot A is used first. */
    unsigned target = (best == 0) ? 1u : 0u;
    uint32_t seq = (best >= 0) ? slots[best].header.seq + 1u : 1u;
    uint32_t addr = s_slots[target];
    uint32_t payload_addr = addr + (uint32_t)sizeof(he36_store_header_t);

    he36_store_header_t header = {
        .magic = HE36_STORE_MAGIC,
        .version = HE36_STORE_VERSION,
        .length = (uint16_t)length,
        .seq = seq,
        .crc = he36_crc32(payload, length),
    };

    if (he36_flash_erase_sector(addr) != 0) {
        return -1;
    }
    /* Payload first, header last: a record whose header has not been written
       yet is ignored by probe_slot(), so a power loss here leaves the previous
       slot as the newest valid record. */
    if (length > 0u) {
        if (he36_flash_program(payload_addr, payload, length) != 0) {
            return -1;
        }
        if (he36_flash_verify(payload_addr, payload, length) != 0) {
            return -1;
        }
    }
    if (he36_flash_program(addr, &header, sizeof(header)) != 0) {
        return -1;
    }
    if (he36_flash_verify(addr, &header, sizeof(header)) != 0) {
        return -1;
    }

    /* Re-probe rather than trust the write path: this is the only check that
       covers what a reader will actually see. */
    slot_state_t check;
    probe_slot(target, &check);
    return check.valid ? 0 : -1;
}

int he36_store_erase(void)
{
    int rc = 0;

    for (unsigned i = 0; i < 2u; i++) {
        if (he36_flash_erase_sector(s_slots[i]) != 0) {
            rc = -1;
        } else if (!he36_flash_blank(s_slots[i], HE36_STORE_SECTOR_SIZE)) {
            rc = -1;
        }
    }
    return rc;
}

int he36_store_valid(void)
{
    slot_state_t slots[2];

    return newest_slot(slots) >= 0;
}

uint32_t he36_store_seq(void)
{
    slot_state_t slots[2];
    int best = newest_slot(slots);

    return (best < 0) ? 0u : slots[best].header.seq;
}

int he36_store_selftest(void)
{
    enum { PATTERN_LEN = 48u };
    uint8_t pattern[PATTERN_LEN];
    uint8_t readback[PATTERN_LEN];
    int rc = 0;

    for (unsigned pass = 0; pass < 2u; pass++) {
        uint32_t seq_before = he36_store_seq();
        uint32_t length = 0u;
        uint32_t seq_after = 0u;

        for (unsigned i = 0; i < PATTERN_LEN; i++) {
            pattern[i] = (uint8_t)(i * 7u + pass * 13u);
        }
        if (he36_store_save(pattern, PATTERN_LEN) != 0) {
            rc |= 1;
            break;
        }
        if (he36_store_load(readback, sizeof(readback), &length, &seq_after) != 0) {
            rc |= 2;
        }
        if (length != PATTERN_LEN) {
            rc |= 4;
        } else if (__builtin_memcmp(readback, pattern, PATTERN_LEN) != 0) {
            rc |= 4;
        }
        if (seq_after <= seq_before) {
            rc |= 8;
        }
    }
    return rc;
}