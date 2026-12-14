#ifndef HE36_TEST_PLATFORM_H
#define HE36_TEST_PLATFORM_H

#include <stdint.h>

uint64_t he36_micros(void);
void he36_delay_us(uint32_t microseconds);
uint32_t he36_clock_hz(void);

#endif
