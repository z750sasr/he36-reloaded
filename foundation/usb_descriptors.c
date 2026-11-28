#include "tusb.h"

static const tusb_desc_device_t device = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = 0x1209,
    .idProduct = 0x0002,
    .bcdDevice = 0x0102,
    .iProduct = 1,
    .bNumConfigurations = 1,
};

static const tusb_desc_device_qualifier_t qualifier = {
    .bLength = sizeof(tusb_desc_device_qualifier_t),
    .bDescriptorType = TUSB_DESC_DEVICE_QUALIFIER,
    .bcdUSB = 0x0200,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .bNumConfigurations = 1,
};

static const uint8_t report[] = {
    TUD_HID_REPORT_DESC_GENERIC_INOUT(64)
};

#define CONFIG_LENGTH (TUD_CONFIG_DESC_LEN + TUD_HID_INOUT_DESC_LEN)
#define HID_CONFIG(type, interval) { \
    9, type, U16_TO_U8S_LE(CONFIG_LENGTH), 1, 1, 0, 0x80, 50, \
    TUD_HID_INOUT_DESCRIPTOR(0, 0, HID_ITF_PROTOCOL_NONE, sizeof(report), \
                             0x01, 0x82, 64, interval) \
}

static const uint8_t high[] = HID_CONFIG(TUSB_DESC_CONFIGURATION, 4);
static const uint8_t full[] = HID_CONFIG(TUSB_DESC_CONFIGURATION, 1);
static const uint8_t other_high[] = HID_CONFIG(TUSB_DESC_OTHER_SPEED_CONFIG, 4);
static const uint8_t other_full[] = HID_CONFIG(TUSB_DESC_OTHER_SPEED_CONFIG, 1);

const uint8_t *tud_descriptor_device_cb(void) { return (const uint8_t *)&device; }
const uint8_t *tud_descriptor_device_qualifier_cb(void) { return (const uint8_t *)&qualifier; }
const uint8_t *tud_descriptor_configuration_cb(uint8_t index)
{
    return index ? NULL : tud_speed_get() == TUSB_SPEED_HIGH ? high : full;
}
const uint8_t *tud_descriptor_other_speed_configuration_cb(uint8_t index)
{
    return index ? NULL : tud_speed_get() == TUSB_SPEED_HIGH ? other_full : other_high;
}
const uint8_t *tud_hid_descriptor_report_cb(uint8_t instance)
{
    return instance ? NULL : report;
}
const uint16_t *tud_descriptor_string_cb(uint8_t index, uint16_t language)
{
    (void)language;
    static const uint16_t lang[] = {0x0304, 0x0409};
    static const uint16_t product[] = {
        0x031C, 'H', 'E', '3', '6', ' ', 'R', 'e', 'c', 'o', 'v', 'e', 'r', 'y'
    };
    return index == 0 ? lang : index == 1 ? product : NULL;
}
