/*
 * HE36 Reloaded - memory regions and code placement.
 *
 * The CH32V305RBT6 has two flash arrays: 128 KiB of zero-wait flash at
 * 0x08000000 and 352 KiB of slower flash at 0x08020000. They are one
 * contiguous address space, so a pointer works across both, but they are not
 * equally fast to fetch from and the slow array is where bulk data belongs.
 *
 * Policy (also stated in docs/MEMORY_MAP.md and AGENTS.md):
 *
 *   FAST  0x08000000..0x0801DFFF  everything executable by default
 *   CONFIG 0x0801E000..0x0801FFFF  two 4 KiB settings sectors, never code
 *   SLOW  0x08020000..0x08077FFF  settings blobs, resources, cold code
 *
 * The whole latency-critical path (reset, vector table, ISRs, ADC scan, Rapid
 * Trigger, USB processing and the constants they touch) must stay in FAST.
 * Because FAST is the default region for code, that is what happens unless
 * something is explicitly annotated - there is no list to keep up to date.
 *
 * Annotate only with evidence in hand: move something out of FAST when the
 * memory report (build/artifacts/<image>-memory.md) shows FAST pressure, and
 * then only code that is not touched per keystroke. Anything reachable from a
 * scan or report deadline stays in FAST even if it is cold, because the cost
 * of a slow fetch inside a deadline is unbounded relative to the budget.
 */
#ifndef HE36_MEMORY_H
#define HE36_MEMORY_H

#include <stdint.h>

/* ---- regions --------------------------------------------------------- */
#define HE36_FAST_FLASH_START 0x08000000u
#define HE36_FAST_FLASH_END 0x0801E000u
#define HE36_CONFIG_START 0x0801E000u
#define HE36_CONFIG_END 0x08020000u
#define HE36_SLOW_FLASH_START 0x08020000u
#define HE36_SLOW_FLASH_END 0x08078000u
#define HE36_SRAM_START 0x20000000u
#define HE36_SRAM_END 0x20008000u

/* ---- persistent storage partitions ----------------------------------- */
/*
 * The configuration window is two erase sectors used as record slots A and B.
 * They are 4 KiB apart, which is this part's sector size, so a slot can be
 * erased without touching its neighbour and a write interrupted by power loss
 * can only ever damage the slot being written.
 */
#define HE36_STORE_SLOT_A 0x0801E000u
#define HE36_STORE_SLOT_B 0x0801F000u
#define HE36_STORE_SECTOR_SIZE 4096u

/* ---- code placement -------------------------------------------------- */
/* Hot code. Not needed today (the whole image is fast); it exists so that a
   future cold-code move is an explicit, reviewable act and not a default. */
#define HE36_FAST_TEXT __attribute__((section(".fast_text")))
/* Cold code: never on a per-keystroke path. */
#define HE36_SLOW_TEXT __attribute__((section(".slow_text")))
/* Immutable bulk data (label images, big lookup tables) that is not read on
   every scan. Calibration tables that are read per key must stay in FAST. */
#define HE36_SLOW_RODATA __attribute__((section(".slow_rodata")))

/* Placement assertions for the linker contract, usable in C. */
_Static_assert(HE36_CONFIG_END == HE36_SLOW_FLASH_START,
              "the config window must end exactly where slow flash begins");
_Static_assert(HE36_STORE_SLOT_B + HE36_STORE_SECTOR_SIZE == HE36_CONFIG_END,
              "the two settings slots must fill the config window exactly");

#endif /* HE36_MEMORY_H */