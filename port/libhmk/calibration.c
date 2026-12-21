#include "he36_calibration.h"

#include <string.h>
#include "common.h"
#include "distance.h"
#include "hardware/analog_api.h"
#ifndef HE36_CAL_TEST
#include "eeconfig.h"
#include "layout.h"
#endif
#include "he36_calibration_journal.h"

enum {
    OBSERVE_MS = 2, REST_MS = 300, GUIDE_REST_MS = 200, FULL_MS = 6,
    RETURN_MS = 12, SAMPLE_GAP_MS = 20, GUIDE_TIMEOUT_MS = 180000,
    MAX_DRIFT = 48, DRIFT_COUNTS_PER_SECOND = 2,
    SAVE_IDLE_MS = 10000, EXPLICIT_IDLE_MS = 250, AUTO_SAVE_MS = 600000,
};

typedef struct {
    uint32_t sampled_at, seen_at, rest_at, high_at, released_at;
    uint32_t gain;
    uint16_t raw, logical, filtered, anchor, low, high, noise;
    uint16_t ceiling, peak, agreement, startup_ceiling;
    int16_t drift_credit;
    uint8_t cycles, clipped, progress;
    /* Local state only. Saved records and USB fields retain their wire layout. */
    bool seen : 1, armed : 1, resting : 1, at_peak : 1;
    bool returning : 1, clipped_fault : 1, wait_motion : 1;
} cal_runtime_t;
_Static_assert(HE36_CAL_INVALID <= UINT8_MAX, "progress must fit in one byte");
_Static_assert(sizeof(cal_runtime_t) == 52u, "unexpected per-key calibration RAM");

static cal_runtime_t runtime[HE36_CAL_KEYS];
static he36_cal_snapshot_t live, saved, guide, saving;
static uint32_t now, previous_generation, discontinuities, guide_started;
static uint32_t idle_since, last_save, last_idle_check;
static uint16_t defaults_rest, defaults_span;
static unsigned selection;
static bool have_generation, guided, timed_out, have_saved, stale_saved;
static bool idle, save_requested, saving_active;
static uint32_t save_id;
_Static_assert(HE36_CAL_KEYS == NUM_KEYS && HE36_CAL_ADC_MAX == ADC_MAX_VALUE,
               "calibration follows physical ADC geometry");
_Static_assert(HE36_CAL_MIN_SPAN > 0 && HE36_CAL_MIN_SPAN <= 1150u &&
               HE36_CAL_MAX_SPAN >= 1150u && HE36_CAL_MAX_SPAN <= HE36_CAL_ADC_MAX,
               "the safe provisional span must fit inside the qualification envelope");
_Static_assert(DISTANCE_LUT_SIZE == 1024u, "normalization follows the compatibility LUT");

static unsigned difference(uint16_t a, uint16_t b)
{
    return a > b ? a - b : b - a;
}

bool he36_cal_valid(he36_cal_record_t record)
{
    return record.rest < record.bottom && record.bottom <= HE36_CAL_ADC_MAX &&
           (unsigned)(record.bottom - record.rest) >= HE36_CAL_MIN_SPAN &&
           (unsigned)(record.bottom - record.rest) <= HE36_CAL_MAX_SPAN &&
           (record.flags & ~HE36_CAL_FLAGS) == 0 &&
           (!(record.flags & HE36_CAL_BOTTOM) || (record.flags & HE36_CAL_REST));
}

uint32_t he36_cal_gain(uint16_t span)
{
    return span >= HE36_CAL_MIN_SPAN ? (1023u << 20) / span : 0u;
}

uint16_t he36_cal_normalize(uint16_t adc, he36_cal_record_t record, uint32_t gain)
{
    if (!gain || record.bottom <= record.rest || adc <= record.rest)
        return 0;
    if (adc >= record.bottom)
        return 1023;
    const uint32_t delta = adc - record.rest;
    const uint32_t span = record.bottom - record.rest;
    uint32_t value = (delta * gain) >> 20;
    /* Flooring the reciprocal can be one count low. Correct exactly. */
    value += (value + 1u) * span <= delta * 1023u;
    return (uint16_t)value;
}

