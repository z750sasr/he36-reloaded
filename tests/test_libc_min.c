#include "test_framework.h"

/* Use separate names so the host CRT and Zig's built-ins cannot substitute
 * their own implementations for the firmware functions under test. */
#define memcpy firmware_memcpy
#define memmove firmware_memmove
#define memset firmware_memset
#define memcmp firmware_memcmp
#define strlen firmware_strlen
#define strcmp firmware_strcmp
#define abs firmware_abs
#include "../platform/ch32v305/libc_min.c"

void test_libc_min(void);
void test_libc_min(void)
{
    _Alignas(4) unsigned char source[76];
    _Alignas(4) unsigned char dest[76];
    for (unsigned i = 0; i < sizeof(source); ++i)
        source[i] = (unsigned char)(i * 37u);

    for (size_t a = 0; a < 4; ++a) {
        for (size_t b = 0; b < 4; ++b) {
            for (size_t length = 0; length <= 64; ++length) {
                HE36_CHECK(firmware_memset(dest, -1, sizeof(dest)) == dest);
                HE36_CHECK(firmware_memcpy(dest + b + 4, source + a, length) == dest + b + 4);
                HE36_CHECK_EQ(firmware_memcmp(dest + b + 4, source + a, length), 0);
                for (size_t index = 0; index < sizeof(dest); ++index) {
                    const unsigned char expected = index >= b + 4 && index < b + 4 + length
                        ? source[a + index - b - 4] : 255u;
                    HE36_CHECK_EQ(dest[index], expected);
                }
                if (length != 0) {
                    dest[b + 3 + length] ^= 0x80u;
                    const int expected = (int)dest[b + 3 + length] - (int)source[a + length - 1];
                    HE36_CHECK_EQ(firmware_memcmp(dest + b + 4, source + a, length), expected);
                }

                firmware_memset(dest, 0xA5, sizeof(dest));
                HE36_CHECK(firmware_memset(dest + b + 4, 0x137, length) == dest + b + 4);
                for (size_t index = 0; index < sizeof(dest); ++index)
                    HE36_CHECK_EQ(dest[index], index >= b + 4 && index < b + 4 + length ? 0x37u : 0xA5u);
            }
        }
    }
    for (size_t i = 0; i < 8; ++i) {
        for (size_t j = 0; j < 8; ++j) {
            for (size_t length = 0; length <= 64; ++length) {
                firmware_memcpy(dest, source, sizeof(dest));
                HE36_CHECK(firmware_memmove(dest + i, dest + j, length) == dest + i);
                for (size_t k = 0; k < sizeof(dest); ++k)
                    HE36_CHECK_EQ(dest[k], source[k >= i && k < i + length ? j + k - i : k]);
            }
        }
    }
}
