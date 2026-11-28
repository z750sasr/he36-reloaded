#ifndef HE36_TEST_FAKE_FLASH_CONTROLLER_H
#define HE36_TEST_FAKE_FLASH_CONTROLLER_H

#include <stdint.h>

typedef enum {
    FAKE_FLASH_MODE_NORMAL = 0,
    FAKE_FLASH_MODE_LOCK_FAILURE,
    FAKE_FLASH_MODE_ERASE_NEVER_START,
    FAKE_FLASH_MODE_PROGRAM_NEVER_START,
    FAKE_FLASH_MODE_ERASE_STUCK_BUSY,
    FAKE_FLASH_MODE_PROGRAM_STUCK_BUSY,
    FAKE_FLASH_MODE_ERASE_WRITE_PROTECT,
    FAKE_FLASH_MODE_PROGRAM_WRITE_PROTECT,
} fake_flash_mode_t;

void fake_flash_controller_reset(void);
void fake_flash_controller_mode(fake_flash_mode_t mode);
uint32_t fake_flash_controller_erase_count(void);
uint32_t fake_flash_controller_program_count(void);
uint32_t fake_flash_controller_key_count(void);
uint32_t fake_flash_controller_last_address(void);
int fake_flash_controller_is_locked(void);
int fake_flash_controller_operation_bits_clear(void);

#endif