static void install(unsigned key, he36_cal_record_t record)
{
    live.keys[key] = record;
    runtime[key].gain = he36_cal_gain(record.bottom - record.rest);
}

static he36_cal_record_t provisional(uint16_t span, uint16_t flags)
{
    const uint16_t rest = M_MIN(defaults_rest, HE36_CAL_ADC_MAX - HE36_CAL_MIN_SPAN);
    return (he36_cal_record_t){
        rest, (uint16_t)(rest + M_MIN(span, HE36_CAL_ADC_MAX - rest)),
        (uint16_t)(HE36_CAL_PROVISIONAL | flags),
    };
}

void he36_cal_init(uint16_t factory_rest, uint16_t factory_span,
                   const uint16_t legacy[HE36_CAL_KEYS], uint32_t mapping,
                   uint32_t tuning, uint32_t started)
{
    memset(runtime, 0, sizeof(runtime));
    memset(&saved, 0, sizeof(saved));
    now = last_save = last_idle_check = started;
    have_generation = guided = timed_out = idle = save_requested = saving_active = false;
    discontinuities = save_id = 0;
    defaults_rest = factory_rest <= HE36_CAL_ADC_MAX - HE36_CAL_MIN_SPAN ? factory_rest : 1400u;
    defaults_span = factory_span >= HE36_CAL_MIN_SPAN && factory_span <= HE36_CAL_MAX_SPAN &&
                    factory_span <= HE36_CAL_ADC_MAX - defaults_rest
        ? factory_span : 1150u;
    have_saved = he36_cal_journal_load(&saved, mapping, tuning);
    stale_saved = !have_saved && he36_cal_journal_has_record();
    live.automatic = have_saved ? saved.automatic : true;
    for (unsigned key = 0; key < HE36_CAL_KEYS; ++key) {
        const uint16_t value = legacy[key];
        const uint16_t span = value & HE36_CAL_ADC_MAX;
        const bool legacy_valid = (value & 0x7000u) == 0 && span >= HE36_CAL_MIN_SPAN &&
                                  span <= HE36_CAL_MAX_SPAN &&
                                  span <= HE36_CAL_ADC_MAX - defaults_rest;
        const uint16_t manual = legacy_valid && (value & 0x8000u) ? HE36_CAL_MANUAL : 0;
        he36_cal_record_t record = have_saved ? saved.keys[key]
            : provisional(legacy_valid ? span : defaults_span, manual);
        if (stale_saved)
            record.flags |= HE36_CAL_WARN;
        install(key, record);
        runtime[key].anchor = record.rest;
        runtime[key].noise = 2;
    }
}

bool he36_cal_bank(uint32_t generation)
{
    if (have_generation) {
        const uint32_t delta = generation - previous_generation;
        if (delta == 0 || delta >= 0x80000000u)
            return false;
        if (delta != 1)
            ++discontinuities;
    }
    previous_generation = generation;
    have_generation = true;
    return true;
}

static void clear_observation(cal_runtime_t *r)
{
    r->resting = r->at_peak = r->returning = false;
    r->peak = r->ceiling = 0;
}

void he36_cal_pause_observations(void)
{
    have_generation = idle = false;
    for (unsigned key = 0; key < HE36_CAL_KEYS; ++key) {
        runtime[key].seen = false;
        runtime[key].cycles = 0;
        runtime[key].agreement = 0;
        clear_observation(&runtime[key]);
    }
}

void he36_cal_discontinue(void)
{
    he36_cal_pause_observations();
    for (unsigned key = 0; key < HE36_CAL_KEYS; ++key)
        runtime[key].armed = false;
}

he36_cal_record_t he36_cal_record(unsigned key)
{
    return key < HE36_CAL_KEYS ? live.keys[key] : (he36_cal_record_t){0};
}

uint8_t he36_cal_distance(unsigned key, uint16_t filtered)
{
    if (key >= HE36_CAL_KEYS)
        return 0;
    return distance_lut[he36_cal_normalize(filtered, live.keys[key], runtime[key].gain)];
}

