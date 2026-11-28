/*
 * HE36 Reloaded - experimental flash programming service.
 *
 * Phase 7 is blocked. The firmware API currently rejects writes below the
 * configuration window, but this range check is not authorization or a security
 * boundary. Controller timing, status/error handling, partition policy, and
 * USB/sensor service interruption remain unqualified. Shipping images do not
 * call the store; this API is retained for host-only development.
 */
#ifndef HE36_FLASH_H
#define HE36_FLASH_H

#include <stdint.h>

#include "he36_memory.h"

/* ---- low level ------------------------------------------------------- */

/* 1 when addr..addr+len lies in a writable region (config window or slow
 * flash), 0 when it touches the code image or runs past the end of flash. */
int he36_flash_writable(uint32_t addr, uint32_t len);

/* Erase the 4 KiB sector containing addr. addr must be sector aligned and
 * writable. Returns 0 on success, -1 on a refused range or controller error. */
int he36_flash_erase_sector(uint32_t addr);

/* Erase the 256 B page containing addr (PAGE_ER). Finer than a sector, which
 * matters for appending records without destroying neighbours. addr must be
 * page aligned and writable. */
int he36_flash_erase_page(uint32_t addr);

/* Program len bytes from src at addr. addr and len must be half-word
 * multiples. Programming can only clear bits: callers erase first. */
int he36_flash_program(uint32_t addr, const void *src, uint32_t len);

/* Read back len bytes. Returns 0 on success, -1 on a refused range. */
int he36_flash_read(uint32_t addr, void *dst, uint32_t len);

/* Verify src against flash at addr; returns 0 when identical, 1 when the
 * content differs, -1 on a refused range. */
int he36_flash_verify(uint32_t addr, const void *src, uint32_t len);

/*
 * 1 when [addr, addr+len) reads back as unprogrammed.
 *
 * "Unprogrammed" is not 0xFF on this die. The WCH CH32V30x flash example states
 * it for the erased array - word 0xE339E339, half-word 0xE339, even byte 0x39,
 * odd byte 0xE3 - and the probe measured the same pattern on this part
 * (docs/MEMORY_MAP.md). A blank check that only accepts 0xFF never passes here,
 * which is what made he36_store_erase() report failure on an erased sector.
 */
int he36_flash_blank(uint32_t addr, uint32_t len);

/* The erased-array patterns, as a pure predicate so the rule is host-testable. */
#define HE36_FLASH_ERASED_BYTE_EVEN 0x39u
#define HE36_FLASH_ERASED_BYTE_ODD  0xE3u
#define HE36_FLASH_ERASED_BYTE_FF   0xFFu

/* 1 when the byte at byte offset `index` looks unprogrammed. Both patterns are
 * accepted: the real one for this die and 0xFF, which is what the array reads
 * if a future part or a debugger-written image behaves differently. */
static inline int he36_flash_blank_byte(uint32_t index, uint8_t value)
{
    if (value == HE36_FLASH_ERASED_BYTE_FF) {
        return 1;
    }
    return value == (((index & 1u) != 0u) ? HE36_FLASH_ERASED_BYTE_ODD
                                          : HE36_FLASH_ERASED_BYTE_EVEN);
}

/* Controller-operation error count since boot (BSY timeouts, failed unlocks,
 * write-protect errors, and operations without start evidence). */
uint32_t he36_flash_errors(void);

/*
 * Operation statistics, for bring-up and for the flash probe. They exist because
 * "the erase returned 0 but nothing changed" is the class of bug that a return
 * code cannot describe: start_spins_max shows whether the controller ever
 * asserted BSY, busy_ticks_max how long the operation actually took, and
 * timeouts/wprot how the controller refused the work.
 */
typedef struct {
    uint32_t erases;
    uint32_t programs;
    uint32_t start_spins_max;
    uint32_t busy_ticks_max;
    uint32_t timeouts;
    uint32_t wprot_errors;
    uint32_t operation_errors;
} he36_flash_stats_t;

const he36_flash_stats_t *he36_flash_stats(void);

#endif /* HE36_FLASH_H */