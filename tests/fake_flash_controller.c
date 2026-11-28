#include "fake_flash_controller.h"

#include <string.h>

#include "he36_flash_backend.h"
#include "he36_flash.h"
#include "he36_regs.h"

#define FAKE_FLASH_BYTES 0x6000u
#define FAKE_FLASH_BASE HE36_CONFIG_START

static uint8_t s_flash[FAKE_FLASH_BYTES];
static uint32_t s_status;
static uint32_t s_control = HE36_FLASH_CTLR_LOCK;
static uint32_t s_address;
static uint32_t s_erase_count;
static uint32_t s_program_count;
static uint32_t s_key_count;
static uint32_t s_pending_operation;
static int s_busy_reported;
static fake_flash_mode_t s_mode;

static int addr_offset(uint32_t addr, uint32_t len, uint32_t *offset)
{
    if (addr < FAKE_FLASH_BASE || len > FAKE_FLASH_BYTES ||
        addr - FAKE_FLASH_BASE > FAKE_FLASH_BYTES - len) {
        return 0;
    }
    *offset = addr - FAKE_FLASH_BASE;
    return 1;
}

static int start_suppressed(void)
{
    return (s_mode == FAKE_FLASH_MODE_ERASE_NEVER_START &&
            (s_pending_operation == HE36_FLASH_CTLR_PER ||
             s_pending_operation == HE36_FLASH_CTLR_PAGE_ER)) ||
           (s_mode == FAKE_FLASH_MODE_PROGRAM_NEVER_START &&
            s_pending_operation == HE36_FLASH_CTLR_PG);
}

static int operation_stuck(void)
{
    return s_mode == FAKE_FLASH_MODE_ERASE_STUCK_BUSY ||
           s_mode == FAKE_FLASH_MODE_PROGRAM_STUCK_BUSY;
}

static void finish_operation(void)
{
    uint32_t offset;
    if (s_pending_operation == HE36_FLASH_CTLR_PER) {
        if (addr_offset(s_address, HE36_STORE_SECTOR_SIZE, &offset)) {
            memset(&s_flash[offset], HE36_FLASH_ERASED_BYTE_EVEN,
                   HE36_STORE_SECTOR_SIZE);
            for (uint32_t i = 1u; i < HE36_STORE_SECTOR_SIZE; i += 2u) {
                s_flash[offset + i] = HE36_FLASH_ERASED_BYTE_ODD;
            }
        }
        s_erase_count++;
        if (s_mode == FAKE_FLASH_MODE_ERASE_WRITE_PROTECT) {
            s_status |= HE36_FLASH_STATR_WRPRTERR;
        } else {
            s_status |= HE36_FLASH_STATR_EOP;
        }
    } else if (s_pending_operation == HE36_FLASH_CTLR_PAGE_ER) {
        if (addr_offset(s_address, HE36_FLASH_PAGE_SIZE, &offset)) {
            memset(&s_flash[offset], HE36_FLASH_ERASED_BYTE_EVEN,
                   HE36_FLASH_PAGE_SIZE);
            for (uint32_t i = 1u; i < HE36_FLASH_PAGE_SIZE; i += 2u) {
                s_flash[offset + i] = HE36_FLASH_ERASED_BYTE_ODD;
            }
        }
        s_erase_count++;
        s_status |= HE36_FLASH_STATR_EOP;
    }
    s_status &= ~HE36_FLASH_STATR_BSY;
    s_pending_operation = 0u;
    s_busy_reported = 0;
}

uint32_t he36_flash_hw_status(void)
{
    if (s_pending_operation == HE36_FLASH_CTLR_PG &&
        (s_status & HE36_FLASH_STATR_BSY) != 0u && !operation_stuck()) {
        if (s_busy_reported) {
            s_status &= ~HE36_FLASH_STATR_BSY;
            if (s_mode == FAKE_FLASH_MODE_PROGRAM_WRITE_PROTECT) {
                s_status |= HE36_FLASH_STATR_WRPRTERR;
            }
            s_pending_operation = 0u;
            s_busy_reported = 0;
        } else {
            s_busy_reported = 1;
        }
    } else if ((s_pending_operation == HE36_FLASH_CTLR_PER ||
                s_pending_operation == HE36_FLASH_CTLR_PAGE_ER) &&
               (s_status & HE36_FLASH_STATR_BSY) != 0u && !operation_stuck()) {
        if (s_busy_reported) {
            finish_operation();
        } else {
            s_busy_reported = 1;
        }
    }
    return s_status;
}

void he36_flash_hw_write_status(uint32_t value)
{
    /* Controller status flags are write-one-to-clear. BSY is read-only. */
    s_status &= ~(value & (HE36_FLASH_STATR_EOP | HE36_FLASH_STATR_WRPRTERR));
}

