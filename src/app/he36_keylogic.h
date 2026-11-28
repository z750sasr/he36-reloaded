/*
 * Per-key actuation logic: when a key counts as pressed and when as released.
 *
 * This is deliberately a pure function over one key's travel sample so it can be
 * tested on the host: the firmware calls it once per key per scan, and a bug in
 * the transition rules is a keyboard that sticks, repeats or ignores a key.
 *
 * Travel is |filtered - reference| in ADC counts. The defaults are measured, not
 * guessed: 35 of 36 keys on this board move 1172-1349 counts on a firm press and
 * untouched keys stay within 5..8 counts of their reference (D-044), so 400 is
 * about a third of the smallest travel and 50 times the rest deviation.
 */
#ifndef HE36_KEYLOGIC_H
#define HE36_KEYLOGIC_H

#include <stdint.h>

#define HE36_KEY_PRESS_COUNTS   400u
#define HE36_KEY_RELEASE_COUNTS 250u

/* Return values: no change, a press, a release. */
#define HE36_KEY_EVENT_NONE    0
#define HE36_KEY_EVENT_PRESS   1
#define HE36_KEY_EVENT_RELEASE (-1)

typedef struct {
    uint16_t press;   /* travel that actuates */
    uint16_t release; /* travel that releases when Rapid Trigger is off */
    uint16_t rt_up;   /* Rapid Trigger reset distance, 0 = off */
    uint16_t rt_down; /* Rapid Trigger re-actuation distance, 0 = off */
} he36_key_cfg_t;

typedef struct {
    uint8_t  pressed;
    uint8_t  rt_armed; /* released through Rapid Trigger: re-press by rt_down */
    uint16_t peak;     /* largest travel seen since the press */
    uint16_t low;      /* smallest travel seen since the release */
} he36_key_rt_t;

/* The measured defaults: press 400, release 250, Rapid Trigger off. */
void he36_key_cfg_default(he36_key_cfg_t *cfg);

/* Forget everything about one key's history (boot, or a changed configuration). */
void he36_key_rt_reset(he36_key_rt_t *rt);

/*
 * Advance one key by one travel sample and report what happened.
 *
 * Hysteresis keeps a key from chattering: it actuates at `press` and does not
 * release until travel falls to `release`. Rapid Trigger, when enabled, replaces
 * the release rule with "travel fell `rt_up` counts from its peak" and re-presses
 * when travel climbs `rt_down` counts above the lowest point after that release.
 * A key that is back inside the release band is never left pressed, whatever the
 * Rapid Trigger numbers say - a stuck key is worse than a missed re-press.
 */
int he36_key_update(he36_key_cfg_t const *cfg, he36_key_rt_t *rt, uint16_t travel);

#endif /* HE36_KEYLOGIC_H */