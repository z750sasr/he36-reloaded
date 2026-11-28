/*
 * HE36 Reloaded - vendor diagnostic report transport (see he36_hid_vendor.h).
 *
 * One stored request, no queue: a request is a question about the current
 * state, and a question answered from a second-old buffer is worse than one
 * asked again. The counters exist because "the host says the device stopped
 * answering" has two very different causes - the host never sent a request, or
 * the device received it and produced nothing - and the identity page tells
 * them apart without a debug probe.
 */
#include "he36_hid_vendor.h"

#include <string.h>

static uint8_t  s_request[HE36_VDIAG_REPORT_LEN];
static uint16_t s_request_len;
static he36_vdiag_fill_fn s_fill;
static uint32_t s_sets;
static uint32_t s_gets;

void he36_vdiag_set_provider(he36_vdiag_fill_fn fill)
{
    s_fill = fill;
}

void he36_vdiag_set_request(uint8_t const *data, uint16_t len)
{
    if (data == NULL || len == 0u) {
        return;
    }
    if (len > (uint16_t)HE36_VDIAG_REPORT_LEN) {
        len = (uint16_t)HE36_VDIAG_REPORT_LEN;
    }
    memcpy(s_request, data, len);
    s_request_len = len;
    s_sets++;
}

uint16_t he36_vdiag_get_response(uint8_t *out, uint16_t reqlen)
{
    if (out == NULL || reqlen == 0u) {
        return 0u;
    }
    if (reqlen > (uint16_t)HE36_VDIAG_REPORT_LEN) {
        reqlen = (uint16_t)HE36_VDIAG_REPORT_LEN;
    }
    memset(out, 0, reqlen);
    s_gets++;
    if (s_fill != NULL) {
        s_fill(s_request, s_request_len, out, reqlen);
    }
    return reqlen;
}

uint32_t he36_vdiag_sets(void)
{
    return s_sets;
}

uint32_t he36_vdiag_gets(void)
{
    return s_gets;
}
