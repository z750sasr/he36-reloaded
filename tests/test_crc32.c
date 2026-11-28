#include <string.h>

#include "he36_platform.h"
#include "test_framework.h"

void test_crc32(void)
{
    const char *vector = "123456789";

    HE36_CHECK_EQ(he36_crc32(vector, strlen(vector)), 0xCBF43926u);
    HE36_CHECK_EQ(he36_crc32("", 0), 0u);

    /* Incremental and one-shot must agree, including on empty chunks. */
    const char *text = "HE36 reloaded firmware image";
    uint32_t inc = 0xFFFFFFFFu;
    inc = he36_crc32_update(inc, text, 5);
    inc = he36_crc32_update(inc, text + 5, 0);
    inc = he36_crc32_update(inc, text + 5, strlen(text) - 5);
    HE36_CHECK_EQ(inc ^ 0xFFFFFFFFu, he36_crc32(text, strlen(text)));

    /* A single flipped bit must change the checksum. */
    char buf[16];
    memcpy(buf, "0123456789abcde", 16);
    uint32_t before = he36_crc32(buf, sizeof(buf));
    buf[7] ^= 0x01;
    HE36_CHECK(he36_crc32(buf, sizeof(buf)) != before);
}
