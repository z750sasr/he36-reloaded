#include "he36_usb_perf.h"
#include "he36_platform.h"
#include <string.h>

typedef struct {
    uint32_t count, total, maximum;
    uint32_t histogram[4];
} timing_t;

enum {
    EDGE_TO_COMMIT, COMMIT_TO_ARM, ARM_TO_OBSERVATION, OBSERVATION_TO_CALLBACK,
    CALLBACK_TO_ARM_PENDING, OBSERVATION_TO_ARM_PENDING, TIMING_COUNT
};

static timing_t timing[TIMING_COUNT];
static uint32_t committed_at[HE36_USB_PERF_QUEUE_SLOTS];
static uint32_t edge_at, submitted_at, submitted_sequence, successor_at;
static uint32_t successor_observed_at;
static uint32_t press_edges, release_edges, unpaired_completions;
static uint8_t edge_key;
static bool edge_pressed, edge_valid, edge_matched, successor_pending, successor_observed;

static void record(unsigned phase, uint32_t elapsed)
{
    timing_t *stat = &timing[phase];
    ++stat->count;
    stat->total += elapsed;
    if (elapsed > stat->maximum)
        stat->maximum = elapsed;
    const uint32_t microframe = he36_tick_hz() / 8000u;
    const unsigned bucket = elapsed < microframe / 5u ? 0u :
                            elapsed < microframe ? 1u :
                            elapsed < microframe * 2u ? 2u : 3u;
    ++stat->histogram[bucket];
}

void he36_usb_perf_physical_edge(uint8_t key, bool pressed)
{
    edge_at = he36_usb_perf_tick();
    edge_key = key;
    edge_pressed = pressed;
    edge_valid = true;
    edge_matched = false;
    if (pressed)
        ++press_edges;
    else
        ++release_edges;
}

void he36_usb_perf_layout_edge(uint8_t key, bool pressed)
{
    edge_matched |= edge_valid && edge_key == key && edge_pressed == pressed;
}

void he36_usb_perf_layout_done(void)
{
    edge_valid = false;
    edge_matched = false;
}

void he36_usb_perf_commit(unsigned slot)
{
    const uint32_t now = he36_usb_perf_tick();
    committed_at[slot] = now;
    if (edge_matched) {
        record(EDGE_TO_COMMIT, now - edge_at);
        he36_usb_perf_layout_done();
    }
}

void he36_usb_perf_armed(uint32_t at, uint32_t observation_sequence, int slot)
{
    if (slot >= 0)
        record(COMMIT_TO_ARM, at - committed_at[slot]);
    if (successor_pending) {
        record(CALLBACK_TO_ARM_PENDING, at - successor_at);
        if (successor_observed)
            record(OBSERVATION_TO_ARM_PENDING, at - successor_observed_at);
        successor_pending = false;
    }
    submitted_at = at;
    submitted_sequence = observation_sequence;
}

void he36_usb_perf_completed(uint32_t callback_at, bool queued_successor)
{
    const uint32_t sequence = he36_usb_perf_in_sequence;
    const uint32_t observed = he36_usb_perf_in_observed_at;
    const uint32_t to_observed = observed - submitted_at;
    const uint32_t to_callback = callback_at - submitted_at;
    /* Only pair a single keyboard IN observed after this submission and
     * before callback entry. A new observation while reading also breaks the pair. */
    successor_observed = sequence - submitted_sequence == 1u &&
        sequence == he36_usb_perf_in_sequence && to_observed <= to_callback &&
        to_callback <= he36_tick_hz();
    if (successor_observed) {
        record(ARM_TO_OBSERVATION, to_observed);
        record(OBSERVATION_TO_CALLBACK, callback_at - observed);
    } else {
        ++unpaired_completions;
    }
    successor_at = callback_at;
    successor_observed_at = observed;
    successor_pending = queued_successor;
}

void he36_usb_perf_barrier(void)
{
    successor_pending = false;
    he36_usb_perf_layout_done();
}

void he36_usb_perf_page(uint8_t page, uint32_t words[14])
{
    _Static_assert(sizeof(timing_t) == 7u * sizeof(uint32_t), "timing wire format");
    if (page == 3u) {
        he36_usbhs_perf_status(words);
    } else if (page < 7u) {
        memcpy(words, &timing[(page - 4u) * 2u], 2u * sizeof(timing_t));
    } else {
        words[0] = press_edges;
        words[1] = release_edges;
        words[2] = unpaired_completions;
    }
}
