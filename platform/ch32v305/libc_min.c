/*
 * HE36 Reloaded - freestanding string/memory primitives.
 *
 * The firmware links with -nostdlib, so these are the only implementations in
 * the image. The build keeps
 * -fno-builtin so GCC cannot turn a loop into a recursive call to itself.
 */
#include "he36_libc.h"
#include <stdint.h>

#if !defined(HE36_RECOVERY_IMAGE)
/* Character buffers may have any effective type. GCC/Clang must allow these
 * aligned word accesses to alias both typed objects and byte arrays. */
typedef uint32_t alias_word_t __attribute__((may_alias));
#endif

void *memcpy(void *dst, const void *src, size_t len)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;

#if !defined(HE36_RECOVERY_IMAGE)
    if ((((uintptr_t)d | (uintptr_t)s) & 3u) == 0u) {
        while (len >= sizeof(alias_word_t)) {
            *(alias_word_t *)d = *(const alias_word_t *)s;
            d += sizeof(alias_word_t);
            s += sizeof(alias_word_t);
            len -= sizeof(alias_word_t);
        }
    }
#endif
    while (len-- != 0u) {
        *d++ = *s++;
    }
    return dst;
}

void *memmove(void *dst, const void *src, size_t len)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;

    if (d == s || len == 0u) {
        return dst;
    }
    if (d < s) {
        while (len-- != 0u) {
            *d++ = *s++;
        }
    } else {
        d += len;
        s += len;
        while (len-- != 0u) {
            *--d = *--s;
        }
    }
    return dst;
}

void *memset(void *dst, int value, size_t len)
{
    unsigned char *d = (unsigned char *)dst;

#if !defined(HE36_RECOVERY_IMAGE)
    if (len >= sizeof(alias_word_t) && ((uintptr_t)d & 3u) == 0u) {
        const uint32_t pattern = (uint32_t)(unsigned char)value * UINT32_C(0x01010101);
        do {
            *(alias_word_t *)d = pattern;
            d += sizeof(alias_word_t);
            len -= sizeof(alias_word_t);
        } while (len >= sizeof(alias_word_t));
    }
#endif
    while (len-- != 0u) {
        *d++ = (unsigned char)value;
    }
    return dst;
}

int memcmp(const void *a, const void *b, size_t len)
{
    const unsigned char *pa = (const unsigned char *)a;
    const unsigned char *pb = (const unsigned char *)b;

#if !defined(HE36_RECOVERY_IMAGE)
    if ((((uintptr_t)pa | (uintptr_t)pb) & 3u) == 0u) {
        while (len >= sizeof(alias_word_t) &&
               *(const alias_word_t *)pa == *(const alias_word_t *)pb) {
            pa += sizeof(alias_word_t);
            pb += sizeof(alias_word_t);
            len -= sizeof(alias_word_t);
        }
    }
#endif
    /* The first different byte, not the native word order, sets the sign. */
    while (len-- != 0u) {
        if (*pa != *pb) {
            return (int)*pa - (int)*pb;
        }
        pa++;
        pb++;
    }
    return 0;
}

size_t strlen(const char *s)
{
    size_t n = 0u;
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

int strcmp(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

int abs(int value)
{
    return (value < 0) ? -value : value;
}
