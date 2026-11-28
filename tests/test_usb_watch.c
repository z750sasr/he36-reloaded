/*
 * Host tests for the USB host-presence watcher (src/usb/usb_watch.c).
 *
 * These cover the decisions that cannot be tested on the bench without
 * yanking the cable dozens of times: when silence counts as a dead host,
 * which recovery step comes next, when a stalled enumeration deserves a
 * rebuild, and - most important - what stops any of it from turning into a
 * reset loop on a charging port or a sleeping host.
 */
#include "he36_usb_watch.h"
#include "he36_usb_polling.h"
#include "test_framework.h"

/* Silence on a configured device: no frames, no suspend. Every step in the
   first `ms-1` milliseconds must be a no-op, which is also a check that no
   timeout is shorter than documented. */
static void idle(he36_usb_watch_t *w, uint32_t *now, uint32_t ms, uint16_t frame)
{
    for (uint32_t i = 0u; i < ms; i++) {
        *now += 1u;
        HE36_CHECK_EQ(he36_usb_watch_step(w, *now, frame, 0, 1), HE36_USB_ACT_NONE);
    }
}

/* The host is sending frames and we are configured: a healthy keyboard. */
static void busy(he36_usb_watch_t *w, uint32_t *now, uint32_t ms, uint16_t *frame)
{
    for (uint32_t i = 0u; i < ms; i++) {
        *now += 1u;
        (*frame)++;
        HE36_CHECK_EQ(he36_usb_watch_step(w, *now, *frame, 0, 1), HE36_USB_ACT_NONE);
    }
}

/*
 * Let the bus stay silent and require `expected` within [min_ms, max_ms] of
 * simulated time. The window is one millisecond wide because the window
 * starts on the step that noticed the silence, not on the step before: that
 * boundary is what the ladder test is about.
 */
static void expect_action(he36_usb_watch_t *w, uint32_t *now, uint16_t frame,
                          uint32_t min_ms, uint32_t max_ms,
                          he36_usb_action_t expected)
{
    he36_usb_action_t action = HE36_USB_ACT_NONE;
    uint32_t waited = 0u;

    while (waited <= max_ms) {
        *now += 1u;
        waited++;
        action = he36_usb_watch_step(w, *now, frame, 0, 1);
        if (action != HE36_USB_ACT_NONE) {
            break;
        }
    }

    HE36_CHECK_EQ(action, expected);
    HE36_CHECK(waited >= min_ms);
    HE36_CHECK(waited <= max_ms);
}

static void test_watch_needs_a_host_before_it_acts(void)
{
    he36_usb_watch_t w;
    uint32_t now = 0u;

    he36_usb_watch_init(&w);
    HE36_CHECK_EQ(w.saw_frames, 0u);
    HE36_CHECK_EQ(w.last_frame, 0u);

    /* No host has ever been seen: a charger or a dead port. The watcher must
       stay silent however long it is asked, or the keyboard would reboot
       itself once a minute on a charger. */
    idle(&w, &now, 10000u, 0u);
    HE36_CHECK_EQ(w.frames, 0u);
    HE36_CHECK_EQ(w.attempts, 0u);
    HE36_CHECK_EQ(w.gave_up, 0u);
}

