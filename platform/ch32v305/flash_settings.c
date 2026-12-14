
/* WCH CH32V30x reference manual chapter 32 and SDK FLASH_ProgramPage_Fast.
 * Each caller has a separately bounded partition wrapper. */
#include "he36_settings_journal.h"

#include <stddef.h>

#include "he36_iwdg.h"
#include "he36_regs.h"
#ifdef HE36_CALIBRATION_FLASH_WRITES
#include "he36_calibration_journal.h"
#include "he36_platform.h"
#endif
#ifdef HE36_RECOVERY_IMAGE
#include "he36_recovery.h"
#endif
#ifdef HE36_RGB_EFFECTS
#include "he36_rgb_effects.h"
#endif

#define FLASH_FAST_LOCK    (1u << 15)
#define FLASH_READ_EXIT    (1u << 22)
#define FLASH_ENHANCED     (1u << 24)
#define FLASH_ENH_ACTIVE   (1u << 7)
#define FLASH_BUSY         (HE36_FLASH_STATR_BSY | HE36_FLASH_STATR_WRBSY)
#define FLASH_TIMEOUT_TICKS 225000u /* 50 ms with HCLK/4, SysTick at HCLK/8 */
#define IRQ_MASK ((1u << 3) | (1u << 7))
#define RAM_WRITER __attribute__((section(".ram_text.settings"), noinline, noclone))

_Static_assert(HE36_SETTINGS_PAGE_SIZE == HE36_FLASH_PAGE_SIZE,
               "the journal page must match the controller page");

static inline __attribute__((always_inline)) int wait_clear(uint32_t mask)
{
    const uint32_t start = HE36_SYSTICK->CNT_L;
    while ((HE36_FLASH->STATR & mask) != 0u) {
        if ((uint32_t)(HE36_SYSTICK->CNT_L - start) >= FLASH_TIMEOUT_TICKS) {
            return -1;
        }
    }
    return 0;
}

/* No calls, flash literals or IRQ handlers may run while the array is busy. */
static RAM_WRITER int settings_page_operation(uint32_t address, const uint32_t *page)
{
    uint32_t irq;
    __asm__ volatile("csrrc %0,0x800,%1" : "=r"(irq) : "r"(IRQ_MASK) : "memory");

    const uint32_t clock = HE36_RCC->CFGR0;
    const uint32_t saved_mode = HE36_FLASH->CTLR & FLASH_ENHANCED;
    int result = -1;

    /* HCLK <= 36 MHz even if the flash access clock is set to undivided. */
    HE36_RCC->CFGR0 = (clock & ~HE36_RCC_CFGR0_HPRE_MASK) | (9u << 4);
    if (wait_clear(FLASH_BUSY) != 0) {
        goto cleanup;
    }

    if (HE36_FLASH->CTLR & HE36_FLASH_CTLR_LOCK) {
        HE36_FLASH->KEYR = HE36_FLASH_KEY1;
        HE36_FLASH->KEYR = HE36_FLASH_KEY2;
    }
    if (HE36_FLASH->CTLR & FLASH_FAST_LOCK) {
        HE36_FLASH->MODEKEYR = HE36_FLASH_KEY1;
        HE36_FLASH->MODEKEYR = HE36_FLASH_KEY2;
    }
    if (HE36_FLASH->CTLR & (HE36_FLASH_CTLR_LOCK | FLASH_FAST_LOCK)) {
        goto cleanup;
    }
    if (saved_mode) {
        const uint32_t normal = HE36_FLASH->CTLR & ~FLASH_ENHANCED;
        HE36_FLASH->CTLR = normal;
        HE36_FLASH->CTLR = normal | FLASH_READ_EXIT;
    }
    if (HE36_FLASH->ACTLR & FLASH_ENH_ACTIVE) {
        goto cleanup;
    }

    HE36_FLASH->STATR = HE36_FLASH_STATR_EOP | HE36_FLASH_STATR_WRPRTERR;
    const uint32_t mode = HE36_FLASH->CTLR &
        ~(HE36_FLASH_CTLR_PAGE_PG | HE36_FLASH_CTLR_PAGE_ER |
          HE36_FLASH_CTLR_STRT | HE36_FLASH_CTLR_PG_STRT | FLASH_READ_EXIT);
    if (page == NULL) {
        HE36_FLASH->CTLR = mode | HE36_FLASH_CTLR_PAGE_ER;
        HE36_FLASH->ADDR = address;
        HE36_FLASH->CTLR = mode | HE36_FLASH_CTLR_PAGE_ER | HE36_FLASH_CTLR_STRT;
    } else {
        HE36_FLASH->CTLR = mode | HE36_FLASH_CTLR_PAGE_PG;
        for (uint32_t i = 0u; i < HE36_SETTINGS_PAGE_SIZE / sizeof(*page); ++i) {
            ((volatile uint32_t *)(uintptr_t)address)[i] = page[i];
            if (wait_clear(HE36_FLASH_STATR_WRBSY) != 0 ||
                (HE36_FLASH->STATR & HE36_FLASH_STATR_WRPRTERR) != 0u) {
                goto cleanup;
            }
        }
        /* Buffer loads can set EOP. Require completion of the actual program. */
        HE36_FLASH->STATR = HE36_FLASH_STATR_EOP;
        HE36_FLASH->CTLR = mode | HE36_FLASH_CTLR_PAGE_PG | HE36_FLASH_CTLR_PG_STRT;
    }

    const uint32_t start = HE36_SYSTICK->CNT_L;
    while ((uint32_t)(HE36_SYSTICK->CNT_L - start) < FLASH_TIMEOUT_TICKS) {
        const uint32_t status = HE36_FLASH->STATR;
        if ((status & HE36_FLASH_STATR_WRPRTERR) != 0u) {
            break;
        }
        if ((status & (FLASH_BUSY | HE36_FLASH_STATR_EOP)) == HE36_FLASH_STATR_EOP) {
            result = 0;
            break;
        }
    }

cleanup:
    /* Returning to flash while the controller is still busy can stall the
     * core. The independent watchdog is already armed and will reset it. */
    while ((HE36_FLASH->STATR & FLASH_BUSY) != 0u) {
        __asm__ volatile("nop");
    }
    HE36_FLASH->STATR = HE36_FLASH_STATR_EOP | HE36_FLASH_STATR_WRPRTERR;
    const uint32_t restored = (HE36_FLASH->CTLR &
        ~(HE36_FLASH_CTLR_PAGE_PG | HE36_FLASH_CTLR_PAGE_ER |
          HE36_FLASH_CTLR_STRT | HE36_FLASH_CTLR_PG_STRT | FLASH_READ_EXIT)) | saved_mode;
    HE36_FLASH->CTLR = restored;
    HE36_FLASH->CTLR = restored | HE36_FLASH_CTLR_LOCK | FLASH_FAST_LOCK;

    if (result == 0) {
        const volatile uint32_t *flash = (const volatile uint32_t *)(uintptr_t)address;
        for (uint32_t i = 0u; i < HE36_SETTINGS_PAGE_SIZE / sizeof(*page); ++i) {
            const uint32_t value = flash[i];
            if (page ? value != page[i] : (value != 0xE339E339u && value != UINT32_MAX)) {
                result = -1;
                break;
            }
        }
    }

    HE36_RCC->CFGR0 = clock;
    __asm__ volatile("csrs 0x800,%0" :: "r"(irq & IRQ_MASK) : "memory");
    return result;
}

