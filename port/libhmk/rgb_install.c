/* The validated fast application carries a copy of its slow RGB code. */
#include "he36_rgb_effects.h"

#include <stddef.h>
#include <string.h>

#include "he36_iwdg.h"
#include "he36_settings_journal.h"

static int s_ready;

#ifdef HE36_TARGET
extern const uint32_t __rgb_start[], __rgb_end[], __rgb_lma[];

static const void *rgb_address(uintptr_t address)
{
    return (const void *)address;
}
#else
extern const uint32_t __rgb_lma[128];
extern const void *rgb_address(uintptr_t address);
#endif

int he36_rgb_install(void)
{
    uint32_t page[HE36_SETTINGS_PAGE_SIZE / sizeof(uint32_t)];
#ifdef HE36_TARGET
    const uintptr_t start = (uintptr_t)__rgb_start;
    const uintptr_t end = (uintptr_t)__rgb_end;
#else
    const uintptr_t start = HE36_RGB_FLASH_START;
    const uintptr_t end = start + sizeof(__rgb_lma);
#endif
    const uint32_t *source = __rgb_lma;
    const int can_repair = (he36_iwdg_reset_flags() & HE36_RSTF_IWDG) == 0u;

    s_ready = 0;
    if (start != HE36_RGB_FLASH_START || end <= start ||
        end > HE36_RGB_FLASH_END || end % sizeof(page) != 0u) {
        return 0;
    }
    for (uintptr_t address = start; address < end; address += sizeof(page)) {
        const void *target = rgb_address(address);
        if (memcmp(target, source, sizeof(page)) != 0) {
            /* A controller stall can reset the chip from the SRAM writer.
             * Boot with palettes after a watchdog reset instead of looping. */
            if (!can_repair) {
                return 0;
            }
            memcpy(page, source, sizeof(page));
            he36_iwdg_feed();
            if (he36_flash_rgb_page(address, NULL) != 0 ||
                he36_flash_rgb_page(address, page) != 0 ||
                memcmp(target, page, sizeof(page)) != 0) {
                return 0;
            }
        }
        source += sizeof(page) / sizeof(*source);
    }
#ifdef HE36_TARGET
    __asm__ volatile(".option push\n.option arch, +zifencei\nfence.i\n.option pop" ::: "memory");
#endif
    s_ready = 1;
    return 1;
}

int he36_rgb_ready(void)
{
    return s_ready;
}