static void test_watch_ladder_from_reattach_to_reboot(void)
{
    he36_usb_watch_t w;
    uint32_t now = 0u;
    uint16_t frame = 100u;

    he36_usb_watch_init(&w);
    w.last_frame = frame;

    busy(&w, &now, 50u, &frame);
    HE36_CHECK(w.frames >= 50u);

    /* Cheapest first, and the first step uses the short timeout. */
    expect_action(&w, &now, frame, HE36_USB_WATCH_DEAD_MS, HE36_USB_WATCH_DEAD_MS + 1u,
                  HE36_USB_ACT_REATTACH);
    expect_action(&w, &now, frame, HE36_USB_WATCH_RETRY_MS, HE36_USB_WATCH_RETRY_MS + 1u,
                  HE36_USB_ACT_REBUILD);
    expect_action(&w, &now, frame, HE36_USB_WATCH_RETRY_MS, HE36_USB_WATCH_RETRY_MS + 1u,
                  HE36_USB_ACT_REATTACH);
    expect_action(&w, &now, frame, HE36_USB_WATCH_RETRY_MS, HE36_USB_WATCH_RETRY_MS + 1u,
                  HE36_USB_ACT_REBUILD);
    expect_action(&w, &now, frame, HE36_USB_WATCH_RETRY_MS, HE36_USB_WATCH_RETRY_MS + 1u,
                  HE36_USB_ACT_REBOOT);

    /* Nothing after that: five attempts is the whole budget. */
    idle(&w, &now, 10000u, frame);
    HE36_CHECK_EQ(w.gave_up, 1u);
    HE36_CHECK_EQ(w.attempts, 6u);
}

static void test_watch_survives_a_short_gap(void)
{
    he36_usb_watch_t w;
    uint32_t now = 0u;
    uint16_t frame = 7u;

    he36_usb_watch_init(&w);
    w.last_frame = frame;

    busy(&w, &now, 20u, &frame);
    idle(&w, &now, 300u, frame);
    busy(&w, &now, 20u, &frame);

    HE36_CHECK_EQ(w.attempts, 0u);
    HE36_CHECK_EQ(w.dead, 0u);
    HE36_CHECK(w.longest_gap_ms >= 300u);
    HE36_CHECK(w.longest_gap_ms <= 320u);
}

static void test_watch_ignores_a_suspended_host(void)
{
    he36_usb_watch_t w;
    uint32_t now = 0u;
    uint16_t frame = 40u;

    he36_usb_watch_init(&w);
    w.last_frame = frame;
    busy(&w, &now, 10u, &frame);

    /* Selective suspend: no frames, but the host is still there. This port
       cannot send a remote wake-up, so detaching here would break "press a
       key to wake the machine" and would churn on every idle laptop. */
    for (uint32_t i = 0u; i < 5000u; i++) {
        now += 1u;
        HE36_CHECK_EQ(he36_usb_watch_step(&w, now, frame, 1, 1), HE36_USB_ACT_NONE);
    }
    HE36_CHECK_EQ(w.attempts, 0u);

    /* Resume: frames again, ladder still unused. */
    busy(&w, &now, 10u, &frame);
    HE36_CHECK_EQ(w.dead, 0u);
    HE36_CHECK_EQ(w.suspended, 0u);
}

static void test_watch_frame_progress_clears_stale_suspend(void)
{
    he36_usb_watch_t w;
    uint32_t now = 0u;
    uint16_t frame = 99u;

    he36_usb_watch_init(&w);
    w.last_frame = frame;

    /* The DCD may omit resume: a new frame must clear the suspended state even
       if the suspend callback's value is still supplied for this poll. */
    frame++;
    now++;
    HE36_CHECK_EQ(he36_usb_watch_step(&w, now, frame, 1, 1), HE36_USB_ACT_NONE);
    HE36_CHECK_EQ(w.suspended, 0u);
    HE36_CHECK_EQ(w.saw_frames, 1u);
}

static void test_watch_restarts_after_traffic_returns(void)
{
    he36_usb_watch_t w;
    uint32_t now = 0u;
    uint16_t frame = 3u;

    he36_usb_watch_init(&w);
    w.last_frame = frame;
    busy(&w, &now, 10u, &frame);

    expect_action(&w, &now, frame, HE36_USB_WATCH_DEAD_MS, HE36_USB_WATCH_DEAD_MS + 1u,
                  HE36_USB_ACT_REATTACH);

    /* The host comes back during the recovery: the ladder resets, so the
       next silence starts again from the cheapest step. */
    busy(&w, &now, 10u, &frame);
    HE36_CHECK_EQ(w.attempts, 0u);
    HE36_CHECK_EQ(w.gave_up, 0u);

    expect_action(&w, &now, frame, HE36_USB_WATCH_DEAD_MS, HE36_USB_WATCH_DEAD_MS + 1u,
                  HE36_USB_ACT_REATTACH);
}

