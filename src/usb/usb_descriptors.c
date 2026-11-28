/*
 * HE36 Reloaded - USB descriptors: boot-protocol HID keyboard plus the
 * vendor-defined feature report that carries the diagnostic channel.
 *
 * The identity is provisional. The vendor id 0x1209 is the pid.codes
 * community id used for open-hardware projects and 0x0001 is its 'unassigned
 * test' product id, so no other product's identity is claimed. Replace both
 * (and the strings) when the project registers its own id; see
 * docs/DECISIONS.md.
 */
#include "tusb.h"

#include "he36_hid_vendor.h"
#include "he36_usb_descriptors.h"

#include <string.h>

/*
 * Which descriptor the host asked for, and how often.
 *
 * This is the honest floor of USB debugging without a bus analyser: TinyUSB
 * calls exactly one of the callbacks below per descriptor request, so the
 * counters separate "the host never got a device descriptor" from "the host
 * read the device descriptor and then gave up on the configuration" - the two
 * look identical from Windows ("Device Descriptor Request Failed") and have
 * different causes. Saturating counts: 16 bits is far more than one
 * enumeration needs, and the mailbox must never wrap silently.
 */
enum {
    DESC_DEVICE = 0,
    DESC_QUALIFIER,
    DESC_CONFIG,
    DESC_OTHER_SPEED,
    DESC_STRING,
    DESC_REPORT,
    DESC_COUNT
};

static uint32_t s_desc_count[DESC_COUNT];
static uint32_t s_desc_last_string;
static uint32_t s_mounts;

void he36_usb_desc_note(uint32_t which, uint32_t detail)
{
    if (which >= (uint32_t)DESC_COUNT) {
        return;
    }
    if (s_desc_count[which] < 0xFFFFu) {
        s_desc_count[which]++;
    }
    if (which == (uint32_t)DESC_STRING) {
        s_desc_last_string = detail & 0xFFu;
    }
}

void he36_usb_desc_note_mount(void)
{
    if (s_mounts < 0xFFFFu) {
        s_mounts++;
    }
}

void he36_usb_desc_stats(uint32_t out[4])
{
    out[0] = s_desc_count[DESC_DEVICE] | (s_desc_count[DESC_QUALIFIER] << 16);
    out[1] = s_desc_count[DESC_CONFIG] | (s_desc_count[DESC_OTHER_SPEED] << 16);
    out[2] = s_desc_count[DESC_STRING] | (s_desc_last_string << 16);
    out[3] = s_desc_count[DESC_REPORT] | (s_mounts << 16);
}

#define HE36_USB_VID 0x1209u
#define HE36_USB_PID 0x0001u

enum {
    ITF_NUM_HID = 0,
    ITF_NUM_HID_VENDOR,
    ITF_NUM_TOTAL
};

#define EPNUM_HID 0x81
/*
 * The diagnostic interface gets its own interrupt endpoint because a HID
 * interface must declare one, and its own interface because of how Windows
 * shares HID devices: the interface that carries the keyboard collection is
 * opened exclusively by the keyboard driver, and CreateFile on it fails with
 * ERROR_ACCESS_DENIED no matter what share mode is asked for. A second
 * interface with a vendor collection is a separate device interface that user
 * mode can open for reading and writing.
 */
#define EPNUM_HID_VENDOR 0x82
/* High-speed interval unit is the 125 us microframe: 8 microframes = 1 ms,
 * i.e. the same polling rate as a normal full-speed keyboard. */
#define HE36_HID_EP_INTERVAL 8
/* Keyboard endpoint packet size: one boot report, unchanged from the image the
 * operator already validated. */
#define HE36_HID_EP_BUFSIZE 8u

static tusb_desc_device_t const s_device_desc = {
    .bLength         = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB          = 0x0200,
    .bDeviceClass    = 0x00,
    .bDeviceSubClass = 0x00,
    .bDeviceProtocol = 0x00,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor        = HE36_USB_VID,
    .idProduct       = HE36_USB_PID,
    .bcdDevice       = 0x0100,
    .iManufacturer   = 0x01,
    .iProduct        = 0x02,
    .iSerialNumber   = 0x03,
    .bNumConfigurations = 0x01
};

uint8_t const *tud_descriptor_device_cb(void)
{
    he36_usb_desc_note(DESC_DEVICE, 0u);
    return (uint8_t const *)&s_device_desc;
}

/*
 * A high-speed device must answer GET_DESCRIPTOR(DEVICE_QUALIFIER) and the
 * other-speed configuration; a host that cannot do high speed uses them to
 * run the device at full speed.
 */
#if TUD_OPT_HIGH_SPEED
static tusb_desc_device_qualifier_t const s_qualifier_desc = {
    .bLength         = sizeof(tusb_desc_device_qualifier_t),
    .bDescriptorType = TUSB_DESC_DEVICE_QUALIFIER,
    .bcdUSB          = 0x0200,
    .bDeviceClass    = 0x00,
    .bDeviceSubClass = 0x00,
    .bDeviceProtocol = 0x00,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .bNumConfigurations = 0x01,
    .bReserved          = 0x00
};

