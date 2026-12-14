/*
 * HE36 Reloaded - CH32V305RBT6 memory layout.
 *
 * Verified facts (CH32V305RB datasheet V3.9, ESIG/chip-ID read on this board,
 * and enough flash on this part to be worth splitting):
 *   128 KiB zero-wait flash at 0x08000000   (code, vectors, ISRs)
 *   352 KiB "slow" flash at 0x08020000     (settings, resources, cold code)
 *    32 KiB SRAM at 0x20000000
 *
 * Layout policy (docs/MEMORY_MAP.md, AGENTS.md):
 *   - every executable byte lives in FAST flash while it fits. FAST ends at
 *     0x0801E000, where 8 KiB of configuration sectors are carved out and
 *     never hold code;
 *   - the whole latency-critical path (reset, vectors, ISRs, ADC scan, Rapid
 *     Trigger, USB processing) must stay in FAST. There is no per-function
 *     annotation burden: FAST is the default region for code, so hot code is
 *     in the fast array unless someone explicitly moves it;
 *   - SLOW flash is for what the CPU does not execute per event: persistent
 *     settings, calibration records, user profiles, large immutable assets,
 *     and - only under measured pressure - cold code marked HE36_SLOW_TEXT;
 *   - SRAM holds the hot state: active profile, live calibration values,
 *     ADC buffers, the fixed scan block and the debug mailbox.
 *
 * The ASSERTs at the end turn a layout mistake into a build failure.
 */

OUTPUT_FORMAT("elf32-littleriscv")
OUTPUT_ARCH(riscv)
ENTRY(_start)

PROVIDE(__image_origin = 0x08000000);
PROVIDE(__image_ram_len = 24K);
__flash_origin     = __image_origin;
__fast_end         = 0x0801E000;   /* end of usable fast flash for code     */
__config_start     = 0x0801E000;   /* 8 KiB: settings / calibration records */
__config_end       = 0x08020000;
__calibration_start = __config_start;
__calibration_end   = __config_end;
ASSERT(__calibration_start % 256 == 0 &&
       __calibration_end - __calibration_start == 8192,
       "invalid fast-flash calibration window")
__slow_flash_start = 0x08020000;
__slow_flash_end   = 0x08078000;
PROVIDE(__settings_start = 0x08074000);
__settings_end     = __slow_flash_end;

__ram_origin       = 0x20000000;
__stack_floor      = 0x20006000;
__scan_start       = 0x20007E00;
__scan_end         = 0x20007F00;
__mailbox_start    = 0x20007F00;
__mailbox_end      = 0x20008000;

/* Usable fast flash for code. The default is the whole window; a specialised
   image may pass --defsym=__fast_len=<bytes> to reserve a prefix or suffix by
   tightening the linker assertion below. PROVIDE lets the command line win. */
PROVIDE(__fast_len = 120K);

MEMORY
{
    /* 120 KiB of the 128 KiB fast array: the last 8 KiB are the config
       sectors, which the linker must never fill with code. */
    FAST    (rx)  : ORIGIN = __image_origin, LENGTH = __fast_len
    /* The additional flash. Nothing is placed here by default; see
       HE36_SLOW_TEXT in platform/ch32v305/include/he36_memory.h. */
    SLOW    (rx)  : ORIGIN = 0x08020000, LENGTH = __settings_start - __slow_flash_start
    RGB     (rx)  : ORIGIN = 0x08030000, LENGTH = 0x1000
    RAM     (rwx) : ORIGIN = 0x20000000, LENGTH = __image_ram_len
    SCAN    (rw)  : ORIGIN = 0x20007E00, LENGTH = 256
    MAILBOX (rw)  : ORIGIN = 0x20007F00, LENGTH = 256
}

/* The stack grows down from the bottom of the fixed SCAN window, i.e. it ends
   at 0x20007DFF and can never reach the scan block or the mailbox above it. */
_estack = ORIGIN(SCAN);