static void test_watch_frame_counter_wraps(void)
{
    he36_usb_watch_t w;
    uint32_t now = 0u;

    he36_usb_watch_init(&w);
    w.last_frame = 0x07FFu;
    now += 1u;
    HE36_CHECK_EQ(he36_usb_watch_step(&w, now, 0u, 0, 1), HE36_USB_ACT_NONE);
    HE36_CHECK_EQ(w.frames, 1u);
    HE36_CHECK_EQ(w.last_frame, 0u);
}

static void test_watch_reboot_cannot_loop_after_restart(void)
{
    he36_usb_watch_t w;
    uint32_t now = 0u;
    uint16_t frame = 900u;

    /* This is what a fresh boot after a self-reboot looks like: the host is
       gone, so the reboot that just happened is not repeated. */
    he36_usb_watch_init(&w);
    w.last_frame = frame;
    idle(&w, &now, 60000u, frame);
    HE36_CHECK_EQ(w.attempts, 0u);
    HE36_CHECK_EQ(w.gave_up, 0u);
}

/*
 * A configured device whose host goes quiet must still be recovered: the
 * device stays "configured" until the next bus reset, so a mounted flag must
 * not be treated as proof that the host is there.
 */
static void test_watch_mounted_does_not_block_the_silence_ladder(void)
{
    he36_usb_watch_t w;
    uint32_t now = 0u;
    uint16_t frame = 11u;

    he36_usb_watch_init(&w);
    w.last_frame = frame;
    busy(&w, &now, 10u, &frame);
    HE36_CHECK_EQ(w.mounted, 1u);

    expect_action(&w, &now, frame, HE36_USB_WATCH_DEAD_MS, HE36_USB_WATCH_DEAD_MS + 1u,
                  HE36_USB_ACT_REATTACH);
}

/*
 * Frames arriving while we are not configured means the host is enumerating
 * and not getting there - the measured EP0-stuck-NAK failure. It must rebuild
 * after a visible delay, and must stop after HE36_USB_WATCH_ENUM_MAX tries so
 * a host that never configures us cannot keep the device rebuilding forever.
 */
static void test_watch_rebuilds_a_stuck_enumeration(void)
{
    he36_usb_watch_t w;
    uint32_t now = 0u;
    uint16_t frame = 500u;

    he36_usb_watch_init(&w);

    for (uint8_t attempt = 0u; attempt < HE36_USB_WATCH_ENUM_MAX; attempt++) {
        he36_usb_action_t action = HE36_USB_ACT_NONE;
        uint32_t waited = 0u;

        while (waited <= HE36_USB_WATCH_ENUM_MS + 10u) {
            now += 1u;
            waited++;
            frame++;
            action = he36_usb_watch_step(&w, now, frame, 0, 0);
            if (action != HE36_USB_ACT_NONE) {
                break;
            }
        }
        HE36_CHECK_EQ(action, HE36_USB_ACT_REBUILD);
        HE36_CHECK(waited >= HE36_USB_WATCH_ENUM_MS);
        HE36_CHECK(waited <= HE36_USB_WATCH_ENUM_MS + 2u);
    }

    HE36_CHECK_EQ(w.enum_attempts, HE36_USB_WATCH_ENUM_MAX);

    /* Budget spent: more frames and more time must not produce another
       rebuild, and must never escalate to a chip reset. */
    for (uint32_t i = 0u; i < 20000u; i++) {
        now += 1u;
        frame++;
        HE36_CHECK_EQ(he36_usb_watch_step(&w, now, frame, 0, 0), HE36_USB_ACT_NONE);
    }
    HE36_CHECK_EQ(w.attempts, 0u);
    HE36_CHECK_EQ(w.gave_up, 0u);
}

