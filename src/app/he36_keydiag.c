/*
 * HE36 Reloaded - vendor diagnostic report packing (see he36_keydiag.h).
 *
 * Every paged command returns as many whole records as fit in one 63-byte
 * report; a page whose first key is past the end is refused rather than
 * returning a silent all-zero page, because a zero page and a page of healthy
 * keys at rest look identical to a host that does not read the status byte.
 */
#include "he36_keydiag.h"

#include <string.h>

static void put8(uint8_t *out, uint16_t out_len, uint16_t off, uint32_t v)
{
    if ((uint32_t)off + 1u <= out_len) {
        out[off] = (uint8_t)(v & 0xFFu);
    }
}

static void put16(uint8_t *out, uint16_t out_len, uint16_t off, uint32_t v)
{
    if ((uint32_t)off + 2u <= out_len) {
        out[off] = (uint8_t)(v & 0xFFu);
        out[off + 1u] = (uint8_t)((v >> 8) & 0xFFu);
    }
}

static void put32(uint8_t *out, uint16_t out_len, uint16_t off, uint32_t v)
{
    if ((uint32_t)off + 4u <= out_len) {
        out[off] = (uint8_t)(v & 0xFFu);
        out[off + 1u] = (uint8_t)((v >> 8) & 0xFFu);
        out[off + 2u] = (uint8_t)((v >> 16) & 0xFFu);
        out[off + 3u] = (uint8_t)((v >> 24) & 0xFFu);
    }
}

/* A delta that cannot fit the record is clamped, never wrapped: a wrapped
 * delta reads as a key moving the opposite way, which is the one thing the
 * polarity question must not be confused by. */
static uint16_t clamp_delta(int32_t delta)
{
    if (delta > 32767) {
        return 32767u;
    }
    if (delta < -32768) {
        return (uint16_t)0x8000u;
    }
    return (uint16_t)(uint32_t)delta;
}

static uint8_t key_count(he36_keydiag_view_t const *view)
{
    uint8_t n = view->key_count;

    if (n > (uint8_t)HE36_KEYDIAG_MAX_KEYS) {
        n = (uint8_t)HE36_KEYDIAG_MAX_KEYS;
    }
    return n;
}

static int16_t key_delta(he36_keydiag_view_t const *view, uint8_t key)
{
    if (view->filtered == NULL || view->baseline == NULL) {
        return 0;
    }
    return (int16_t)clamp_delta((int32_t)view->filtered[key]
                                - (int32_t)view->baseline[key]);
}

static uint16_t fill_id(uint8_t *out, uint16_t out_len,
                        he36_keydiag_view_t const *view)
{
    put32(out, out_len, 3u, HE36_KEYDIAG_MAGIC);
    put16(out, out_len, 7u, HE36_KEYDIAG_VERSION);
    put8(out, out_len, 9u, key_count(view));
    put8(out, out_len, 10u, view->bank_count);
    put8(out, out_len, 11u, view->flags);
    put32(out, out_len, 12u, view->uptime_ms);
    put32(out, out_len, 16u, view->presses);
    put32(out, out_len, 20u, view->scan_seq);
    put32(out, out_len, 24u, view->adc_errors);
    put16(out, out_len, 28u, view->max_delta);
    put16(out, out_len, 30u, view->rest_delta);
    put8(out, out_len, 32u, view->last_key);
    put16(out, out_len, 33u, clamp_delta((int32_t)view->last_delta));
    put32(out, out_len, 35u, view->sets);
    put32(out, out_len, 39u, view->gets);
    return out_len;
}

static uint16_t fill_state(uint8_t *out, uint16_t out_len,
                           he36_keydiag_view_t const *view)
{
    put32(out, out_len, 3u, view->pressed);
    put32(out, out_len, 7u, view->pressed_hi);
    put32(out, out_len, 11u, view->ever);
    put32(out, out_len, 15u, view->ever_hi);
    put32(out, out_len, 19u, view->presses);
    put32(out, out_len, 23u, view->uptime_ms);
    put32(out, out_len, 27u, view->scan_seq);
    put32(out, out_len, 31u, view->adc_errors);
    put16(out, out_len, 35u, view->max_delta);
    put16(out, out_len, 37u, view->rest_delta);
    put8(out, out_len, 39u, view->last_key);
    put16(out, out_len, 40u, clamp_delta((int32_t)view->last_delta));
    put8(out, out_len, 42u, view->flags);
    return out_len;
}

