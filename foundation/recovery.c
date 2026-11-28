#include "he36_recovery.h"
#include "he36_iwdg.h"
#include "he36_platform.h"
#ifndef HE36_RECOVERY_HOST_TEST
#include "he36_usb_hs.h"
#include "he36_regs.h"
#include "tusb.h"
#include "device/dcd.h"
#endif
#include <stdbool.h>
#include <string.h>

#define REPORT_SIZE 64u
#define UPDATE_MAGIC 0x48333641u
#define BEGIN 0xA0u
#define WRITE 0xA1u
#define FINISH 0xA2u
#define INFO 0xA3u
#define RESTART 0xA4u
#define CAP_RESTART 1u

static uint32_t image_size;
static uint32_t image_crc;
static uint32_t received;
static uint32_t page[HE36_UPDATE_PAGE / sizeof(uint32_t)];
static uint8_t request[REPORT_SIZE];
static uint8_t reply[REPORT_SIZE];
static bool update_verified;
#ifndef HE36_RECOVERY_HOST_TEST
static bool request_pending;
static bool reply_pending;
static bool restart_armed;
static bool restart_ready;
#endif

#ifdef HE36_RECOVERY_HOST_TEST
extern const uint32_t *application_words(void);
#else
static const uint32_t *application_words(void)
{
    return (const uint32_t *)HE36_APP_START;
}
#endif

static bool valid_size(uint32_t length)
{
    return length >= 0x200u && length <= HE36_APP_CAPACITY && (length & 3u) == 0u;
}

static bool image_matches(uint32_t length, uint32_t crc)
{
    const uint32_t *app = application_words();
    if (!valid_size(length)) {
        return false;
    }
    if ((app[0] & 0xFFFu) != 0x2B7u || (app[1] & 0xFFFFFu) != 0x28293u ||
        app[2] != 0x28067u || app[3] != HE36_APP_FORMAT ||
        app[4] != HE36_APP_START || app[16] != 0x20007E00u) {
        return false;
    }
    const uint32_t handler = (app[0] & ~0xFFFu) +
                             (uint32_t)((int32_t)app[1] >> 20);
    if ((handler & 1u) || handler < HE36_APP_START + 0x1E0u ||
        handler >= HE36_APP_START + length) {
        return false;
    }
    return he36_crc32(app, length) == crc;
}

#ifndef HE36_RECOVERY_HOST_TEST
void he36_recovery_boot(void)
{
    const uint32_t cause = he36_iwdg_reset_flags();
    const bool requested = (cause & HE36_RSTF_SFT) &&
        HE36_BOOT_WORDS[0] == HE36_BOOT_COOKIE &&
        HE36_BOOT_WORDS[1] == (uint32_t)~HE36_BOOT_COOKIE;
    HE36_BOOT_WORDS[0] = 0u;
    HE36_BOOT_WORDS[1] = 0u;
    const uint32_t *commit = (const uint32_t *)HE36_APP_COMMIT;
    if (!requested && commit[0] == UPDATE_MAGIC && commit[3] == ~commit[1] &&
        image_matches(commit[1], commit[2])) {
        __asm__ volatile("csrci mstatus,8; jr %0" :: "r"(HE36_APP_START) : "memory");
        __builtin_unreachable();
    }
}

#endif

static uint32_t get32(unsigned i)
{
    return (uint32_t)request[i] | ((uint32_t)request[i + 1u] << 8) |
           ((uint32_t)request[i + 2u] << 16) | ((uint32_t)request[i + 3u] << 24);
}

static void put32(unsigned i, uint32_t value)
{
    for (unsigned n = 0; n < 4u; ++n) {
        reply[i + n] = (uint8_t)(value >> (8u * n));
    }
}

static bool replace_page(uint32_t address)
{
    return he36_recovery_flash_page(address, NULL) == 0 &&
           he36_recovery_flash_page(address, page) == 0;
}