static void test_watch_slow_enumeration_is_tolerated(void)
{
    he36_usb_watch_t w;
    uint32_t now = 0u;
    uint16_t frame = 20u;

    he36_usb_watch_init(&w);

    /* A BIOS or a virtual machine can take a while to configure a keyboard.
       Anything under the threshold must stay quiet. */
    for (uint32_t i = 0u; i < HE36_USB_WATCH_ENUM_MS - 100u; i++) {
        now += 1u;
        frame++;
        HE36_CHECK_EQ(he36_usb_watch_step(&w, now, frame, 0, 0), HE36_USB_ACT_NONE);
    }

    /* Configuration completes: the budget is refunded. */
    now += 1u;
    frame++;
    HE36_CHECK_EQ(he36_usb_watch_step(&w, now, frame, 0, 1), HE36_USB_ACT_NONE);
    HE36_CHECK_EQ(w.enum_attempts, 0u);
    HE36_CHECK_EQ(w.enum_waiting, 0u);

    /* A later stuck enumeration gets the whole budget again. */
    for (uint32_t i = 0u; i < HE36_USB_WATCH_ENUM_MS - 10u; i++) {
        now += 1u;
        frame++;
        HE36_CHECK_EQ(he36_usb_watch_step(&w, now, frame, 0, 0), HE36_USB_ACT_NONE);
    }
    HE36_CHECK_EQ(w.enum_attempts, 0u);
}

/*
 * The cold-start ladder. Its whole reason to exist is the failure that could
 * not be reproduced with a debugger attached: a power-up after which no host
 * ever speaks to the device. "No host" is a state the watcher above refuses to
 * act in on purpose, so these tests also pin down that the two ladders do not
 * overlap: the bring-up retries, the watcher stays silent.
 */
static he36_usb_action_t boot_advance(he36_usb_boot_t *b, uint32_t *now,
                                      uint32_t max_ms, uint32_t *waited_ms)
{
    he36_usb_action_t action = HE36_USB_ACT_NONE;
    uint32_t waited = 0u;

    while (waited < max_ms) {
        *now += 1u;
        waited++;
        action = he36_usb_boot_step(b, *now, 0, 0, 0);
        if (action != HE36_USB_ACT_NONE) {
            break;
        }
    }

    if (waited_ms != 0) {
        *waited_ms = waited;
    }
    return action;
}

static void expect_boot_action(he36_usb_boot_t *b, uint32_t *now,
                               uint32_t min_ms, uint32_t max_ms,
                               he36_usb_action_t expected)
{
    uint32_t waited = 0u;
    he36_usb_action_t action = boot_advance(b, now, max_ms + 10u, &waited);

    HE36_CHECK_EQ(action, expected);
    HE36_CHECK(waited >= min_ms);
    HE36_CHECK(waited <= max_ms);
}

static void test_boot_waits_before_the_first_attempt(void)
{
    he36_usb_boot_t b;
    uint32_t now = 500u;

    he36_usb_boot_init(&b, now, 0u);
    for (uint32_t i = 0u; i + 1u < HE36_USB_BOOT_MS; i++) {
        now += 1u;
        HE36_CHECK_EQ(he36_usb_boot_step(&b, now, 0, 0, 0), HE36_USB_ACT_NONE);
    }
    now += 1u;
    HE36_CHECK_EQ(he36_usb_boot_step(&b, now, 0, 0, 0), HE36_USB_ACT_REATTACH);
    HE36_CHECK_EQ(he36_usb_boot_reboots(&b), 0u);
}

