/*
 * HE36 Reloaded - SRAM-backed libhmk configuration.
 *
 * The opt-in settings journal loads into the same cache at boot. Writes update
 * the live cache and mark the journal dirty. Only a Save command writes flash.
 */
#include "wear_leveling.h"

#ifdef HE36_PERSISTENT_SETTINGS
#include "he36_settings.h"
#endif

#ifndef HE36_SEVEN_PROFILES
uint8_t wl_cache[WL_VIRTUAL_SIZE];

static bool range_ok(uint32_t addr, uint32_t len)
{
    return addr <= WL_VIRTUAL_SIZE && len <= WL_VIRTUAL_SIZE - addr;
}

void wear_leveling_init(void)
{
    memset(wl_cache, 0xFF, sizeof(wl_cache));
#ifdef HE36_PERSISTENT_SETTINGS
    he36_settings_init();
#endif
}

bool wear_leveling_erase(void)
{
#ifdef HE36_PERSISTENT_SETTINGS
    he36_settings_config_changed(0, sizeof(wl_cache));
#endif
    memset(wl_cache, 0xFF, sizeof(wl_cache));
    return true;
}

bool wear_leveling_read(uint32_t addr, void *buf, uint32_t len)
{
    if (!range_ok(addr, len) || (len != 0u && buf == NULL)) {
        return false;
    }
    if (len != 0u) {
        memcpy(buf, wl_cache + addr, len);
    }
    return true;
}

bool wear_leveling_write(uint32_t addr, const void *buf, uint32_t len)
{
    if (!range_ok(addr, len) || (len != 0u && buf == NULL)) {
        return false;
    }
    if (len != 0u) {
#ifdef HE36_PERSISTENT_SETTINGS
        if (memcmp(wl_cache + addr, buf, len) != 0) {
            he36_settings_config_changed(addr, len);
        }
#endif
        memmove(wl_cache + addr, buf, len);
    }
    return true;
}

#endif
