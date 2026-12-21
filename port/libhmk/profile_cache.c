/* Seven logical profiles share one active SRAM copy. Inactive settings are
 * read from a validated, immutable journal or the factory template. Only
 * changed blocks consume draft space. Cycling never writes flash. */
#include "eeconfig.h"
#include "he36_profile_cache.h"
#include "he36_settings.h"
#include "keycodes.h"

enum {
    BLOCK = 32, SLOTS = 128,
    BYTES = sizeof(eeconfig_profile_t), BLOCKS = (BYTES + BLOCK - 1) / BLOCK,
    FIRST = offsetof(eeconfig_t, profiles), END = offsetof(eeconfig_t, magic_end)
};
_Static_assert(sizeof(eeconfig_t) == WL_VIRTUAL_SIZE && SLOTS < UINT8_MAX,
               "update cache geometry");
static const eeconfig_profile_t factory = {
    .keymap = HE36_DEFAULT_KEYMAP,
    .actuation_map = {[0 ... NUM_KEYS - 1] = {.actuation_point = DEFAULT_ACTUATION_POINT}},
    .macros = {[0 ... NUM_MACRO_NODES - 1] = {
        .keycode = KC_NO, .action = MACRO_ACTION_NONE, .next = MACRO_NODE_NONE}},
    .gamepad_options = DEFAULT_GAMEPAD_OPTIONS,
    .tick_rate = DEFAULT_TICK_RATE,
};
he36_global_t he36_globals;
eeconfig_profile_t he36_current;
static const uint8_t *base[NUM_PROFILES];
static uint8_t index_map[NUM_PROFILES][BLOCKS]; /* one-based */
static uint8_t blocks[SLOTS][BLOCK];
static uint8_t free_head;
static unsigned available;
static bool full;

bool he36_draft_full(void)
{
    bool result = full;
    full = false;
    return result;
}

static void release_block(uint8_t *slot)
{
    if (*slot) {
        blocks[*slot - 1u][0] = free_head;
        free_head = *slot;
        *slot = 0;
        ++available;
    }
}

static void read_part(unsigned p, unsigned offset, uint8_t *dst, unsigned n)
{
    while (n) {
        unsigned column = offset % BLOCK;
        unsigned take = n < BLOCK - column ? n : BLOCK - column;
        unsigned id = index_map[p][offset / BLOCK];
        memcpy(dst, id ? blocks[id - 1u] + column : base[p] + offset, take);
        dst += take;
        offset += take;
        n -= take;
    }
}

void he36_read_profile(unsigned p, eeconfig_profile_t *out)
{
    if (p < NUM_PROFILES)
        read_part(p, 0, (uint8_t *)out, BYTES);
}

static void bind_records(const uint8_t *record, unsigned count)
{
    for (unsigned p = 0; p < NUM_PROFILES; ++p)
        base[p] = p < count ? record + FIRST + p * BYTES : (const uint8_t *)&factory;
    memset(index_map, 0, sizeof(index_map));
    for (unsigned i = 0; i < SLOTS; ++i)
        blocks[i][0] = i + 1u < SLOTS ? i + 2u : 0u;
    available = SLOTS;
    free_head = 1;
    full = false;
}

void he36_profiles_attach(const uint8_t *record, unsigned count)
{
    bind_records(record, count);
    if (count) {
        memcpy(&he36_globals, record, FIRST);
        he36_globals.version = EECONFIG_VERSION;
        he36_read_profile(he36_globals.current_profile, &he36_current);
    }
}

void he36_profiles_committed(const uint8_t *record)
{
    /* Rebase only after the inactive slot has passed verification. */
    bind_records(record, NUM_PROFILES);
}

bool he36_reset_profile(unsigned p)
{
    if (p >= NUM_PROFILES)
        return false;
    for (unsigned i = 0; i < BLOCKS; ++i)
        release_block(&index_map[p][i]);
    base[p] = (const uint8_t *)&factory;
    if (p == he36_globals.current_profile)
        he36_current = factory;
    he36_settings_changed();
    return true;
}

bool wear_leveling_erase(void)
{
    memset(&he36_globals, 0xff, sizeof(he36_globals));
    bind_records(NULL, 0);
    he36_current = factory;
    he36_settings_changed();
    return true;
}

void wear_leveling_init(void)
{
    memset(&he36_globals, 0xff, sizeof(he36_globals));
    bind_records(NULL, 0);
    he36_settings_init();
}