static uint8_t process(void)
{
    switch (request[0]) {
    case INFO:
        memcpy(reply + 2, "HE36", 4);
        reply[6] = 1;
        put32(7, HE36_APP_CAPACITY);
        reply[11] = CAP_RESTART;
        reply[12] = update_verified;
        return 0;
    case BEGIN: {
        const uint32_t length = get32(1);
        if (!valid_size(length) || he36_iwdg_timeout_ms() == 0u) {
            return 1;
        }
        image_size = 0;
        received = 0;
        update_verified = false;
        if (he36_recovery_flash_page(HE36_APP_COMMIT, NULL) != 0) {
            return 2;
        }
        image_crc = get32(5);
        image_size = length;
        memset(page, 0, sizeof(page));
        return 0;
    }
    case WRITE: {
        const uint32_t offset = get32(1);
        const unsigned count = request[5];
        const unsigned page_offset = received % HE36_UPDATE_PAGE;
        if (!image_size || offset != received || !count || count > REPORT_SIZE - 6u ||
            count > image_size - received || count > HE36_UPDATE_PAGE - page_offset) {
            return 1;
        }
        memcpy((uint8_t *)page + page_offset, request + 6, count);
        received += count;
        if (received == image_size || (received % HE36_UPDATE_PAGE) == 0u) {
            if (!replace_page(HE36_APP_START + offset - page_offset)) {
                image_size = 0;
                return 2;
            }
            memset(page, 0, sizeof(page));
        }
        put32(2, received);
        return 0;
    }
    case FINISH:
        if (!image_size || received != image_size || !image_matches(image_size, image_crc)) {
            return 3;
        }
        page[0] = UPDATE_MAGIC;
        page[1] = image_size;
        page[2] = image_crc;
        page[3] = ~image_size;
        image_size = 0;
        update_verified = he36_recovery_flash_page(HE36_APP_COMMIT, page) == 0;
        return update_verified ? 0 : 2;
    case RESTART:
        return update_verified && !image_size ? 0 : 3;
    default:
        return 1;
    }
}

#ifndef HE36_RECOVERY_HOST_TEST
void tud_hid_set_report_cb(uint8_t instance, uint8_t id, hid_report_type_t type,
                           const uint8_t *data, uint16_t size)
{
    if (instance == 0 && id == 0 && type == HID_REPORT_TYPE_OUTPUT &&
        size == REPORT_SIZE && !request_pending && !reply_pending && !restart_armed) {
        memcpy(request, data, size);
        request_pending = true;
    }
}

uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t id, hid_report_type_t type,
                               uint8_t *buffer, uint16_t size)
{
    (void)instance;
    (void)id;
    (void)type;
    (void)buffer;
    (void)size;
    return 0;
}

void tud_hid_report_complete_cb(uint8_t instance, const uint8_t *report, uint16_t length)
{
    if (instance == 0 && length == REPORT_SIZE && restart_armed &&
        report[0] == RESTART && report[1] == 0) {
        restart_ready = true;
    }
}

int main(void)
{
    he36_tick_init();
    (void)he36_iwdg_start(8000u);
    while (he36_usbhs_clock_enable() != 0) {
        he36_iwdg_feed();
        he36_delay_ms(50);
    }
    he36_usbhs_soft_reset();
    /* The WCH driver attaches during init. Complete the detach interval
     * first so USB can be serviced as soon as the host sees the pull-up. */
    he36_delay_ms(150);
    tusb_init();
    uint16_t previous_frame = he36_usbhs_frame();
    for (;;) {
        he36_iwdg_feed();
        he36_usbhs_poll();
        const uint16_t frame = he36_usbhs_frame();
        /* The WCH DCD only reports suspend. Advancing frames prove the host
         * resumed and let TinyUSB send a reply on the interrupt endpoint. */
        if (frame != previous_frame && tud_suspended()) {
            dcd_event_bus_signal(HE36_USB_RHPORT, DCD_EVENT_RESUME, false);
        }
        previous_frame = frame;
        tud_task();
        if (restart_ready) {
            /* The host has received the reply before the USB device disconnects. */
            he36_usbhs_pullup(0);
            he36_delay_ms(150);
            HE36_BOOT_WORDS[0] = 0u;
            HE36_BOOT_WORDS[1] = 0u;
            he36_iwdg_clear_reset_flags();
            HE36_PFIC->CFGR = 0xBEEF0000u | (1u << 7);
            for (;;) { __asm__ volatile("nop"); }
        }
        if (request_pending) {
            memset(reply, 0, sizeof(reply));
            reply[0] = request[0];
            reply[1] = process();
            restart_armed = reply[0] == RESTART && reply[1] == 0;
            request_pending = false;
            reply_pending = true;
        }
        if (reply_pending && tud_hid_ready() && tud_hid_report(0, reply, sizeof(reply))) {
            reply_pending = false;
        }
    }
}
#endif