uint8_t const *tud_descriptor_device_qualifier_cb(void)
{
    he36_usb_desc_note(DESC_QUALIFIER, 0u);
    return (uint8_t const *)&s_qualifier_desc;
}
#endif /* TUD_OPT_HIGH_SPEED */

/*
 * Two interfaces, two descriptors, and no report id anywhere.
 *
 * Interface 0 is the keyboard: the boot report, 8 bytes (modifiers, reserved,
 * six key codes). It is byte-for-byte what the previous image sent, so a host
 * that already accepted this keyboard keeps accepting it.
 *
 * Interface 1 is the diagnostic channel: a vendor collection on usage page
 * 0xFF00 with a single 63-byte feature report, described in he36_hid_vendor.h.
 * It declares one interrupt endpoint because a HID interface must, and never
 * uses it; the traffic is GET_REPORT/SET_REPORT control transfers.
 *
 * No report id on purpose. An id would turn the 8-byte keyboard report into
 * nine bytes and change the stream Windows already accepts, and neither report
 * needs one: the two live on different interfaces and different transfer types.
 *
 * The names are not static because tools/validate_elf.py finds both arrays in
 * the built image and parses them: a descriptor that says anything other than
 * "8-byte keyboard input, no report id" and "63-byte vendor feature, no report
 * id" must fail the build, not the enumeration.
 */
uint8_t const he36_hid_report_desc[] = {
    TUD_HID_REPORT_DESC_KEYBOARD(),
};

uint8_t const he36_hid_vendor_desc[] = {
    /* Usage Page (Vendor Defined 0xFF00) */
    0x06, 0x00, 0xFF,
    /* Usage (0x01): the collection */
    0x09, 0x01,
    /* Collection (Application) */
    0xA1, 0x01,
    /*   Usage (0x02): the inert input field. Every main item carries its own
     *   usage, the way the keyboard descriptor does and QMK's raw-HID
     *   descriptor does. A field that only inherits the collection's usage is
     *   refused by the Windows HID parser, which fails the whole interface with
     *   STATUS_COULD_NOT_INTERPRET (Code 10) - measured on this board. */
    0x09, 0x02,
    /*   Logical Minimum (0) */
    0x15, 0x00,
    /*   Logical Maximum (255) */
    0x26, 0xFF, 0x00,
    /*   Report Size (8) */
    0x75, 0x08,
    /*   Report Count (1) */
    0x95, 0x01,
    /*   Input (Data,Var,Abs): one byte, never sent. This collection exists
     *   for its feature report, and Windows' HID parser will not start a
     *   collection that offers it no input or output report at all - the
     *   interface comes up as "This device cannot start. (Code 10)" and the
     *   feature report is unreachable. The report costs one descriptor item and
     *   no RAM: the endpoint is opened and simply never queued. */
    0x81, 0x02,
    /*   Usage (0x03): the feature field */
    0x09, 0x03,
    /*   Report Count (63) */
    0x95, 0x3F,
    /*   Feature (Data,Var,Abs) */
    0xB1, 0x02,
    /* End Collection */
    0xC0,
};

/* A HID report descriptor is limited to 4 KiB; these are nowhere near it, and a
 * runaway array is a bug worth failing the build over. */
_Static_assert(sizeof(he36_hid_report_desc) < 128u,
               "keyboard report descriptor is larger than expected");
_Static_assert(sizeof(he36_hid_vendor_desc) < 128u,
               "vendor report descriptor is larger than expected");

uint8_t const *tud_hid_descriptor_report_cb(uint8_t instance)
{
    he36_usb_desc_note(DESC_REPORT, instance);
    if (instance == (uint8_t)ITF_NUM_HID_VENDOR) {
        return he36_hid_vendor_desc;
    }
    return he36_hid_report_desc;
}

#define CONFIG_TOTAL_LEN \
    (TUD_CONFIG_DESC_LEN + TUD_HID_DESC_LEN + TUD_HID_DESC_LEN)

/*
 * The keyboard endpoint keeps its 8-byte packets: that is what a boot-protocol
 * host expects, and raising it would have changed the endpoint a working
 * keyboard already uses. The vendor endpoint is sized for the whole feature
 * report, though it is never sent on the wire - TinyUSB clamps GET_REPORT to
 * CFG_TUD_HID_EP_BUFSIZE, and that is what makes the 63-byte answer fit.
 */
static uint8_t const s_config_desc[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, CONFIG_TOTAL_LEN,
                          TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 100),
    TUD_HID_DESCRIPTOR(ITF_NUM_HID, 0, HID_ITF_PROTOCOL_KEYBOARD,
                       sizeof(he36_hid_report_desc), EPNUM_HID,
                       HE36_HID_EP_BUFSIZE, HE36_HID_EP_INTERVAL),
    TUD_HID_DESCRIPTOR(ITF_NUM_HID_VENDOR, 0, HID_ITF_PROTOCOL_NONE,
                       sizeof(he36_hid_vendor_desc), EPNUM_HID_VENDOR,
                       CFG_TUD_HID_EP_BUFSIZE, HE36_HID_EP_INTERVAL)
};