SECTIONS
{
    /* Absolute LUI/ADDI/JALR trampoline: reset fetches via the low alias,
       so canonicalise the PC before any PC-relative RAM address setup. */
    .init : {
        KEEP(*(.init))
    } > FAST

    .foundation_id : { KEEP(*(.foundation_id)) } > FAST

    /* 104 slots, indexed by mcause; 64-byte aligned for mtvec. */
    .vector : ALIGN(64) {
        KEEP(*(.vector))
    } > FAST

    /* Code that must not be pushed out of the fast array, e.g. an ISR or a
       Rapid Trigger inner loop. Empty today: the whole image is fast. */
    .fast_text : {
        . = ALIGN(4);
        __fast_text_start = .;
        *(.fast_text .fast_text.*)
        . = ALIGN(4);
        __fast_text_end = .;
    } > FAST

    .text : {
        . = ALIGN(4);
        *(.text .text.*)
        *(.rodata .rodata.*)
        *(.srodata .srodata.*)
        . = ALIGN(4);
        __text_end = .;
    } > FAST

    /* Cold code and immutable assets in the slow array. Everything here is
       fetched through the slow path, so nothing on a per-keystroke budget may
       land in these two sections. Use HE36_SLOW_TEXT / HE36_SLOW_RODATA. */
    .slow_text : ALIGN(4) {
        __slow_text_start = .;
        *(.slow_text .slow_text.*)
        . = ALIGN(4);
        __slow_text_end = .;
    } > SLOW

    .slow_rodata : ALIGN(4) {
        __slow_rodata_start = .;
        *(.slow_rodata .slow_rodata.*)
        . = ALIGN(4);
        __slow_rodata_end = .;
    } > SLOW

    .ram_text : {
        . = ALIGN(4);
        _ram_text_start = .;
        *(.ram_text.settings)
        . = ALIGN(4);
        _ram_text_end = .;
    } > RAM AT > FAST
    _ram_text_lma = LOADADDR(.ram_text);

    .data : {
        . = ALIGN(4);
        _data_vma = .;
        *(.data .data.*)
        *(.sdata .sdata.*)
        . = ALIGN(4);
        _edata = .;
    } > RAM AT > FAST
    _data_lma = LOADADDR(.data);

    /* The recovery protocol loads these bytes with the application. The
       application provisions their execution addresses before attaching USB. */
    .rgb_effects : {
        __rgb_start = .;
        *(.rgb_effects.text .rgb_effects.text.*)
        *(.rgb_effects.rodata .rgb_effects.rodata.*)
        . = ALIGN(256);
        __rgb_end = .;
    } > RGB AT > FAST
    __rgb_lma = LOADADDR(.rgb_effects);

    /* Small-data optimisation is disabled (-msmall-data-limit=0); gp is still
       initialised by the startup code, so point it at .data. */
    __global_pointer$ = _data_vma;

    .bss (NOLOAD) : {
        . = ALIGN(4);
        _sbss = .;
        *(.bss .bss.*)
        *(.sbss .sbss.*)
        *(COMMON)
        . = ALIGN(4);
        _ebss = .;
    } > RAM

    /* First ADC acquisition failure and register snapshot survive soft resets. */
    .adc_failure (NOLOAD) : {
        . = ALIGN(4);
        KEEP(*(.noinit.he36_adc_failure))
        . = ALIGN(4);
    } > RAM

    /* Live key scan: raw, filtered and rest values for all 36 keys at a fixed
       address, so one debugger memory dump shows the whole sensor state. */
    .scan (NOLOAD) : {
        KEEP(*(.noinit.he36_scan))
    } > SCAN

    /* Survives a soft reset: boot counter, fault report, heartbeat. */
    .noinit (NOLOAD) : {
        KEEP(*(.noinit.he36_mailbox))
    } > MAILBOX

    __flash_used  = SIZEOF(.rgb_effects) ? __rgb_lma + SIZEOF(.rgb_effects) : LOADADDR(.data) + SIZEOF(.data);
    __fast_used   = __flash_used;
    __slow_used   = SIZEOF(.slow_text) + SIZEOF(.slow_rodata);
    __bss_end     = _ebss;
    __stack_start = __stack_floor;

    /* ---- static layout checks ---------------------------------------- */
    ASSERT(ADDR(.init) == __flash_origin, "reset entry must sit at 0x08000000")
    ASSERT(SIZEOF(.init) == 12, ".init must be the 12-byte absolute reset trampoline")
    ASSERT(SIZEOF(.foundation_id) == 0 ||
       (ADDR(.foundation_id) == ORIGIN(FAST) + 12 && SIZEOF(.foundation_id) == 8),
       "foundation application header is misplaced")
    ASSERT(SIZEOF(.vector) == 416, "vector table must hold 104 entries")
    ASSERT(__flash_used <= ORIGIN(FAST) + LENGTH(FAST),
       "image overruns the config window or its image-specific reserve")
    ASSERT(__slow_rodata_end <= __settings_start, "slow flash overlaps settings")
    ASSERT(SIZEOF(.rgb_effects) == 0 || __slow_rodata_end <= ORIGIN(RGB),
       "slow data overlaps the RGB code partition")
    ASSERT(SIZEOF(.ram_text) <= 1024, "SRAM flash writer exceeds first 1 KiB")
    ASSERT(_ebss <= __stack_floor, ".data/.bss overrun the stack floor")
    ASSERT(ADDR(.adc_failure) >= __ram_origin &&
       ADDR(.adc_failure) + SIZEOF(.adc_failure) <= __ram_origin + __image_ram_len,
       "ADC failure record is outside the reserved image SRAM")
    ASSERT(ADDR(.scan) == __scan_start, "key scan block must be at 0x20007E00")
    ASSERT(SIZEOF(.scan) <= (__scan_end - __scan_start), "key scan block exceeds its window")
    ASSERT(ADDR(.noinit) == __mailbox_start, "debug mailbox must be at 0x20007F00")
    ASSERT(SIZEOF(.noinit) <= (__mailbox_end - __mailbox_start), "mailbox exceeds its window")
}