static bool stable_rest(cal_runtime_t *r, uint16_t value, uint32_t duration)
{
    if (!r->resting) {
        r->resting = true;
        r->rest_at = now;
        r->low = r->high = value;
    }
    r->low = M_MIN(r->low, value);
    r->high = M_MAX(r->high, value);
    const unsigned width = r->high - r->low;
    if (width > M_MIN(24u, M_MAX(8u, 3u * r->noise))) {
        r->noise = (uint16_t)M_MIN(24u, (3u * r->noise + width + 2u) / 4u);
        r->low = r->high = value;
        r->rest_at = now;
        return false;
    }
    return now - r->rest_at >= duration;
}

static unsigned tolerance(const cal_runtime_t *r)
{
    return M_MAX(12u, 2u * r->noise);
}

static bool translate(unsigned key, int32_t rest)
{
    he36_cal_record_t record = live.keys[key];
    const int32_t span = record.bottom - record.rest;
    if (rest < 0 || rest + span > (int32_t)HE36_CAL_ADC_MAX)
        return false;
    record.rest = (uint16_t)rest;
    record.bottom = (uint16_t)(rest + span);
    install(key, record);
    return true;
}

static bool input_ready(cal_runtime_t *r, he36_cal_record_t record)
{
    if (!r->armed || guided)
        return false;
    if (r->wait_motion &&
        (r->filtered <= record.rest || r->filtered > r->startup_ceiling)) {
        r->wait_motion = false;
    }
    return !r->wait_motion;
}

static void learn_rest(unsigned key, bool active)
{
    cal_runtime_t *r = &runtime[key];
    const he36_cal_record_t record = live.keys[key];
    const unsigned tolerance_counts = tolerance(r);
    const bool provisional_rest = !(record.flags & HE36_CAL_REST);
    const int change = (int)r->logical - record.rest;
    const bool plausible = provisional_rest ? change >= -320 && change <= 24
        : difference(r->logical, record.rest) <= M_MAX(24u, tolerance_counts);
    if (!plausible || active || r->logical <= 1u || r->logical >= HE36_CAL_ADC_MAX - 1u) {
        r->resting = false;
        r->drift_credit = 0;
        if ((!r->armed && !plausible) ||
            change < -(int)M_MAX(24u, tolerance_counts)) {
            live.keys[key].flags |= HE36_CAL_WARN;
        }
        return;
    }
    if (!stable_rest(r, r->logical, REST_MS))
        return;

    const uint32_t duration = now - r->rest_at;
    const uint16_t rest = (uint16_t)((r->low + r->high) / 2u);
    const uint16_t width = (uint16_t)(r->high - r->low);
    r->noise = (uint16_t)((3u * r->noise + width + 2u) / 4u);
    r->resting = false;
    if (r->noise > 8u)
        live.keys[key].flags |= HE36_CAL_WARN;
    if (!r->armed) {
        if (provisional_rest && live.automatic && translate(key, rest)) {
            live.keys[key].flags |= HE36_CAL_REST;
            r->anchor = rest;
        }
        /* A small offset inside the saved rest envelope can be above a very
         * sensitive actuation point. Wait for physical motion before allowing
         * that stationary reading to acquire any logical output. */
        r->armed = true;
        r->wait_motion = r->filtered > live.keys[key].rest;
        r->startup_ceiling = (uint16_t)M_MAX(r->filtered, r->high) +
            (uint16_t)M_MAX(4u, 2u * r->noise);
        r->clipped_fault = false;
        if (!stale_saved && r->noise <= 8u)
            live.keys[key].flags &= (uint16_t)~HE36_CAL_WARN;
        return;
    }
    if (!live.automatic || provisional_rest || (record.flags & HE36_CAL_MANUAL))
        return;
    if (difference(rest, r->anchor) > MAX_DRIFT) {
        live.keys[key].flags |= HE36_CAL_WARN;
        r->drift_credit = 0;
        return;
    }
    const int direction = (rest > record.rest + r->noise) -
                          (rest + r->noise < record.rest);
    if (!direction || r->drift_credit * direction < 0)
        r->drift_credit = 0;
    r->drift_credit += (int16_t)(direction * (int)M_MIN(duration, REST_MS) *
                                 DRIFT_COUNTS_PER_SECOND);
    if (r->drift_credit >= 1000 || r->drift_credit <= -1000) {
        if (translate(key, (int32_t)record.rest + direction))
            r->drift_credit -= (int16_t)(1000 * direction);
    }
}

