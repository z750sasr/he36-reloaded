/*
 * Host tests for the vendor diagnostic report layout (src/app/he36_keydiag.c).
 *
 * The layout is a contract with a host program that has no access to this
 * source, so every field offset is asserted here rather than assumed: a
 * shifted field would make keycheck.py print plausible nonsense.
 */
#include "test_framework.h"

#include <string.h>

#include "he36_keydiag.h"

#define KEYS (uint16_t)HE36_KEYDIAG_MAX_KEYS

static uint16_t s_raw[HE36_KEYDIAG_MAX_KEYS];
static uint16_t s_filtered[HE36_KEYDIAG_MAX_KEYS];
static uint16_t s_baseline[HE36_KEYDIAG_MAX_KEYS];
static uint16_t s_peak[HE36_KEYDIAG_MAX_KEYS];
static uint16_t s_hid[HE36_KEYDIAG_MAX_KEYS];
static he36_keydiag_view_t s_view;
static uint8_t s_out[96];

static uint16_t rd16(uint16_t off)
{
    return (uint16_t)((uint16_t)s_out[off] | (uint16_t)((uint16_t)s_out[off + 1u] << 8));
}

static uint32_t rd32(uint16_t off)
{
    return (uint32_t)s_out[off] | ((uint32_t)s_out[off + 1u] << 8)
         | ((uint32_t)s_out[off + 2u] << 16) | ((uint32_t)s_out[off + 3u] << 24);
}

static void fill_view(void)
{
    for (uint16_t i = 0u; i < KEYS; i++) {
        s_raw[i] = (uint16_t)(2000u + i);
        s_filtered[i] = (uint16_t)(2000u + i);
        s_baseline[i] = (uint16_t)(2000u + i);
        s_peak[i] = (uint16_t)(i * 7u);
        s_hid[i] = (uint16_t)(0x04u + i);
    }
    s_hid[26] = 0xFFFFu;
    s_filtered[0] = 1950u;  /* delta -50: the magnet pulls the value down */
    s_filtered[1] = 2101u;  /* delta +100: and this one up */

    memset(&s_view, 0, sizeof(s_view));
    s_view.raw = s_raw;
    s_view.filtered = s_filtered;
    s_view.baseline = s_baseline;
    s_view.peak = s_peak;
    s_view.hid = s_hid;
    s_view.pressed = 0x00000005u;
    s_view.pressed_hi = 0x00000003u;
    s_view.ever = 0x0000000Fu;
    s_view.ever_hi = 0x00000001u;
    s_view.presses = 1234u;
    s_view.uptime_ms = 0x11223344u;
    s_view.scan_seq = 777u;
    s_view.adc_errors = 2u;
    s_view.sets = 9u;
    s_view.gets = 10u;
    s_view.max_delta = 500u;
    s_view.rest_delta = 40u;
    s_view.key_count = (uint8_t)HE36_KEYDIAG_MAX_KEYS;
    s_view.bank_count = 3u;
    s_view.last_key = 7u;
    s_view.last_delta = -321;
    s_view.flags = HE36_KEYDIAG_FLAG_SENSOR | HE36_KEYDIAG_FLAG_MOUNTED;
}

static uint16_t ask(uint8_t command, uint8_t page, uint16_t out_len)
{
    uint8_t request[2];

    request[0] = command;
    request[1] = page;
    memset(s_out, 0xAA, sizeof(s_out));
    return he36_keydiag_build(request, 2u, s_out, out_len, &s_view);
}

