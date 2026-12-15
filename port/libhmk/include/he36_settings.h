
#ifndef HE36_LIBHMK_SETTINGS_H
#define HE36_LIBHMK_SETTINGS_H

#include <stdint.h>
#include <stdbool.h>
#include "he36_settings_journal.h"

enum { HE36_COMMAND_SETTINGS = 0x94 };

void he36_settings_init(void);
void he36_settings_changed(void);
void he36_settings_config_changed(uint32_t offset, uint32_t length);
void he36_settings_task(void);
/* True when a flash service pass requires the caller to refresh its clock. */
bool he36_settings_task_at(uint32_t now);
void he36_settings_command(const uint8_t request[64], uint8_t response[64]);
#ifdef HE36_RGB_EFFECTS
bool he36_settings_migrated(void);
extern bool he36_input_suppressed;
void he36_input_suppression_command(const uint8_t request[64], uint8_t response[64]);
#endif

#endif
