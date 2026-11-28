#include "he36_keylogic.h"

void he36_key_cfg_default(he36_key_cfg_t *cfg)
{
    cfg->press = HE36_KEY_PRESS_COUNTS;
    cfg->release = HE36_KEY_RELEASE_COUNTS;
    cfg->rt_up = 0u;
    cfg->rt_down = 0u;
}

void he36_key_rt_reset(he36_key_rt_t *rt)
{
    rt->pressed = 0u;
    rt->rt_armed = 0u;
    rt->peak = 0u;
    rt->low = 0u;
}

int he36_key_update(he36_key_cfg_t const *cfg, he36_key_rt_t *rt, uint16_t travel)
{
    if (rt->pressed != 0u) {
        uint32_t drop;
        int release;

        if (travel > rt->peak) {
            rt->peak = travel;
        }
        /* peak >= travel by construction, so this cannot wrap. */
        drop = (uint32_t)rt->peak - (uint32_t)travel;
        /*
         * The fixed release band always applies: a key that has come back to
         * its rest position must not stay reported as held, even if a Rapid
         * Trigger distance larger than the key's travel was configured.
         */
        release = (travel <= cfg->release) ? 1 : 0;
        if (cfg->rt_up != 0u && drop >= (uint32_t)cfg->rt_up) {
            release = 1;
        }
        if (release != 0) {
            rt->pressed = 0u;
            rt->rt_armed = 1u;
            rt->low = travel;
            return HE36_KEY_EVENT_RELEASE;
        }
        return HE36_KEY_EVENT_NONE;
    }

    if (rt->rt_armed != 0u && travel < rt->low) {
        rt->low = travel;
    }
    /*
     * The press rule depends on why the key is up:
     *
     * - After an ordinary release the key has to travel past the measured
     *   actuation point again (400 counts), so a rest position that drifted or a
     *   hand near the board cannot actuate it.
     * - After a Rapid Trigger release the key is usually still far down, so the
     *   fixed threshold must not apply: it would re-press on the very next
     *   sample and the reset would have done nothing. Only rt_down applies.
     * - A configured rt_down without rt_up never arms, so the fixed threshold is
     *   still the press rule.
     */
    if (((rt->rt_armed != 0u && cfg->rt_down != 0u
          && (uint32_t)travel >= (uint32_t)rt->low + (uint32_t)cfg->rt_down))
         || ((rt->rt_armed == 0u || cfg->rt_down == 0u) && travel >= cfg->press)) {
        rt->pressed = 1u;
        rt->rt_armed = 0u;
        rt->peak = travel;
        return HE36_KEY_EVENT_PRESS;
    }
    return HE36_KEY_EVENT_NONE;
}