uint8_t const *tud_descriptor_configuration_cb(uint8_t index)
{
    (void)index;
    he36_usb_desc_note(DESC_CONFIG, index);
    return s_config_desc;
}

/* Full-speed twin of the configuration descriptor, served through the
 * qualifier's GET_DESCRIPTOR(OTHER_SPEED_CONFIGURATION). */
#if TUD_OPT_HIGH_SPEED
static uint8_t const s_other_speed_desc[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, CONFIG_TOTAL_LEN,
                          TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 100),
    TUD_HID_DESCRIPTOR(ITF_NUM_HID, 0, HID_ITF_PROTOCOL_KEYBOARD,
                       sizeof(he36_hid_report_desc), EPNUM_HID,
                       HE36_HID_EP_BUFSIZE, 10),
    TUD_HID_DESCRIPTOR(ITF_NUM_HID_VENDOR, 0, HID_ITF_PROTOCOL_NONE,
                       sizeof(he36_hid_vendor_desc), EPNUM_HID_VENDOR,
                       CFG_TUD_HID_EP_BUFSIZE, 10)
};

uint8_t const *tud_descriptor_other_speed_configuration_cb(uint8_t index)
{
    (void)index;
    he36_usb_desc_note(DESC_OTHER_SPEED, 0u);
    return s_other_speed_desc;
}
#endif /* TUD_OPT_HIGH_SPEED */

/*
 * HID class callbacks.
 *
 *   - GET_REPORT(feature) on the vendor interface: the diagnostic answer,
 *     packed by the application.
 *   - SET_REPORT(feature) on the vendor interface: the request that selects the
 *     next answer.
 *   - Anything on the keyboard interface is answered with nothing (return 0),
 *     which makes the stack stall it: sending a stale keystroke report to a host
 *     that asked for one would type a character nobody pressed.
 *   - SET_REPORT(output): the host's LED state (Caps/Num/Scroll), acknowledged
 *     and not yet acted on - driving those indicators is a later phase.
 */
/*
 * TinyUSB numbers HID instances in descriptor order, so instance 1 is interface
 * 1. That equivalence is what lets these callbacks tell the two apart, so it is
 * asserted rather than assumed.
 */
_Static_assert(ITF_NUM_HID == 0 && ITF_NUM_HID_VENDOR == 1,
               "HID instance numbers must match their interface numbers");

uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id,
                              hid_report_type_t report_type, uint8_t *buffer,
                              uint16_t reqlen)
{
    (void)report_id;

    if (instance != (uint8_t)ITF_NUM_HID_VENDOR
        || report_type != HID_REPORT_TYPE_FEATURE) {
        return 0u;
    }
    return he36_vdiag_get_response(buffer, reqlen);
}

void tud_hid_set_report_cb(uint8_t instance, uint8_t report_id,
                           hid_report_type_t report_type, uint8_t const *buffer,
                           uint16_t bufsize)
{
    (void)report_id;

    if (instance == (uint8_t)ITF_NUM_HID_VENDOR
        && report_type == HID_REPORT_TYPE_FEATURE) {
        he36_vdiag_set_request(buffer, bufsize);
    }
}

enum {
    STRID_LANGID = 0,
    STRID_MANUFACTURER,
    STRID_PRODUCT,
    STRID_SERIAL,
    STRID_COUNT
};

static char const *const s_strings[STRID_COUNT] = {
    (const char[]){0x09, 0x04}, /* 0x0409: English (United States) */
    "he36_reloaded",
    "HE36 Keyboard",
    "HE36R-0001",
};

static uint16_t s_desc_str[32 + 1];

uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t langid)
{
    size_t chars;

    (void)langid;

    he36_usb_desc_note(DESC_STRING, index);

    if (index >= STRID_COUNT) {
        return NULL;
    }

    if (index == STRID_LANGID) {
        s_desc_str[1] = (uint16_t)s_strings[STRID_LANGID][0];
        s_desc_str[1] |= (uint16_t)s_strings[STRID_LANGID][1] << 8;
        chars = 1u;
    } else {
        const char *str = s_strings[index];
        size_t i;

        chars = strlen(str);
        if (chars > (sizeof(s_desc_str) / sizeof(s_desc_str[0])) - 1u) {
            chars = (sizeof(s_desc_str) / sizeof(s_desc_str[0])) - 1u;
        }
        for (i = 0u; i < chars; i++) {
            s_desc_str[1 + i] = (uint16_t)(unsigned char)str[i];
        }
    }

    s_desc_str[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2u * chars + 2u));

    return s_desc_str;
}