static void test_identity(void)
{
    fill_view();
    HE36_CHECK_EQ(ask(HE36_KEYDIAG_CMD_ID, 0u, (uint16_t)HE36_KEYDIAG_REPORT_LEN),
                  HE36_KEYDIAG_REPORT_LEN);
    HE36_CHECK_EQ(s_out[0], HE36_KEYDIAG_CMD_ID);
    HE36_CHECK_EQ(s_out[1], 0u);
    HE36_CHECK_EQ(s_out[2], HE36_KEYDIAG_OK);
    HE36_CHECK_EQ(rd32(3u), HE36_KEYDIAG_MAGIC);
    HE36_CHECK_EQ(rd16(7u), HE36_KEYDIAG_VERSION);
    HE36_CHECK_EQ(s_out[9], 36u);
    HE36_CHECK_EQ(s_out[10], 3u);
    HE36_CHECK_EQ(s_out[11], HE36_KEYDIAG_FLAG_SENSOR | HE36_KEYDIAG_FLAG_MOUNTED);
    HE36_CHECK_EQ(rd32(12u), 0x11223344u);
    HE36_CHECK_EQ(rd32(16u), 1234u);
    HE36_CHECK_EQ(rd32(20u), 777u);
    HE36_CHECK_EQ(rd32(24u), 2u);
    HE36_CHECK_EQ(rd16(28u), 500u);
    HE36_CHECK_EQ(rd16(30u), 40u);
    HE36_CHECK_EQ(s_out[32], 7u);
    HE36_CHECK_EQ((int16_t)rd16(33u), -321);
    HE36_CHECK_EQ(rd32(35u), 9u);
    HE36_CHECK_EQ(rd32(39u), 10u);

    /* A null request is read as command 0 / page 0, not as an error. */
    memset(s_out, 0xAA, sizeof(s_out));
    HE36_CHECK_EQ(he36_keydiag_build(NULL, 0u, s_out, (uint16_t)HE36_KEYDIAG_REPORT_LEN,
                                     &s_view), HE36_KEYDIAG_REPORT_LEN);
    HE36_CHECK_EQ(s_out[2], HE36_KEYDIAG_OK);
    HE36_CHECK_EQ(rd32(3u), HE36_KEYDIAG_MAGIC);

    /* A one-byte request has a page, so it must not read past the buffer. */
    HE36_CHECK_EQ(he36_keydiag_build((uint8_t const *)"\x01", 1u, s_out,
                                     (uint16_t)HE36_KEYDIAG_REPORT_LEN, &s_view),
                  HE36_KEYDIAG_REPORT_LEN);
    HE36_CHECK_EQ(s_out[0], HE36_KEYDIAG_CMD_KEYS);
    HE36_CHECK_EQ(s_out[1], 0u);
    HE36_CHECK_EQ(s_out[2], HE36_KEYDIAG_OK);
}

static void test_keys(void)
{
    uint16_t const rec0 = HE36_KEYDIAG_HDR_LEN;
    uint16_t const rec1 = (uint16_t)(rec0 + HE36_KEYDIAG_KEY_RECORD);

    fill_view();
    HE36_CHECK_EQ(ask(HE36_KEYDIAG_CMD_KEYS, 0u, (uint16_t)HE36_KEYDIAG_REPORT_LEN),
                  HE36_KEYDIAG_REPORT_LEN);
    HE36_CHECK_EQ(s_out[0], HE36_KEYDIAG_CMD_KEYS);
    HE36_CHECK_EQ(s_out[2], HE36_KEYDIAG_OK);
    /* Ten whole records fill the payload exactly: 3 + 10 * 6 = 63. */
    HE36_CHECK_EQ(HE36_KEYDIAG_HDR_LEN + 10u * HE36_KEYDIAG_KEY_RECORD,
                  HE36_KEYDIAG_REPORT_LEN);
    HE36_CHECK_EQ(rd16(rec0), 2000u);
    HE36_CHECK_EQ(rd16((uint16_t)(rec0 + 2u)), 1950u);
    HE36_CHECK_EQ((int16_t)rd16((uint16_t)(rec0 + 4u)), -50);
    HE36_CHECK_EQ(rd16(rec1), 2001u);
    HE36_CHECK_EQ((int16_t)rd16((uint16_t)(rec1 + 4u)), 100);

    /* Last page: six real records, then zero fill rather than stale bytes. */
    HE36_CHECK_EQ(ask(HE36_KEYDIAG_CMD_KEYS, 3u, (uint16_t)HE36_KEYDIAG_REPORT_LEN),
                  HE36_KEYDIAG_REPORT_LEN);
    HE36_CHECK_EQ(s_out[2], HE36_KEYDIAG_OK);
    HE36_CHECK_EQ(rd16((uint16_t)(HE36_KEYDIAG_HDR_LEN + 5u * HE36_KEYDIAG_KEY_RECORD)),
                  2035u);
    for (uint16_t off = (uint16_t)(HE36_KEYDIAG_HDR_LEN + 6u * HE36_KEYDIAG_KEY_RECORD);
         off < (uint16_t)HE36_KEYDIAG_REPORT_LEN; off++) {
        HE36_CHECK_EQ(s_out[off], 0u);
    }

    /* A page past the last key is refused, not answered with zeros. */
    HE36_CHECK_EQ(ask(HE36_KEYDIAG_CMD_KEYS, 4u, (uint16_t)HE36_KEYDIAG_REPORT_LEN),
                  HE36_KEYDIAG_HDR_LEN);
    HE36_CHECK_EQ(s_out[2], HE36_KEYDIAG_ERR_PAGE);

    /* A smaller view packs fewer keys and refuses the second page. */
    s_view.key_count = 5u;
    HE36_CHECK_EQ(ask(HE36_KEYDIAG_CMD_KEYS, 0u, (uint16_t)HE36_KEYDIAG_REPORT_LEN),
                  HE36_KEYDIAG_REPORT_LEN);
    HE36_CHECK_EQ(rd16((uint16_t)(HE36_KEYDIAG_HDR_LEN + 4u * HE36_KEYDIAG_KEY_RECORD)),
                  2004u);
    for (uint16_t off = (uint16_t)(HE36_KEYDIAG_HDR_LEN + 5u * HE36_KEYDIAG_KEY_RECORD);
         off < (uint16_t)HE36_KEYDIAG_REPORT_LEN; off++) {
        HE36_CHECK_EQ(s_out[off], 0u);
    }
    HE36_CHECK_EQ(ask(HE36_KEYDIAG_CMD_KEYS, 1u, (uint16_t)HE36_KEYDIAG_REPORT_LEN),
                  HE36_KEYDIAG_HDR_LEN);
    HE36_CHECK_EQ(s_out[2], HE36_KEYDIAG_ERR_PAGE);
}