static void learn_peak(cal_runtime_t *r, uint16_t adc, uint16_t minimum)
{
    if (adc < minimum) {
        r->at_peak = false;
        return;
    }
    if (!r->at_peak || difference(adc, r->ceiling) > tolerance(r)) {
        r->ceiling = adc;
        r->high_at = now;
        r->at_peak = true;
    } else if (now - r->high_at >= FULL_MS) {
        const uint16_t plateau = M_MIN(adc, r->ceiling);
        r->peak = M_MAX(r->peak, plateau);
    }
}

static bool released_cycle(cal_runtime_t *r, bool released)
{
    if (!released || !r->peak) {
        r->returning = false;
        return false;
    }
    if (!r->returning) {
        r->returning = true;
        r->released_at = now;
    }
    if (now - r->released_at < RETURN_MS)
        return false;
    if (r->cycles && difference(r->agreement, r->peak) <= tolerance(r)) {
        ++r->cycles;
        r->agreement = M_MIN(r->agreement, r->peak);
    } else {
        r->cycles = 1;
        r->agreement = r->peak;
    }
    r->peak = 0;
    r->returning = false;
    return r->cycles >= 3;
}

static void guided_observe(unsigned key, uint16_t adc)
{
    cal_runtime_t *r = &runtime[key];
    he36_cal_record_t *result = &guide.keys[key];
    if (r->progress == HE36_CAL_INVALID) {
        if (!stable_rest(r, adc, GUIDE_REST_MS))
            return;
        r->progress = HE36_CAL_WAIT_REST;
    }
    if (r->progress != HE36_CAL_WAIT_REST && adc + tolerance(r) < result->rest) {
        clear_observation(r);
        r->cycles = 0;
        r->agreement = 0;
        r->progress = HE36_CAL_WAIT_REST;
    }
    if (r->progress == HE36_CAL_WAIT_REST) {
        if (stable_rest(r, adc, GUIDE_REST_MS)) {
            const uint16_t rest = (uint16_t)((r->low + r->high) / 2u);
            if (rest <= HE36_CAL_ADC_MAX - HE36_CAL_MIN_SPAN) {
                result->rest = rest;
                r->progress = HE36_CAL_WAIT_PRESS;
                r->resting = false;
            }
        }
    } else if (r->progress == HE36_CAL_WAIT_PRESS || r->progress == HE36_CAL_CANDIDATE) {
        learn_peak(r, adc, result->rest + HE36_CAL_MIN_SPAN);
        if (r->peak)
            r->progress = HE36_CAL_CANDIDATE;
        if (released_cycle(r, difference(adc, result->rest) <= tolerance(r))) {
            result->bottom = r->agreement;
            result->flags = HE36_CAL_REST | HE36_CAL_BOTTOM;
            if (he36_cal_valid(*result)) {
                r->progress = HE36_CAL_COMPLETE;
            } else {
                r->cycles = 0;
                r->progress = HE36_CAL_INVALID;
            }
        }
    }
}

