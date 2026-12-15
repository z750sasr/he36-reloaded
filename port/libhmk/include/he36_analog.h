#ifndef HE36_ANALOG_H
#define HE36_ANALOG_H

#include <stdint.h>

void he36_analog_scan(void);
#ifdef HE36_FOUNDATION_APP
/* Raw-HID 0x9F reports active ADC/clock configuration in every Foundation
 * build and adds scan-path counters when HE36_SCAN_DIAGNOSTICS is enabled.
 * Byte 61 is raw-only; byte 62 is fast-scan; byte 63 is counters-enabled (bit 0), with bit 1 set when poll profiling is unavailable. */
void he36_scan_diagnostics_command(uint8_t response[64]);
#ifdef HE36_SCAN_DIAGNOSTICS
void he36_scan_telemetry_command(const uint8_t request[64], uint8_t response[64]);
#endif
#endif

#endif