static void test_boot_ladder_resets_only_after_both_retries(void)
{
    he36_usb_boot_t b;
    uint32_t now = 0u;

    he36_usb_boot_init(&b, now, 0u);
    expect_boot_action(&b, &now, HE36_USB_BOOT_MS, HE36_USB_BOOT_MS + 1u,
                       HE36_USB_ACT_REATTACH);
    expect_boot_action(&b, &now, HE36_USB_BOOT_RETRY_MS, HE36_USB_BOOT_RETRY_MS + 1u,
                       HE36_USB_ACT_REBUILD);
    expect_boot_action(&b, &now, HE36_USB_BOOT_RETRY_MS, HE36_USB_BOOT_RETRY_MS + 1u,
                       HE36_USB_ACT_REATTACH);
    expect_boot_action(&b, &now, HE36_USB_BOOT_RETRY_MS, HE36_USB_BOOT_RETRY_MS + 1u,
                       HE36_USB_ACT_REBUILD);
    expect_boot_action(&b, &now, HE36_USB_BOOT_RETRY_MS, HE36_USB_BOOT_RETRY_MS + 1u,
                       HE36_USB_ACT_REBOOT);
    HE36_CHECK_EQ(he36_usb_boot_reboots(&b), 1u);
}

static void test_boot_reset_budget_is_persistent(void)
{
    he36_usb_boot_t b;
    uint32_t now = 0u;
    uint8_t spent = 0u;

    /* Four power-ups' worth of bring-up, each starting from the budget the
       previous one left behind - the way .noinit carries it. */
    for (uint32_t round = 0u; round < 4u; round++) {
        he36_usb_boot_init(&b, now, spent);
        (void)boot_advance(&b, &now, HE36_USB_BOOT_MS + 1u, 0);
        (void)boot_advance(&b, &now, HE36_USB_BOOT_RETRY_MS + 1u, 0);
        (void)boot_advance(&b, &now, HE36_USB_BOOT_RETRY_MS + 1u, 0);
        (void)boot_advance(&b, &now, HE36_USB_BOOT_RETRY_MS + 1u, 0);

        if (round < HE36_USB_BOOT_MAX_REBOOTS) {
            expect_boot_action(&b, &now, HE36_USB_BOOT_RETRY_MS,
                               HE36_USB_BOOT_RETRY_MS + 1u, HE36_USB_ACT_REBOOT);
        } else {
            /* The budget is gone: the reset slot becomes a detach, and every
               step after that uses the slow, permanent spacing. */
            expect_boot_action(&b, &now, HE36_USB_BOOT_RETRY_MS,
                               HE36_USB_BOOT_RETRY_MS + 1u, HE36_USB_ACT_REATTACH);
            expect_boot_action(&b, &now, HE36_USB_BOOT_SLOW_MS,
                               HE36_USB_BOOT_SLOW_MS + 1u, HE36_USB_ACT_REATTACH);
        }

        spent = he36_usb_boot_reboots(&b);
        HE36_CHECK(spent <= HE36_USB_BOOT_MAX_REBOOTS);
    }
    HE36_CHECK_EQ(spent, HE36_USB_BOOT_MAX_REBOOTS);
}

static void test_boot_stops_the_moment_a_host_answers(void)
{
    he36_usb_boot_t b;
    uint32_t now = 0u;

    he36_usb_boot_init(&b, now, 0u);
    expect_boot_action(&b, &now, HE36_USB_BOOT_MS, HE36_USB_BOOT_MS + 1u,
                       HE36_USB_ACT_REATTACH);

    /* The first frame (or a mount) ends the bring-up and hands over. */
    now += 1u;
    HE36_CHECK_EQ(he36_usb_boot_step(&b, now, 1, 0, 0), HE36_USB_ACT_NONE);
    HE36_CHECK_EQ(b.attempts, 0u);

    /* From here the watcher's ladder owns recovery: an hour of silence must
       not produce a single bring-up action. */
    for (uint32_t i = 0u; i < 60000u; i++) {
        now += 1u;
        HE36_CHECK_EQ(he36_usb_boot_step(&b, now, 0, 0, 0), HE36_USB_ACT_NONE);
    }
}