static bool sample_key(unsigned key, cal_runtime_t *r, uint16_t raw, uint16_t logical,
                       uint16_t filtered, bool active)
{
    const bool fresh_start = !r->seen || now - r->seen_at > SAMPLE_GAP_MS;
    r->seen = true;
    r->seen_at = now;
    r->raw = raw;
    r->logical = logical;
    r->filtered = filtered;
    if (!fresh_start && now - r->sampled_at < OBSERVE_MS)
        return input_ready(r, live.keys[key]);
    r->sampled_at = now;
    if (fresh_start) {
        clear_observation(r);
        r->cycles = 0;
        r->agreement = 0;
    }
    if (logical <= 1u || logical >= HE36_CAL_ADC_MAX - 1u) {
        clear_observation(r);
        if (r->clipped < 3)
            ++r->clipped;
        if (r->clipped == 3) {
            r->armed = false;
            r->clipped_fault = true;
            live.keys[key].flags |= HE36_CAL_WARN;
            if (guided && (selection == HE36_CAL_KEYS || selection == key)) {
                r->cycles = 0;
                r->agreement = 0;
                r->progress = HE36_CAL_INVALID;
            }
        }
        return input_ready(r, live.keys[key]);
    }
    r->clipped = 0;
    if (guided) {
        if (selection == HE36_CAL_KEYS || selection == key)
            guided_observe(key, logical);
        return false;
    }
#ifndef HE36_CAL_TEST
    active |= layout_calibration_key_owned(key);
#endif
    learn_rest(key, active);
    const he36_cal_record_t record = live.keys[key];
    if (r->armed && live.automatic && (record.flags & HE36_CAL_REST) &&
        !(record.flags & HE36_CAL_MANUAL)) {
        const uint16_t span = record.bottom - record.rest;
        learn_peak(r, logical, (uint16_t)(record.rest + (span * 85u) / 100u));
        if (released_cycle(r, !active && difference(logical, record.rest) <= tolerance(r) &&
                              difference(filtered, record.rest) <= tolerance(r))) {
            if (r->agreement > record.bottom + tolerance(r) &&
                (unsigned)(r->agreement - record.rest) <= HE36_CAL_MAX_SPAN) {
                install(key, (he36_cal_record_t){record.rest, r->agreement,
                                                 HE36_CAL_REST | HE36_CAL_BOTTOM});
            } else if (difference(r->agreement, record.bottom) <= tolerance(r)) {
                live.keys[key].flags = HE36_CAL_REST | HE36_CAL_BOTTOM;
            }
            r->cycles = 0;
        }
    }
    return input_ready(r, live.keys[key]);
}

bool he36_cal_sample(unsigned key, uint16_t raw, uint16_t logical, uint16_t filtered,
                     bool active)
{
    if (key >= HE36_CAL_KEYS || raw > HE36_CAL_ADC_MAX || logical > HE36_CAL_ADC_MAX)
        return false;
    return sample_key(key, &runtime[key], raw, logical, filtered, active);
}

he36_cal_input_t he36_cal_input(unsigned key, uint16_t raw, uint16_t logical,
                                uint16_t filtered, bool active)
{
    if (key >= HE36_CAL_KEYS)
        return (he36_cal_input_t){0};
    cal_runtime_t *r = &runtime[key];
    const bool armed = raw <= HE36_CAL_ADC_MAX && logical <= HE36_CAL_ADC_MAX &&
        sample_key(key, r, raw, logical, filtered, active);
    /* Sample learning can replace a record and its gain. Read both afterward. */
    const he36_cal_record_t record = live.keys[key];
    return (he36_cal_input_t){
        .rest = record.rest,
        .bottom = record.bottom,
        .distance = armed ? distance_lut[he36_cal_normalize(filtered, record, r->gain)] : 0u,
        .armed = armed,
    };
}

bool he36_cal_guided(void) { return guided; }

he36_cal_progress_t he36_cal_progress(unsigned key)
{
    return key < HE36_CAL_KEYS ? runtime[key].progress : HE36_CAL_IDLE;
}

bool he36_cal_start(unsigned key)
{
    if (key > HE36_CAL_KEYS || guided || saving_active)
        return false;
    guide = live;
    selection = key;
    guided = true;
    timed_out = false;
    guide_started = now;
    for (unsigned i = 0; i < HE36_CAL_KEYS; ++i) {
        runtime[i].progress = key == HE36_CAL_KEYS || key == i
            ? HE36_CAL_WAIT_REST : HE36_CAL_IDLE;
        runtime[i].cycles = 0;
        clear_observation(&runtime[i]);
    }
    return true;
}

void he36_cal_cancel(void)
{
    if (guided) {
        guided = false;
        he36_cal_discontinue();
    }
}

bool he36_cal_apply(void)
{
    if (!guided)
        return false;
    for (unsigned key = 0; key < HE36_CAL_KEYS; ++key) {
        if (selection != HE36_CAL_KEYS && selection != key)
            continue;
        cal_runtime_t *r = &runtime[key];
        if (r->progress != HE36_CAL_COMPLETE || !he36_cal_valid(guide.keys[key]) ||
            !r->seen || now - r->seen_at > SAMPLE_GAP_MS ||
            difference(r->logical, guide.keys[key].rest) > tolerance(r))
            return false;
    }
    for (unsigned key = 0; key < HE36_CAL_KEYS; ++key) {
        if (selection == HE36_CAL_KEYS || selection == key) {
            install(key, guide.keys[key]);
            runtime[key].anchor = guide.keys[key].rest;
        }
    }
    he36_cal_cancel();
    return true;
}

