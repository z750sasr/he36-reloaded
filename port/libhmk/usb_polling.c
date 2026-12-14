#include "he36_usb_polling.h"

#include <string.h>

#include "eeconfig.h"
#include "tusb.h"

static uint8_t s_boot_interval;

void he36_usb_polling_init(void)
{
    s_boot_interval = he36_polling_requested(eeconfig->options.raw);
}

uint8_t he36_usb_boot_interval(void) { return s_boot_interval; }

uint8_t he36_usb_polling_interval(bool high_speed)
{
    return he36_polling_descriptor_interval(s_boot_interval, high_speed);
}

void he36_usb_polling_command(const uint8_t request[64], uint8_t response[64])
{
    const uint8_t operation = request[1];
    const uint8_t interval = request[2];
    const bool high_speed = tud_speed_get() == TUSB_SPEED_HIGH;

    memset(response, 0, 64);
    response[0] = HE36_COMMAND_USB_POLLING;
    if (operation > 1u || (operation == 1u && (!interval || interval > 7u))) {
        response[1] = 1u;
        return;
    }
    if (operation == 1u && interval != he36_polling_requested(eeconfig->options.raw)) {
        eeconfig_options_t options = eeconfig->options;
        options.raw = (options.raw & ~HE36_POLLING_INTERVAL_MASK) | ((uint16_t)interval << 4);
        options.high_polling_rate_enabled = interval == 1u;
        if (!EECONFIG_WRITE(options, &options)) {
            response[1] = 1u;
            return;
        }
    }
    response[2] = he36_polling_requested(eeconfig->options.raw);
    response[3] = he36_polling_effective(s_boot_interval, high_speed);
    response[4] = high_speed;
}