static uint16_t fill_keys(uint8_t *out, uint16_t out_len, uint8_t page,
                          he36_keydiag_view_t const *view)
{
    uint8_t count = key_count(view);
    uint16_t first = (uint16_t)page * HE36_KEYDIAG_KEYS_PER_PAGE;
    uint16_t off = HE36_KEYDIAG_HDR_LEN;

    if (first >= count) {
        out[2] = (uint8_t)HE36_KEYDIAG_ERR_PAGE;
        return HE36_KEYDIAG_HDR_LEN;
    }

    for (uint16_t i = 0u; i < HE36_KEYDIAG_KEYS_PER_PAGE; i++) {
        uint16_t key = (uint16_t)(first + i);

        if (key >= count) {
            break;
        }
        put16(out, out_len, off, view->raw != NULL ? view->raw[key] : 0u);
        put16(out, out_len, (uint16_t)(off + 2u),
              view->filtered != NULL ? view->filtered[key] : 0u);
        put16(out, out_len, (uint16_t)(off + 4u), (uint16_t)key_delta(view, (uint8_t)key));
        off = (uint16_t)(off + HE36_KEYDIAG_KEY_RECORD);
    }
    return out_len;
}

/* PEAK and HID share one shape: 30 little-endian words from one table. */
static uint16_t fill_words(uint8_t *out, uint16_t out_len, uint8_t page,
                           he36_keydiag_view_t const *view,
                           uint16_t const *table)
{
    uint8_t count = key_count(view);
    uint16_t first = (uint16_t)page * HE36_KEYDIAG_WORDS_PER_PAGE;
    uint16_t off = HE36_KEYDIAG_HDR_LEN;

    if (first >= count) {
        out[2] = (uint8_t)HE36_KEYDIAG_ERR_PAGE;
        return HE36_KEYDIAG_HDR_LEN;
    }

    for (uint16_t i = 0u; i < HE36_KEYDIAG_WORDS_PER_PAGE; i++) {
        uint16_t key = (uint16_t)(first + i);
        uint16_t value;

        if (key >= count) {
            break;
        }
        value = (table != NULL) ? table[key] : 0u;
        put16(out, out_len, off, value);
        off = (uint16_t)(off + 2u);
    }
    return out_len;
}

uint16_t he36_keydiag_build(uint8_t const *request, uint16_t request_len,
                            uint8_t *out, uint16_t out_len,
                            he36_keydiag_view_t const *view)
{
    uint8_t command = 0u;
    uint8_t page = 0u;

    if (out == NULL || out_len == 0u) {
        return 0u;
    }
    if (out_len > (uint16_t)HE36_KEYDIAG_REPORT_LEN) {
        out_len = (uint16_t)HE36_KEYDIAG_REPORT_LEN;
    }
    memset(out, 0, out_len);

    if (request != NULL && request_len > 0u) {
        command = request[0];
    }
    if (request != NULL && request_len > 1u) {
        page = request[1];
    }
    if (out_len > 0u) {
        out[0] = command;
    }
    if (out_len > 1u) {
        out[1] = page;
    }
    if (out_len <= HE36_KEYDIAG_HDR_LEN) {
        return out_len;
    }

    out[2] = (uint8_t)HE36_KEYDIAG_OK;
    if (view == NULL) {
        out[2] = (uint8_t)HE36_KEYDIAG_ERR_NO_DATA;
        return HE36_KEYDIAG_HDR_LEN;
    }

    switch (command) {
    case HE36_KEYDIAG_CMD_ID:
        return fill_id(out, out_len, view);
    case HE36_KEYDIAG_CMD_KEYS:
        return fill_keys(out, out_len, page, view);
    case HE36_KEYDIAG_CMD_PEAK:
        return fill_words(out, out_len, page, view, view->peak);
    case HE36_KEYDIAG_CMD_HID:
        return fill_words(out, out_len, page, view, view->hid);
    case HE36_KEYDIAG_CMD_STATE:
        return fill_state(out, out_len, view);
    default:
        out[2] = (uint8_t)HE36_KEYDIAG_ERR_COMMAND;
        return HE36_KEYDIAG_HDR_LEN;
    }
}
