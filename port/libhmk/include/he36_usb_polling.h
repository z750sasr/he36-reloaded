#ifndef HE36_USB_POLLING_H
#define HE36_USB_POLLING_H

#include <stdbool.h>
#include <stdint.h>

#define HE36_COMMAND_USB_POLLING 0x97u
#define HE36_POLLING_INTERVAL_MASK 0x0070u
#define HE36_LEGACY_HIGH_POLLING 0x0004u

/* USB HS intervals 1..7 represent 8000, 4000, 2000, 1000, 500, 250, 125 Hz. */
static inline uint8_t he36_polling_requested(uint16_t options)
{
    const uint8_t interval = (options & HE36_POLLING_INTERVAL_MASK) >> 4;
    return interval ? interval : (options & HE36_LEGACY_HIGH_POLLING ? 1u : 4u);
}

static inline uint8_t he36_polling_effective(uint8_t interval, bool high_speed)
{
    return !high_speed && interval < 4u ? 4u : interval;
}

static inline uint8_t he36_polling_descriptor_interval(uint8_t interval, bool high_speed)
{
    return high_speed ? interval : 1u << (he36_polling_effective(interval, false) - 4u);
}

uint8_t he36_usb_boot_interval(void);
void he36_usb_polling_init(void);
uint8_t he36_usb_polling_interval(bool high_speed);
void he36_usb_polling_command(const uint8_t request[64], uint8_t response[64]);
#endif
