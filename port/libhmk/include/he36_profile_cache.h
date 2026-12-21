#ifndef HE36_PROFILE_CACHE_H
#define HE36_PROFILE_CACHE_H
#include <stdint.h>
#include <stdbool.h>
void he36_profiles_attach(const uint8_t *record, unsigned count);
void he36_profiles_committed(const uint8_t *record);
bool he36_profiles_validate(const uint8_t *record, uint32_t size, uint32_t lighting);
#endif
