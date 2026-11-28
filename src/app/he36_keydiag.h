/*
 * HE36 Reloaded - vendor diagnostic report: page packing, no hardware.
 *
 * The keyboard answers a 63-byte vendor-defined HID feature report (usage
 * page 0xFF00) on its existing HID interface. The host writes a request
 * ([0] command, [1] page) with SET_REPORT and reads the answer back with
 * GET_REPORT; both directions are ordinary control transfers on endpoint 0,
 * so nothing here touches the interrupt IN path that carries keystrokes.
 *
 * Why a report and not the debug probe: on this part a memory read halts the
 * core (D-038), so a probe-based observation of a running keyboard stops it.
 * A feature report is read by the host while the firmware keeps scanning.
 *
 * This file is deliberately free of register access and of TinyUSB, so the
 * exact byte layout is unit-tested on the host before any image is flashed.
 *
 * Response layout, all little-endian:
 *   [0] command echo   [1] page echo   [2] status   [3..62] payload
 */
#ifndef HE36_KEYDIAG_H
#define HE36_KEYDIAG_H

#include <stdint.h>

/* One feature report, no report id: 63 bytes fit an untouched EP0 buffer. */
#define HE36_KEYDIAG_REPORT_LEN 63u
#define HE36_KEYDIAG_HDR_LEN 3u
/* The key count this layout was sized for. A smaller view still packs. */
#define HE36_KEYDIAG_MAX_KEYS 36u

enum {
    HE36_KEYDIAG_CMD_ID = 0x00,
    HE36_KEYDIAG_CMD_KEYS = 0x01,
    HE36_KEYDIAG_CMD_PEAK = 0x02,
    HE36_KEYDIAG_CMD_STATE = 0x03,
    HE36_KEYDIAG_CMD_HID = 0x04
};

enum {
    HE36_KEYDIAG_OK = 0,
    HE36_KEYDIAG_ERR_COMMAND = 1,
    HE36_KEYDIAG_ERR_PAGE = 2,
    HE36_KEYDIAG_ERR_NO_DATA = 3
};

/* View flags, byte 11 of the identity page. */
#define HE36_KEYDIAG_FLAG_SENSOR 0x01u
#define HE36_KEYDIAG_FLAG_WATCHDOG 0x02u
#define HE36_KEYDIAG_FLAG_MOUNTED 0x04u
#define HE36_KEYDIAG_FLAG_HOST 0x08u

/* Identity page magic ('H36D' little-endian) and layout version. */
#define HE36_KEYDIAG_MAGIC 0x44363348u
#define HE36_KEYDIAG_VERSION 0x0100u

/* Records per page for the paged commands. */
#define HE36_KEYDIAG_KEYS_PER_PAGE 10u
#define HE36_KEYDIAG_WORDS_PER_PAGE 30u
/* Bytes per key record in the KEYS page: raw, filtered, delta. */
#define HE36_KEYDIAG_KEY_RECORD 6u

/*
 * Everything the packer needs, filled by the application each time a report
 * is requested. Pointers must stay valid for the duration of the call.
 */
typedef struct {
    uint16_t const *raw;      /* last ADC value per key */
    uint16_t const *filtered; /* smoothed value per key */
    uint16_t const *baseline; /* rest reference per key */
    uint16_t const *peak;     /* largest |filtered - baseline| seen */
    uint16_t const *hid;      /* HID usage per key, 0xFFFF for none */
    uint32_t pressed;         /* keys 0..31, bit set = down */
    uint32_t pressed_hi;      /* keys 32..35, bit 0 = key 32 */
    uint32_t ever;            /* keys 0..31 that have been down */
    uint32_t ever_hi;         /* keys 32..35, bit 0 = key 32 */
    uint32_t presses;         /* press events since boot */
    uint32_t uptime_ms;
    uint32_t scan_seq;        /* completed three-bank scans */
    uint32_t adc_errors;      /* scanner timeouts */
    uint32_t sets;            /* SET_REPORT requests received */
    uint32_t gets;            /* GET_REPORT requests served */
    uint16_t max_delta;       /* largest |delta| seen on any key */
    uint16_t rest_delta;      /* largest |delta| on a never-pressed key */
    uint8_t key_count;        /* 1..HE36_KEYDIAG_MAX_KEYS */
    uint8_t bank_count;
    uint8_t last_key;         /* key of the most recent press */
    int16_t last_delta;       /* its delta at the moment of the press */
    uint8_t flags;            /* HE36_KEYDIAG_FLAG_* */
} he36_keydiag_view_t;

/*
 * Pack one response. `request` may be NULL or shorter than 2 bytes, in which
 * case the command and page are treated as 0. Returns the number of bytes
 * written, which is min(out_len, HE36_KEYDIAG_REPORT_LEN); the buffer is
 * zero-filled first, so unused payload bytes read as 0 and never leak stack.
 */
uint16_t he36_keydiag_build(uint8_t const *request, uint16_t request_len,
                            uint8_t *out, uint16_t out_len,
                            he36_keydiag_view_t const *view);

#endif /* HE36_KEYDIAG_H */