/* Serialize arbitrary page slices, including those crossing boundaries. */
bool wear_leveling_read(uint32_t addr, void *buf, uint32_t len)
{
    static const uint32_t end = EECONFIG_MAGIC_END;
    if (addr > WL_VIRTUAL_SIZE || len > WL_VIRTUAL_SIZE - addr || (len && !buf))
        return false;
    uint8_t *out = buf;
    while (len) {
        unsigned n = len;
        if (addr < FIRST) {
            if (n > FIRST - addr) n = FIRST - addr;
            memcpy(out, (const uint8_t *)&he36_globals + addr, n);
        } else if (addr < END) {
            const unsigned offset = (addr - FIRST) % BYTES;
            if (n > BYTES - offset) n = BYTES - offset;
            read_part((addr - FIRST) / BYTES, offset, out, n);
        } else {
            memcpy(out, (const uint8_t *)&end + (addr - END), n);
        }
        addr += n;
        out += n;
        len -= n;
    }
    return true;
}

/* All HMK edits target one field or one whole profile. Preflight the
 * complete edit before mutation so rejection cannot split a mapping. */
static bool edit(unsigned p, unsigned offset, const void *src, unsigned len)
{
    const unsigned first = offset / BLOCK, last = (offset + len - 1u) / BLOCK;
    const uint8_t *data = src;
    unsigned needed = 0, owned = 0;
    bool changed[BLOCKS];
    bool identical = true;
    for (unsigned i = first; i <= last; ++i) {
        const unsigned start = i * BLOCK;
        const unsigned n = BYTES - start < BLOCK ? BYTES - start : BLOCK;
        const unsigned lo = offset > start ? offset : start;
        const unsigned hi = offset + len < start + n ? offset + len : start + n;
        uint8_t tmp[BLOCK];
        read_part(p, start, tmp, n);
        if (memcmp(tmp + (lo - start), data + (lo - offset), hi - lo))
            identical = false;
        memcpy(tmp + (lo - start), data + (lo - offset), hi - lo);
        changed[i] = memcmp(tmp, base[p] + start, n) != 0;
        needed += changed[i];
        owned += index_map[p][i] != 0;
    }
    if (identical)
        return true;
    if (needed > available + owned) {
        full = true;
        return false;
    }
    for (unsigned i = first; i <= last; ++i)
        if (!changed[i])
            release_block(&index_map[p][i]);
    for (unsigned i = first; i <= last; ++i) {
        if (!changed[i]) continue;
        uint8_t *id = &index_map[p][i];
        const unsigned start = i * BLOCK;
        const unsigned n = BYTES - start < BLOCK ? BYTES - start : BLOCK;
        if (!*id) {
            *id = free_head;
            free_head = blocks[*id - 1u][0];
            --available;
            memcpy(blocks[*id - 1u], base[p] + start, n);
        }
        const unsigned lo = offset > start ? offset : start;
        const unsigned hi = offset + len < start + n ? offset + len : start + n;
        memcpy(blocks[*id - 1u] + (lo - start), data + (lo - offset), hi - lo);
    }
    if (p == he36_globals.current_profile)
        memmove((uint8_t *)&he36_current + offset, data, len);
    he36_settings_changed();
    return true;
}

bool wear_leveling_write(uint32_t addr, const void *buf, uint32_t len)
{
    if (addr > WL_VIRTUAL_SIZE || len > WL_VIRTUAL_SIZE - addr || (len && !buf))
        return false;
    if (!len) return true;
    if (addr < FIRST) {
        if (len > FIRST - addr) return false;
        uint8_t *dst = (uint8_t *)&he36_globals + addr;
        if (!memcmp(dst, buf, len)) return true;
        he36_global_t next = he36_globals;
        memcpy((uint8_t *)&next + addr, buf, len);
        if (next.current_profile >= NUM_PROFILES || next.last_non_default_profile >= NUM_PROFILES)
            return false;
        if (next.current_profile != he36_globals.current_profile)
            he36_read_profile(next.current_profile, &he36_current);
        he36_globals = next;
        he36_settings_changed();
        return true;
    }
    unsigned offset = (addr - FIRST) % BYTES;
    if (addr >= END || len > BYTES - offset) return false;
    return edit((addr - FIRST) / BYTES, offset, buf, len);
}
