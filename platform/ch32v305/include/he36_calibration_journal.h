#ifndef HE36_CALIBRATION_JOURNAL_H
#define HE36_CALIBRATION_JOURNAL_H

#include "he36_calibration.h"
#include "he36_memory.h"

#define HE36_CAL_FLASH_START HE36_CONFIG_START
#define HE36_CAL_FLASH_END HE36_CONFIG_END
#define HE36_CAL_PAGE_BYTES 256u
#define HE36_CAL_SLOTS 16u
#define HE36_CAL_SLOT_BYTES (2u * HE36_CAL_PAGE_BYTES)
_Static_assert(HE36_CAL_SLOTS * HE36_CAL_SLOT_BYTES ==
               HE36_CAL_FLASH_END - HE36_CAL_FLASH_START, "calibration partition size");
_Static_assert(HE36_CAL_FLASH_START % HE36_CAL_PAGE_BYTES == 0, "calibration alignment");

typedef enum {
    HE36_CAL_SAVE_NONE, HE36_CAL_SAVE_WAIT, HE36_CAL_SAVE_BUSY,
    HE36_CAL_SAVE_DONE, HE36_CAL_SAVE_ERROR, HE36_CAL_SAVE_PROTECTED
} he36_cal_save_t;

bool he36_cal_journal_load(he36_cal_snapshot_t *snapshot, uint32_t mapping, uint32_t tuning);
bool he36_cal_journal_begin(const he36_cal_snapshot_t *snapshot);
he36_cal_save_t he36_cal_journal_status(void);
bool he36_cal_journal_has_record(void);
bool he36_cal_journal_writable(void);
uint32_t he36_cal_journal_generation(void);
void he36_cal_journal_step(void);
bool he36_cal_page_address(uint32_t address);
int he36_flash_calibration_page(uint32_t address, const uint32_t *page);

#ifdef HE36_CAL_TEST
const uint8_t *he36_cal_test_address(uint32_t address);
#endif
#endif