static void test_peak_and_hid(void)
{
    fill_view();
    HE36_CHECK_EQ(ask(HE36_KEYDIAG_CMD_PEAK, 0u, (uint16_t)HE36_KEYDIAG_REPORT_LEN),
                  HE36_KEYDIAG_REPORT_LEN);
    HE36_CHECK_EQ(s_out[2], HE36_KEYDIAG_OK);
    HE36_CHECK_EQ(rd16(HE36_KEYDIAG_HDR_LEN), 0u);
    HE36_CHECK_EQ(rd16((uint16_t)(HE36_KEYDIAG_HDR_LEN + 2u * 29u)), 203u);

    HE36_CHECK_EQ(ask(HE36_KEYDIAG_CMD_PEAK, 1u, (uint16_t)HE36_KEYDIAG_REPORT_LEN),
                  HE36_KEYDIAG_REPORT_LEN);
    HE36_CHECK_EQ(rd16(HE36_KEYDIAG_HDR_LEN), 210u);
    HE36_CHECK_EQ(rd16((uint16_t)(HE36_KEYDIAG_HDR_LEN + 2u * 5u)), 245u);
    for (uint16_t off = (uint16_t)(HE36_KEYDIAG_HDR_LEN + 2u * 6u);
         off < (uint16_t)HE36_KEYDIAG_REPORT_LEN; off++) {
        HE36_CHECK_EQ(s_out[off], 0u);
    }
    HE36_CHECK_EQ(ask(HE36_KEYDIAG_CMD_PEAK, 2u, (uint16_t)HE36_KEYDIAG_REPORT_LEN),
                  HE36_KEYDIAG_HDR_LEN);
    HE36_CHECK_EQ(s_out[2], HE36_KEYDIAG_ERR_PAGE);

    HE36_CHECK_EQ(ask(HE36_KEYDIAG_CMD_HID, 0u, (uint16_t)HE36_KEYDIAG_REPORT_LEN),
                  HE36_KEYDIAG_REPORT_LEN);
    HE36_CHECK_EQ(rd16(HE36_KEYDIAG_HDR_LEN), 0x04u);
    HE36_CHECK_EQ(rd16((uint16_t)(HE36_KEYDIAG_HDR_LEN + 2u * 26u)), 0xFFFFu);
    HE36_CHECK_EQ(ask(HE36_KEYDIAG_CMD_HID, 1u, (uint16_t)HE36_KEYDIAG_REPORT_LEN),
                  HE36_KEYDIAG_REPORT_LEN);
    HE36_CHECK_EQ(rd16(HE36_KEYDIAG_HDR_LEN), 0x04u + 30u);
    HE36_CHECK_EQ(rd16((uint16_t)(HE36_KEYDIAG_HDR_LEN + 2u * 5u)), 0x04u + 35u);
}