static bool safely_released(unsigned key, uint16_t rest)
{
    const cal_runtime_t *r = &runtime[key];
#ifndef HE36_CAL_TEST
    if (layout_calibration_key_owned(key))
        return false;
#endif
    return r->seen && !r->clipped_fault && now - r->seen_at <= SAMPLE_GAP_MS &&
           difference(r->logical, rest) <= tolerance(r) &&
           difference(r->filtered, rest) <= tolerance(r);
}

static bool set_record(unsigned key, he36_cal_record_t record)
{
    if (key >= HE36_CAL_KEYS || guided || !he36_cal_valid(record) ||
        !safely_released(key, live.keys[key].rest) || !safely_released(key, record.rest))
        return false;
    install(key, record);
    cal_runtime_t *r = &runtime[key];
    r->anchor = record.rest;
    r->armed = false;
    r->cycles = 0;
    clear_observation(r);
    return true;
}

bool he36_cal_set_span(unsigned key, uint16_t span)
{
    if (key >= HE36_CAL_KEYS || span > HE36_CAL_ADC_MAX - live.keys[key].rest)
        return false;
    he36_cal_record_t record = live.keys[key];
    if (span) {
        record.bottom = record.rest + span;
        record.flags |= HE36_CAL_MANUAL;
        if (record.flags & HE36_CAL_REST) {
            record.flags |= HE36_CAL_BOTTOM;
            record.flags &= (uint16_t)~HE36_CAL_PROVISIONAL;
        }
    } else {
        record.flags &= (uint16_t)~HE36_CAL_MANUAL;
    }
    return set_record(key, record);
}

uint16_t he36_cal_legacy_span(unsigned key)
{
    if (key >= HE36_CAL_KEYS)
        return 0;
    he36_cal_record_t record = live.keys[key];
    return record.flags & HE36_CAL_MANUAL ? (record.bottom - record.rest) | 0x8000u : 0u;
}

static bool dirty(unsigned threshold)
{
    if (!have_saved || live.automatic != saved.automatic)
        return true;
    for (unsigned key = 0; key < HE36_CAL_KEYS; ++key) {
        const he36_cal_record_t a = live.keys[key], b = saved.keys[key];
        if (((a.flags ^ b.flags) & ~HE36_CAL_WARN) ||
            difference(a.rest, b.rest) >= threshold || difference(a.bottom, b.bottom) >= threshold)
            return true;
    }
    return false;
}

static bool qualified(void)
{
    /* Never replace an incompatible stored generation with provisional data. */
    bool any = false;
    for (unsigned key = 0; key < HE36_CAL_KEYS; ++key) {
        const bool trusted = (live.keys[key].flags & HE36_CAL_REST) != 0;
        if (stale_saved && !trusted)
            return false;
        any |= trusted;
    }
    return any;
}

bool he36_cal_request_save(void)
{
    if (guided || !he36_cal_journal_writable() || !qualified())
        return false;
    save_requested = true;
    return true;
}

void he36_cal_tick(uint32_t clock_ms)
{
    now = clock_ms;
    if (guided && now - guide_started >= GUIDE_TIMEOUT_MS) {
        timed_out = true;
        he36_cal_cancel();
    }
}

