#ifndef HE36_RECOVERY_H
#define HE36_RECOVERY_H

#define HE36_RECOVERY_START 0x08020000
#define HE36_RECOVERY_END   0x08030000
#define HE36_APP_START      0x08000100
#define HE36_APP_COMMIT     0x0801DF00
#define HE36_APP_CAPACITY   (HE36_APP_COMMIT - HE36_APP_START)
#define HE36_UPDATE_PAGE    256
#define HE36_APP_FORMAT 0x46363348
#define HE36_BOOT_COOKIE    0x48453336

#ifndef __ASSEMBLER__
#include <stdint.h>
#define HE36_BOOT_WORDS ((volatile uint32_t *)0x20005FF8u)
void he36_recovery_boot(void);
int he36_recovery_flash_page(uint32_t address, const uint32_t *page);
#endif
#endif
