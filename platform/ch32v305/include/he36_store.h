/*
 * HE36 Reloaded - experimental persistent settings records.
 *
 * Phase 7 is blocked. This module is not called by shipping images and is not
 * qualified for device use. Its host tests do not validate the flash controller,
 * power-loss behavior on hardware, recovery policy, or USB service interruption.
 * The record format below is retained for host-only work, not an approved store.
 *
 * One record of up to 2 KiB, stored twice in the 8 KiB configuration window:
 * slots A and B, one 4 KiB erase sector each. A write always goes to the slot
 * that does *not* hold the newest valid record, so a power loss during erase or
 * programming can only ever destroy the record being written and the previous
 * one survives in the intended A/B flow. The current format has no explicit
 * commit marker, protects payload but not header metadata with its CRC, and is
 * not yet qualified for interrupted writes. Load uses wrap-aware sequence order.
 *
 * The record is not a filesystem and does not pretend to be one: profile
 * tables, calibration constants and LED presets are small, change rarely, and
 * are worth more as one atomic write than as a journal.
 */
#ifndef HE36_STORE_H
#define HE36_STORE_H

#include <stdint.h>

#include "he36_memory.h"

#define HE36_STORE_MAGIC 0x43363348u /* "H36C" */
#define HE36_STORE_VERSION 1u
/* Room for four profiles of calibration data with headroom; the sector holds
 * 4096 - 16 bytes, and a record bigger than this is rejected rather than
 * silently truncated. */
#define HE36_STORE_MAX_PAYLOAD 2048u

/* ---- record format --------------------------------------------------- */
typedef struct {
    uint32_t magic;   /* HE36_STORE_MAGIC                               */
    uint16_t version; /* HE36_STORE_VERSION                             */
    uint16_t length;  /* payload bytes                                  */
    uint32_t seq;     /* monotonic; newest valid record wins            */
    uint32_t crc;     /* CRC-32 of the payload                          */
} he36_store_header_t;

/* Load the newest valid payload. Returns 0 on success, -1 when no valid
 * record exists or the payload does not fit in capacity. Either of length and
 * seq may be NULL. */
int he36_store_load(void *payload, uint32_t capacity, uint32_t *length, uint32_t *seq);

/* Write payload to the inactive slot and make it the newest record. Returns 0
 * on success, -1 on a refused size or a programming/verify failure (in which
 * case the previous record is still the one that loads). */
int he36_store_save(const void *payload, uint32_t length);

/* Erase both slots. Used by the factory-reset path and by the flash probe;
 * returns 0 when both sectors end up blank. */
int he36_store_erase(void);

/* 1 when a valid record is present. */
int he36_store_valid(void);

/* Sequence number of the newest valid record, 0 when there is none. */
uint32_t he36_store_seq(void);

/* Save/load/compare twice, so both slots are exercised. Returns 0 on success,
 * otherwise a bitmask: 1 save, 2 load, 4 content, 8 sequence, 16 erase. */
int he36_store_selftest(void);

#endif /* HE36_STORE_H */