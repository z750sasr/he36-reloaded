/*
 * HE36 Reloaded - freestanding string/memory primitives.
 *
 * The firmware links with -nostdlib, so these are the only implementations in
 * the image. They are deliberately small and byte-wise: the build keeps
 * -fno-builtin so GCC cannot turn a loop into a recursive call to itself.
 */
#include "he36_libc.h"

void *memcpy(void *dst, const void *src, size_t len)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;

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

    while (len-- != 0u) {
        *d++ = (unsigned char)value;
    }
    return dst;
}

int memcmp(const void *a, const void *b, size_t len)
{
    const unsigned char *pa = (const unsigned char *)a;
    const unsigned char *pb = (const unsigned char *)b;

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