uint32_t he36_flash_hw_control(void)
{
    return s_control;
}

void he36_flash_hw_write_control(uint32_t value)
{
    uint32_t old = s_control;
    s_control = value;

    if ((value & HE36_FLASH_CTLR_LOCK) != 0u &&
        (old & HE36_FLASH_CTLR_LOCK) == 0u) {
        return;
    }
    if ((value & HE36_FLASH_CTLR_LOCK) != 0u ||
        (value & HE36_FLASH_CTLR_STRT) == 0u || s_pending_operation != 0u) {
        return;
    }

    if ((value & HE36_FLASH_CTLR_PER) != 0u) {
        s_pending_operation = HE36_FLASH_CTLR_PER;
    } else if ((value & HE36_FLASH_CTLR_PAGE_ER) != 0u) {
        s_pending_operation = HE36_FLASH_CTLR_PAGE_ER;
    }
    if (s_pending_operation != 0u) {
        s_control &= ~HE36_FLASH_CTLR_STRT;
        if (!start_suppressed()) {
            s_status |= HE36_FLASH_STATR_BSY;
            s_busy_reported = 0;
        }
    }
}

void he36_flash_hw_write_key(uint32_t value)
{
    s_key_count++;
    if (s_mode == FAKE_FLASH_MODE_LOCK_FAILURE) {
        return;
    }
    static uint8_t key_state;
    if (value == HE36_FLASH_KEY1) {
        key_state = 1u;
    } else if (value == HE36_FLASH_KEY2 && key_state == 1u) {
        s_control &= ~HE36_FLASH_CTLR_LOCK;
        key_state = 0u;
    } else {
        key_state = 0u;
    }
}

void he36_flash_hw_write_address(uint32_t value)
{
    s_address = value;
}

uint8_t he36_flash_hw_read_byte(uint32_t address)
{
    uint32_t offset;
    if (!addr_offset(address, 1u, &offset)) {
        return 0u;
    }
    return s_flash[offset];
}

void he36_flash_hw_program_halfword(uint32_t address, uint16_t value)
{
    uint32_t offset;
    if (!addr_offset(address, 2u, &offset)) {
        return;
    }
    if (s_mode == FAKE_FLASH_MODE_PROGRAM_NEVER_START ||
        s_mode == FAKE_FLASH_MODE_PROGRAM_STUCK_BUSY) {
        s_pending_operation = HE36_FLASH_CTLR_PG;
        if (s_mode == FAKE_FLASH_MODE_PROGRAM_STUCK_BUSY) {
            s_status |= HE36_FLASH_STATR_BSY;
        }
        return;
    }
    if (s_mode == FAKE_FLASH_MODE_PROGRAM_WRITE_PROTECT) {
        s_status |= HE36_FLASH_STATR_WRPRTERR;
        return;
    }
    s_flash[offset] = (uint8_t)value;
    s_flash[offset + 1u] = (uint8_t)(value >> 8);
    s_program_count++;
    /* Programming completes synchronously and presents a BSY edge. */
    s_status |= HE36_FLASH_STATR_BSY;
    s_pending_operation = HE36_FLASH_CTLR_PG;
    s_busy_reported = 0;
}

void fake_flash_controller_reset(void)
{
    memset(s_flash, 0, sizeof(s_flash));
    for (uint32_t i = 0; i < FAKE_FLASH_BYTES; i++) {
        s_flash[i] = ((i & 1u) != 0u) ? HE36_FLASH_ERASED_BYTE_ODD
                                      : HE36_FLASH_ERASED_BYTE_EVEN;
    }
    s_status = 0u;
    s_control = HE36_FLASH_CTLR_LOCK;
    s_address = 0u;
    s_erase_count = 0u;
    s_program_count = 0u;
    s_key_count = 0u;
    s_pending_operation = 0u;
    s_busy_reported = 0;
    s_mode = FAKE_FLASH_MODE_NORMAL;
}

void fake_flash_controller_mode(fake_flash_mode_t mode)
{
    s_mode = mode;
}

uint32_t fake_flash_controller_erase_count(void) { return s_erase_count; }
uint32_t fake_flash_controller_program_count(void) { return s_program_count; }
uint32_t fake_flash_controller_key_count(void) { return s_key_count; }
uint32_t fake_flash_controller_last_address(void) { return s_address; }
int fake_flash_controller_is_locked(void)
{
    return (s_control & HE36_FLASH_CTLR_LOCK) != 0u;
}
int fake_flash_controller_operation_bits_clear(void)
{
    return (s_control & (HE36_FLASH_CTLR_PER | HE36_FLASH_CTLR_PAGE_ER |
                         HE36_FLASH_CTLR_PG)) == 0u;
}
