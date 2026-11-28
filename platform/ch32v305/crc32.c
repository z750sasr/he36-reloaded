/*
 * HE36 Reloaded - CRC-32 (reflected, polynomial 0xEDB88320) used to tag build
 * artefacts and configuration records. Bitwise on purpose: 8 bytes of code and
 * no 1 KiB table competing with the scan buffers.
 */
#include "he36_platform.h"

uint32_t he36_crc32_update(uint32_t crc, const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;

    while (len-- != 0u) {
        crc ^= *p++;
        for (unsigned bit = 0; bit < 8u; bit++) {
            uint32_t mask = (uint32_t)0u - (crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return crc;
}

uint32_t he36_crc32(const void *data, size_t len)
{
    return he36_crc32_update(0xFFFFFFFFu, data, len) ^ 0xFFFFFFFFu;
}