static void test_state(void)
{
    fill_view();
    HE36_CHECK_EQ(ask(HE36_KEYDIAG_CMD_STATE, 0u, (uint16_t)HE36_KEYDIAG_REPORT_LEN),
                  HE36_KEYDIAG_REPORT_LEN);
    HE36_CHECK_EQ(s_out[2], HE36_KEYDIAG_OK);
    HE36_CHECK_EQ(rd32(3u), 0x00000005u);
    HE36_CHECK_EQ(rd32(7u), 0x00000003u);
    HE36_CHECK_EQ(rd32(11u), 0x0000000Fu);
    HE36_CHECK_EQ(rd32(15u), 0x00000001u);
    HE36_CHECK_EQ(rd32(19u), 1234u);
    HE36_CHECK_EQ(rd32(23u), 0x11223344u);
    HE36_CHECK_EQ(rd32(27u), 777u);
    HE36_CHECK_EQ(rd32(31u), 2u);
    HE36_CHECK_EQ(rd16(35u), 500u);
    HE36_CHECK_EQ(rd16(37u), 40u);
    HE36_CHECK_EQ(s_out[39], 7u);
    HE36_CHECK_EQ((int16_t)rd16(40u), -321);
    HE36_CHECK_EQ(s_out[42], s_view.flags);
}

static void test_clamp_and_bounds(void)
{
    fill_view();
    /* A key that moved further than an int16 can hold is clamped, not wrapped. */
    s_filtered[2] = 0u;
    s_baseline[2] = 40000u;
    s_filtered[3] = 65000u;
    s_baseline[3] = 0u;
    HE36_CHECK_EQ(ask(HE36_KEYDIAG_CMD_KEYS, 0u, (uint16_t)HE36_KEYDIAG_REPORT_LEN),
                  HE36_KEYDIAG_REPORT_LEN);
    HE36_CHECK_EQ((int16_t)rd16((uint16_t)(HE36_KEYDIAG_HDR_LEN + 2u * 6u + 4u)), -32768);
    HE36_CHECK_EQ((int16_t)rd16((uint16_t)(HE36_KEYDIAG_HDR_LEN + 3u * 6u + 4u)), 32767);

    /* A short output buffer is never overrun: bytes past it must be untouched. */
    fill_view();
    while (s_view.gets > 0u) {
        s_view.gets--;
    }
    HE36_CHECK_EQ(ask(HE36_KEYDIAG_CMD_ID, 0u, 10u), 10u);
    for (uint16_t off = 10u; off < sizeof(s_out); off++) {
        HE36_CHECK_EQ(s_out[off], 0xAA);
    }
    HE36_CHECK_EQ(rd32(3u), HE36_KEYDIAG_MAGIC);

    /* A zero-length buffer is refused without touching it. */
    memset(s_out, 0xAA, sizeof(s_out));
    HE36_CHECK_EQ(he36_keydiag_build(NULL, 0u, s_out, 0u, &s_view), 0u);
    HE36_CHECK_EQ(s_out[0], 0xAA);

    /* A buffer longer than the report is clamped to the report length. */
    HE36_CHECK_EQ(ask(HE36_KEYDIAG_CMD_ID, 0u, (uint16_t)sizeof(s_out)),
                  HE36_KEYDIAG_REPORT_LEN);
    for (uint16_t off = (uint16_t)HE36_KEYDIAG_REPORT_LEN; off < sizeof(s_out); off++) {
        HE36_CHECK_EQ(s_out[off], 0xAA);
    }

    /* Unknown commands and a missing view are reported, not faked. */
    HE36_CHECK_EQ(ask(0x7Fu, 2u, (uint16_t)HE36_KEYDIAG_REPORT_LEN),
                  HE36_KEYDIAG_HDR_LEN);
    HE36_CHECK_EQ(s_out[0], 0x7Fu);
    HE36_CHECK_EQ(s_out[1], 2u);
    HE36_CHECK_EQ(s_out[2], HE36_KEYDIAG_ERR_COMMAND);

    memset(s_out, 0xAA, sizeof(s_out));
    HE36_CHECK_EQ(he36_keydiag_build(NULL, 0u, s_out, (uint16_t)HE36_KEYDIAG_REPORT_LEN,
                                     NULL), HE36_KEYDIAG_HDR_LEN);
    HE36_CHECK_EQ(s_out[2], HE36_KEYDIAG_ERR_NO_DATA);
}

void test_keydiag(void)
{
    test_identity();
    test_keys();
    test_peak_and_hid();
    test_state();
    test_clamp_and_bounds();
}
