#ifndef HE36_TEST_FAKE_STORE_FLASH_H
#define HE36_TEST_FAKE_STORE_FLASH_H

#include <stdint.h>

typedef enum {
    FAKE_STORE_FAIL_NONE = 0,
    FAKE_STORE_FAIL_ERASE,
    FAKE_STORE_FAIL_PROGRAM_PAYLOAD,
    FAKE_STORE_FAIL_VERIFY_PAYLOAD,
    FAKE_STORE_FAIL_PROGRAM_HEADER,
    FAKE_STORE_FAIL_VERIFY_HEADER,
    FAKE_STORE_FAIL_FINAL_READ,
} fake_store_fail_t;

void fake_store_flash_reset(void);
void fake_store_flash_fail_once(fake_store_fail_t failure);
void fake_store_flash_fail_after(fake_store_fail_t failure, uint32_t completed_halfwords);
const uint8_t *fake_store_flash_ptr(uint32_t addr, uint32_t len);
uint8_t *fake_store_flash_mut_ptr(uint32_t addr, uint32_t len);

#endif
