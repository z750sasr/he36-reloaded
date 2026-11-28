/* Minimal wear-leveling API shim for the host test of the HE36 RAM backend. */
#ifndef HE36_LIBHMK_HOST_WEAR_LEVELING_H
#define HE36_LIBHMK_HOST_WEAR_LEVELING_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

#define WL_VIRTUAL_SIZE 8192u

extern uint8_t wl_cache[WL_VIRTUAL_SIZE];
void wear_leveling_init(void);
bool wear_leveling_erase(void);
bool wear_leveling_read(uint32_t addr, void *buf, uint32_t len);
bool wear_leveling_write(uint32_t addr, const void *buf, uint32_t len);

#endif /* HE36_LIBHMK_HOST_WEAR_LEVELING_H */