bool he36_cal_page_ready(void)
{
    if (!he36_cal_journal_writable() || guided)
        return false;
    if (!saving_active && !save_requested && now - last_save < AUTO_SAVE_MS)
        return false;
    if (now - last_idle_check < 2u)
        return false;
    last_idle_check = now;
    for (unsigned key = 0; key < HE36_CAL_KEYS; ++key) {
        if (!safely_released(key, live.keys[key].rest)) {
            idle = false;
            return false;
        }
    }
    if (!idle) {
        idle = true;
        idle_since = now;
        return false;
    }
    const unsigned wait = save_requested || saving_active ? EXPLICIT_IDLE_MS : SAVE_IDLE_MS;
    if (now - idle_since < wait)
        return false;
    if (saving_active)
        return true;
    if (!save_requested && (!live.automatic || !qualified() || !dirty(8))) {
        last_save = now;
        return false;
    }
    saving = live;
    for (unsigned key = 0; key < HE36_CAL_KEYS; ++key)
        saving.keys[key].flags &= (uint16_t)~HE36_CAL_WARN;
    if (!save_requested)
        save_id = 0;
    save_requested = false;
    last_save = now;
    if (!he36_cal_journal_begin(&saving))
        return false;
    saving_active = he36_cal_journal_status() == HE36_CAL_SAVE_BUSY;
    if (!saving_active && he36_cal_journal_status() == HE36_CAL_SAVE_DONE) {
        saved = saving;
        have_saved = true;
    }
    return saving_active;
}

void he36_cal_page_service(void)
{
    he36_cal_journal_step();
    const he36_cal_save_t status = he36_cal_journal_status();
    if (status != HE36_CAL_SAVE_BUSY) {
        saving_active = false;
        if (status == HE36_CAL_SAVE_DONE) {
            saved = saving;
            have_saved = true;
            stale_saved = false;
            for (unsigned key = 0; key < HE36_CAL_KEYS; ++key)
                runtime[key].anchor = saved.keys[key].rest;
        }
    }
}

static uint16_t get16(const uint8_t *bytes)
{
    return (uint16_t)(bytes[0] | ((uint16_t)bytes[1] << 8));
}
static uint32_t get32(const uint8_t *bytes)
{
    return get16(bytes) | ((uint32_t)get16(bytes + 2) << 16);
}
static void put16(uint8_t *bytes, uint16_t value)
{
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
}
static void put32(uint8_t *bytes, uint32_t value)
{
    put16(bytes, (uint16_t)value);
    put16(bytes + 2, (uint16_t)(value >> 16));
}

static bool key_dirty(unsigned key)
{
    const he36_cal_record_t a = live.keys[key], b = saved.keys[key];
    return !have_saved || a.rest != b.rest || a.bottom != b.bottom ||
           ((a.flags ^ b.flags) & ~HE36_CAL_WARN) != 0;
}

static void report_key(uint8_t *out, unsigned key)
{
    const cal_runtime_t *r = &runtime[key];
    const he36_cal_record_t record = live.keys[key];
    put16(out, r->raw);
    put16(out + 2, r->logical);
    put16(out + 4, r->filtered);
    put16(out + 6, record.rest);
    put16(out + 8, record.bottom);
    put16(out + 10, record.bottom - record.rest);
    put16(out + 12, r->noise);
    put16(out + 14, he36_cal_normalize(r->filtered, record, r->gain));
    put16(out + 16, record.flags);
    out[18] = he36_cal_distance(key, r->filtered);
    out[19] = timed_out ? HE36_CAL_TIMED_OUT : r->progress;
    out[20] = key_dirty(key);
    out[21] = r->armed && !r->wait_motion && !guided;
    out[22] = distance_lut[M_MIN(1023u, (1023u * M_MAX(2u, r->noise)) /
                                        (record.bottom - record.rest))];
#ifndef HE36_CAL_TEST
    out[23] = CURRENT_PROFILE.actuation_map[key].actuation_point;
#endif
}

static bool set_lock(unsigned key, bool locked)
{
    he36_cal_record_t record = live.keys[key];
    if (locked && !(record.flags & HE36_CAL_REST))
        return false;
    if (locked) {
        record.flags |= HE36_CAL_MANUAL | HE36_CAL_BOTTOM;
        record.flags &= (uint16_t)~HE36_CAL_PROVISIONAL;
    } else {
        record.flags &= (uint16_t)~HE36_CAL_MANUAL;
    }
    return set_record(key, record);
}

