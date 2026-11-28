/*
 * Internal flash-controller access seam.
 *
 * Production builds use the memory-mapped CH32V30x registers directly. Host
 * tests replace only these primitive accesses so the production flash driver
 * state machine can be exercised without MMIO or a device.
 */
#ifndef HE36_FLASH_BACKEND_H
#define HE36_FLASH_BACKEND_H

#include <stdint.h>

#ifdef HE36_FLASH_TEST_BACKEND
uint32_t he36_flash_hw_status(void);
void he36_flash_hw_write_status(uint32_t value);
uint32_t he36_flash_hw_control(void);
void he36_flash_hw_write_control(uint32_t value);
void he36_flash_hw_write_key(uint32_t value);
void he36_flash_hw_write_address(uint32_t value);
uint8_t he36_flash_hw_read_byte(uint32_t address);
void he36_flash_hw_program_halfword(uint32_t address, uint16_t value);
#else
#include "he36_regs.h"

static inline uint32_t he36_flash_hw_status(void)
{
    return HE36_FLASH->STATR;
}

static inline void he36_flash_hw_write_status(uint32_t value)
{
    HE36_FLASH->STATR = value;
}

static inline uint32_t he36_flash_hw_control(void)
{
    return HE36_FLASH->CTLR;
}

static inline void he36_flash_hw_write_control(uint32_t value)
{
    HE36_FLASH->CTLR = value;
}

static inline void he36_flash_hw_write_key(uint32_t value)
{
    HE36_FLASH->KEYR = value;
}

static inline void he36_flash_hw_write_address(uint32_t value)
{
    HE36_FLASH->ADDR = value;
}

static inline uint8_t he36_flash_hw_read_byte(uint32_t address)
{
    return *(const volatile uint8_t *)address;
}

static inline void he36_flash_hw_program_halfword(uint32_t address, uint16_t value)
{
    *(volatile uint16_t *)address = value;
}
#endif

#endif /* HE36_FLASH_BACKEND_H */