#ifdef HE36_RECOVERY_IMAGE
int he36_recovery_flash_page(uint32_t address, const uint32_t *page)
{
    if (address < HE36_APP_START || address > HE36_APP_COMMIT ||
        (address % HE36_UPDATE_PAGE) != 0u || he36_iwdg_timeout_ms() == 0u) {
        return -1;
    }
    return settings_page_operation(address, page);
}
#endif

int he36_flash_settings_page(uint32_t address, const uint32_t *page)
{
    if (address < HE36_SETTINGS_FLASH_START ||
        address > HE36_SETTINGS_WRITE_END - HE36_SETTINGS_PAGE_SIZE ||
        address % HE36_SETTINGS_PAGE_SIZE != 0u || he36_iwdg_timeout_ms() == 0u) {
        return -1;
    }
    return settings_page_operation(address, page);
}

#ifdef HE36_RGB_EFFECTS
int he36_flash_rgb_page(uint32_t address, const uint32_t *page)
{
    if (address < HE36_RGB_FLASH_START ||
        address > HE36_RGB_FLASH_END - HE36_SETTINGS_PAGE_SIZE ||
        address % HE36_SETTINGS_PAGE_SIZE != 0u || he36_iwdg_timeout_ms() == 0u) {
        return -1;
    }
    return settings_page_operation(address, page);
}
#endif

#ifdef HE36_CALIBRATION_FLASH_WRITES
int he36_flash_calibration_page(uint32_t address, const uint32_t *page)
{
    const uintptr_t source = (uintptr_t)page;
    if (!he36_cal_page_address(address) || he36_iwdg_timeout_ms() == 0u ||
        he36_clock_hz() == 0u || he36_clock_hz() > 144000000u ||
        (HE36_RCC->CFGR0 & HE36_RCC_CFGR0_HPRE_MASK) != 0u ||
        (HE36_FLASH->STATR & FLASH_BUSY) != 0u ||
        (page != NULL && (source % 4u != 0u || source < HE36_SRAM_START ||
                         source > HE36_SRAM_END - HE36_CAL_PAGE_BYTES)))
        return -1;
    return settings_page_operation(address, page);
}
#endif