void he36_cal_command(const uint8_t in[64], uint8_t out[64])
{
    const unsigned op = in[2], key = in[7];
    const uint32_t id = get32(in + 3);
    memset(out, 0, 64);
    out[0] = HE36_CAL_COMMAND;
    out[1] = HE36_CAL_VERSION;
    out[2] = (uint8_t)op;
    out[3] = 1; /* invalid request */
    put32(out + 4, id);
    put32(out + 8, he36_cal_journal_generation());
    if (in[1] != HE36_CAL_VERSION || id == 0 || op > HE36_CAL_SAVE_STATUS)
        return;
    const unsigned length = op == HE36_CAL_SET ? 12u :
        (op == HE36_CAL_LOCK || op == HE36_CAL_AUTOMATIC) ? 9u :
        (op == HE36_CAL_KEY || op == HE36_CAL_PAGE || op == HE36_CAL_START_KEY ||
         op == HE36_CAL_RESET) ? 8u : 7u;
    for (unsigned i = length; i < 64; ++i) {
        if (in[i] != 0)
            return;
    }
    if (length > 7 && key >= HE36_CAL_KEYS)
        return;

    bool ok = true;
    switch (op) {
    case HE36_CAL_CAPABILITIES:
        out[12] = HE36_CAL_KEYS;
        out[13] = he36_cal_journal_writable();
        put16(out + 14, HE36_CAL_MIN_SPAN);
        put16(out + 16, HE36_CAL_CURVE_ID);
        put16(out + 18, HE36_CAL_MAX_SPAN);
        break;
    case HE36_CAL_STATUS:
        out[12] = guided;
        out[13] = timed_out;
        out[14] = live.automatic;
        out[15] = dirty(1);
        out[16] = stale_saved;
        put32(out + 17, discontinuities);
        break;
    case HE36_CAL_KEY:
        out[12] = (uint8_t)key;
        report_key(out + 13, key);
        break;
    case HE36_CAL_PAGE: {
        const unsigned count = M_MIN(6u, HE36_CAL_KEYS - key);
        out[12] = (uint8_t)key;
        out[13] = (uint8_t)count;
        for (unsigned i = 0; i < count; ++i) {
            const unsigned k = key + i;
            uint8_t *result = out + 14 + i * 8u;
            put16(result, live.keys[k].rest);
            put16(result + 2, live.keys[k].bottom);
            put16(result + 4, live.keys[k].flags);
            result[6] = runtime[k].progress;
            result[7] = key_dirty(k);
        }
        break;
    }
    case HE36_CAL_START_ALL: ok = he36_cal_start(HE36_CAL_KEYS); break;
    case HE36_CAL_START_KEY: ok = he36_cal_start(key); break;
    case HE36_CAL_CANCEL: he36_cal_cancel(); break;
    case HE36_CAL_APPLY: ok = he36_cal_apply(); break;
    case HE36_CAL_SET:
        ok = set_record(key, (he36_cal_record_t){get16(in + 8), get16(in + 10),
                                                HE36_CAL_REST | HE36_CAL_BOTTOM | HE36_CAL_MANUAL});
        break;
    case HE36_CAL_LOCK:
        if (in[8] > 1)
            return;
        ok = set_lock(key, in[8] != 0);
        break;
    case HE36_CAL_RESET: {
        he36_cal_record_t record = provisional(defaults_span, 0);
        if (key < HE36_CAL_KEYS &&
            live.keys[key].rest <= HE36_CAL_ADC_MAX - HE36_CAL_MIN_SPAN) {
            record.rest = live.keys[key].rest;
            record.bottom = (uint16_t)(record.rest +
                M_MIN(defaults_span, HE36_CAL_ADC_MAX - record.rest));
        }
        ok = set_record(key, record);
        break;
    }
    case HE36_CAL_AUTOMATIC:
        if (key != 0 || in[8] > 1)
            return;
        live.automatic = in[8] != 0;
        break;
    case HE36_CAL_SAVE:
        if (!he36_cal_journal_writable()) {
            out[3] = 3; /* flash writes unavailable */
            return;
        }
        ok = !saving_active && !save_requested && he36_cal_request_save();
        if (ok)
            save_id = id;
        break;
    case HE36_CAL_SAVE_STATUS: {
        const he36_cal_save_t state = save_requested ? HE36_CAL_SAVE_WAIT
                                                     : he36_cal_journal_status();
        out[12] = (uint8_t)state;
        put32(out + 13, save_id);
        break;
    }
    default: return;
    }
    out[3] = ok ? 0 : 2; /* unavailable in the current input state */
}
