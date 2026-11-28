/*
 * HE36 Reloaded - freestanding C library subset provided by libc_min.c.
 *
 * Declared in one header so the implementations keep prototypes (and therefore
 * stay visible to -Wmissing-prototypes), and so the rest of the firmware can
 * rely on them without pulling in newlib.
 */
#ifndef HE36_LIBC_H
#define HE36_LIBC_H

#include <stddef.h>

void *memcpy(void *dst, const void *src, size_t len);
void *memmove(void *dst, const void *src, size_t len);
void *memset(void *dst, int value, size_t len);
int   memcmp(const void *a, const void *b, size_t len);
size_t strlen(const char *s);
int   strcmp(const char *a, const char *b);

/* libhmk's gamepad path (xinput.c, usqrt.h) calls abs(); there is no libc here. */
int   abs(int value);

#endif /* HE36_LIBC_H */
