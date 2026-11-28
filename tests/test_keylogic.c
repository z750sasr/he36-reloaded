/*
 * Host tests for the per-key actuation rules (src/app/he36_keylogic.c).
 *
 * These are the rules that decide whether a keystroke exists: a wrong threshold
 * is a keyboard that ignores a key, a missing hysteresis is one that repeats,
 * and a release rule that can fail is one that sticks.
 */
#include "test_framework.h"

#include "he36_keylogic.h"

static he36_key_cfg_t s_cfg;
static he36_key_rt_t s_rt;

static void reset_default(void)
{
    he36_key_cfg_default(&s_cfg);
    he36_key_rt_reset(&s_rt);
}

static void test_defaults(void)
{
    he36_key_cfg_t cfg;

    he36_key_cfg_default(&cfg);
    HE36_CHECK_EQ(cfg.press, 400);
    HE36_CHECK_EQ(cfg.release, 250);
    HE36_CHECK_EQ(cfg.rt_up, 0);
    HE36_CHECK_EQ(cfg.rt_down, 0);
    /* The defaults are the measured numbers, not a second copy of them. */
    HE36_CHECK_EQ(cfg.press, HE36_KEY_PRESS_COUNTS);
    HE36_CHECK_EQ(cfg.release, HE36_KEY_RELEASE_COUNTS);
    HE36_CHECK(cfg.release < cfg.press);
}

static void test_press_threshold(void)
{
    reset_default();
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 399u), HE36_KEY_EVENT_NONE);
    HE36_CHECK_EQ(s_rt.pressed, 0);
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 400u), HE36_KEY_EVENT_PRESS);
    HE36_CHECK_EQ(s_rt.pressed, 1);
    /* Pressing again while held is not a new event. */
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 1200u), HE36_KEY_EVENT_NONE);
    HE36_CHECK_EQ(s_rt.peak, 1200);
}

static void test_hysteresis(void)
{
    reset_default();
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 1200u), HE36_KEY_EVENT_PRESS);
    /* Half travel is still a held key, not a release. */
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 500u), HE36_KEY_EVENT_NONE);
    HE36_CHECK_EQ(s_rt.pressed, 1);
    /* At the release threshold it lets go, once. */
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 250u), HE36_KEY_EVENT_RELEASE);
    HE36_CHECK_EQ(s_rt.pressed, 0);
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 250u), HE36_KEY_EVENT_NONE);
    /* Resting inside the release band must not re-press. */
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 300u), HE36_KEY_EVENT_NONE);
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 120u), HE36_KEY_EVENT_NONE);
    HE36_CHECK_EQ(s_rt.pressed, 0);
}

static void test_second_press(void)
{
    reset_default();
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 900u), HE36_KEY_EVENT_PRESS);
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 40u), HE36_KEY_EVENT_RELEASE);
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 900u), HE36_KEY_EVENT_PRESS);
    HE36_CHECK_EQ(s_rt.peak, 900);
}

static void test_fast_tap(void)
{
    reset_default();
    /*
     * A tap that is released before any scan catches full travel: 600 counts is
     * a real press, and the release band still ends it on the next sample.
     */
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 600u), HE36_KEY_EVENT_PRESS);
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 200u), HE36_KEY_EVENT_RELEASE);
    HE36_CHECK_EQ(s_rt.pressed, 0);
    /* And a press that never reaches 400 never actuates at all. */
    reset_default();
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 385u), HE36_KEY_EVENT_NONE);
    HE36_CHECK_EQ(s_rt.pressed, 0);
}

static void test_rapid_trigger_up(void)
{
    reset_default();
    s_cfg.rt_up = 200u;
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 1200u), HE36_KEY_EVENT_PRESS);
    /* 199 counts back is not enough, 200 is. */
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 1001u), HE36_KEY_EVENT_NONE);
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 1000u), HE36_KEY_EVENT_RELEASE);
    HE36_CHECK_EQ(s_rt.pressed, 0);
    HE36_CHECK_EQ(s_rt.rt_armed, 1);
}

static void test_rapid_trigger_down(void)
{
    reset_default();
    s_cfg.rt_up = 200u;
    s_cfg.rt_down = 150u;
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 1200u), HE36_KEY_EVENT_PRESS);
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 1000u), HE36_KEY_EVENT_RELEASE);
    /* The lowest point after the release becomes the reference. */
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 900u), HE36_KEY_EVENT_NONE);
    HE36_CHECK_EQ(s_rt.low, 900);
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 1049u), HE36_KEY_EVENT_NONE);
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 1050u), HE36_KEY_EVENT_PRESS);
    HE36_CHECK_EQ(s_rt.rt_armed, 0);
    /* A press through Rapid Trigger restarts the peak from that point. */
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 1100u), HE36_KEY_EVENT_NONE);
    HE36_CHECK_EQ(s_rt.peak, 1100);
}

static void test_rapid_trigger_never_sticks(void)
{
    reset_default();
    s_cfg.rt_up = 60000u;
    s_cfg.rt_down = 60000u;
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 1200u), HE36_KEY_EVENT_PRESS);
    /*
     * A Rapid Trigger distance larger than any travel would keep the key down
     * forever. The release band wins: a key that is back at rest is up.
     */
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 200u), HE36_KEY_EVENT_RELEASE);
    HE36_CHECK_EQ(s_rt.pressed, 0);
}

static void test_released_key_cannot_rapid_press(void)
{
    reset_default();
    s_cfg.rt_down = 100u;
    /*
     * rt_down without rt_up: the key never armed, so a small movement while
     * released (drift, a hand near the board) cannot actuate it below 400.
     */
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 150u), HE36_KEY_EVENT_NONE);
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 400u), HE36_KEY_EVENT_PRESS);
}

static void test_reset(void)
{
    reset_default();
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 1200u), HE36_KEY_EVENT_PRESS);
    he36_key_rt_reset(&s_rt);
    HE36_CHECK_EQ(s_rt.pressed, 0);
    HE36_CHECK_EQ(s_rt.rt_armed, 0);
    HE36_CHECK_EQ(s_rt.peak, 0);
    HE36_CHECK_EQ(s_rt.low, 0);
    HE36_CHECK_EQ(he36_key_update(&s_cfg, &s_rt, 399u), HE36_KEY_EVENT_NONE);
}

void test_keylogic(void)
{
    test_defaults();
    test_press_threshold();
    test_hysteresis();
    test_second_press();
    test_fast_tap();
    test_rapid_trigger_up();
    test_rapid_trigger_down();
    test_rapid_trigger_never_sticks();
    test_released_key_cannot_rapid_press();
    test_reset();
}