static void test_boot_leaves_a_suspended_bus_alone(void)
{
    he36_usb_boot_t b;
    uint32_t now = 0u;

    he36_usb_boot_init(&b, now, 0u);
    for (uint32_t i = 0u; i < 6000u; i++) {
        now += 1u;
        HE36_CHECK_EQ(he36_usb_boot_step(&b, now, 0, 0, 1), HE36_USB_ACT_NONE);
    }
    HE36_CHECK_EQ(b.attempts, 0u);

    /* Once the suspend ends, the short window applies again - measured from the
       last suspended step, so the one step taken here is already inside it. */
    now += 1u;
    HE36_CHECK_EQ(he36_usb_boot_step(&b, now, 0, 0, 0), HE36_USB_ACT_NONE);
    expect_boot_action(&b, &now, HE36_USB_BOOT_MS - 1u, HE36_USB_BOOT_MS + 2u,
                       HE36_USB_ACT_REATTACH);
}

static void test_boot_charger_never_resets_more_than_the_budget(void)
{
    he36_usb_boot_t b;
    uint32_t now = 0u;
    uint32_t reattaches = 0u;
    uint32_t rebuilds = 0u;
    uint32_t reboots = 0u;

    /* Ten simulated minutes on a charging port: no frames, never mounted. */
    he36_usb_boot_init(&b, now, HE36_USB_BOOT_MAX_REBOOTS);
    for (uint32_t i = 0u; i < 600000u; i++) {
        he36_usb_action_t action;

        now += 1u;
        action = he36_usb_boot_step(&b, now, 0, 0, 0);
        switch (action) {
        case HE36_USB_ACT_NONE:
            break;
        case HE36_USB_ACT_REATTACH:
            reattaches++;
            break;
        case HE36_USB_ACT_REBOOT:
            reboots++;
            break;
        default:
            rebuilds++;
            break;
        }
    }

    HE36_CHECK_EQ(reboots, 0u);      /* the budget was already spent */
    HE36_CHECK_EQ(rebuilds, 2u);     /* only the first round may rebuild */
    HE36_CHECK_EQ(b.reboots, HE36_USB_BOOT_MAX_REBOOTS);
    HE36_CHECK(reattaches > 100u);   /* slow, steady, harmless */
}

void test_usb_watch(void)
{
    static const uint8_t full_speed_intervals[] = {1u, 1u, 1u, 1u, 2u, 4u, 8u};
    HE36_CHECK_EQ(he36_polling_requested(0u), 4u);
    HE36_CHECK_EQ(he36_polling_requested(HE36_LEGACY_HIGH_POLLING), 1u);
    for (uint8_t code = 1u; code <= 7u; code++) {
        HE36_CHECK_EQ(he36_polling_requested((uint16_t)code << 4), code);
        HE36_CHECK_EQ(he36_polling_descriptor_interval(code, true), code);
        HE36_CHECK_EQ(he36_polling_descriptor_interval(code, false), full_speed_intervals[code - 1u]);
    }
    test_watch_needs_a_host_before_it_acts();
    test_watch_ladder_from_reattach_to_reboot();
    test_watch_survives_a_short_gap();
    test_watch_ignores_a_suspended_host();
    test_watch_restarts_after_traffic_returns();
    test_watch_frame_progress_clears_stale_suspend();
    test_watch_frame_counter_wraps();
    test_watch_reboot_cannot_loop_after_restart();
    test_watch_mounted_does_not_block_the_silence_ladder();
    test_watch_rebuilds_a_stuck_enumeration();
    test_watch_slow_enumeration_is_tolerated();
    test_boot_waits_before_the_first_attempt();
    test_boot_ladder_resets_only_after_both_retries();
    test_boot_reset_budget_is_persistent();
    test_boot_stops_the_moment_a_host_answers();
    test_boot_leaves_a_suspended_bus_alone();
    test_boot_charger_never_resets_more_than_the_budget();
}
