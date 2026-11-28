#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#define HE36_RECOVERY_HOST_TEST
#include "../foundation/recovery.c"

static uint32_t flash[(HE36_APP_CAPACITY + HE36_UPDATE_PAGE) / sizeof(uint32_t)];
static unsigned writes;
static bool fail_write;
static const uint32_t *const commit = flash + HE36_APP_CAPACITY / sizeof(uint32_t);

const uint32_t *application_words(void) { return flash; }
uint32_t he36_iwdg_timeout_ms(void) { return 8000u; }

int he36_recovery_flash_page(uint32_t address, const uint32_t *data)
{
    assert(address >= HE36_APP_START && address <= HE36_APP_COMMIT);
    assert(address % HE36_UPDATE_PAGE == 0);
    uint32_t *slot = flash + (address - HE36_APP_START) / sizeof(uint32_t);
    if (!data) {
        memset(slot, 0xFF, HE36_UPDATE_PAGE);
        return 0;
    }
    if (fail_write) {
        return -1;
    }
    memcpy(slot, data, HE36_UPDATE_PAGE);
    ++writes;
    return 0;
}

static void set_word(unsigned offset, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i) request[offset + i] = (uint8_t)(value >> (8 * i));
}

static uint8_t begin(unsigned length, uint32_t crc)
{
    request[0] = BEGIN;
    set_word(1, length);
    set_word(5, crc);
    return process();
}

static uint8_t write_chunk(unsigned offset, const uint8_t *data, unsigned count)
{
    request[0] = WRITE;
    request[5] = (uint8_t)count;
    set_word(1, offset);
    memcpy(request + 6, data, count);
    return process();
}

static void send_image(const uint32_t *source, unsigned length)
{
    for (unsigned offset = 0; offset < length;) {
        unsigned remaining = HE36_UPDATE_PAGE - offset % HE36_UPDATE_PAGE;
        unsigned count = remaining < 58 ? remaining : 58;
        if (count > length - offset) count = length - offset;
        assert(write_chunk(offset, (const uint8_t *)source + offset, count) == 0);
        offset += count;
    }
}

static void test_application(const char *path)
{
    request[0] = INFO;
    assert(process() == 0 && memcmp(reply + 2u, "HE36", 4u) == 0 && reply[6] == 1u);
    assert(reply[11] == CAP_RESTART && !reply[12]);
    assert((uint32_t)reply[7] + ((uint32_t)reply[8] << 8) +
           ((uint32_t)reply[9] << 16) + ((uint32_t)reply[10] << 24) == HE36_APP_CAPACITY);
    static uint32_t image[HE36_APP_CAPACITY / sizeof(uint32_t)];
    FILE *file = fopen(path, "rb");
    assert(file != NULL);
    const size_t length = fread(image, 1, sizeof(image), file);
    assert(!ferror(file) && fgetc(file) == EOF);
    fclose(file);
    fail_write = false;
    const uint32_t crc = he36_crc32(image, length);
    assert(begin(length, crc) == 0);
    send_image(image, length);
    request[0] = FINISH;
    assert(process() == 0 && commit[0] == UPDATE_MAGIC && commit[2] == crc);
    assert(memcmp(flash, image, length) == 0);
    printf("Foundation recovery accepted the %zu-byte build artifact\n", length);
}

int main(int argc, char **argv)
{
    uint32_t image[131] = {0x080002B7u, 0x30028293u, 0x28067u, HE36_APP_FORMAT,
                          HE36_APP_START, [16] = 0x20007E00u};
    const uint32_t crc = he36_crc32(image, sizeof(image));
    memset(flash, 0xFF, sizeof(flash));
    request[0] = RESTART;
    assert(process() == 3);
    assert(begin(HE36_APP_CAPACITY + 4, crc) == 1);
    assert(begin(sizeof(image), crc) == 0);
    assert(write_chunk(4, (const uint8_t *)image, 4) == 1);
    assert(write_chunk(0, (const uint8_t *)image, 4) == 0);
    request[0] = FINISH;
    assert(process() == 3 && commit[0] == UINT32_MAX);
    assert(begin(sizeof(image), crc ^ 1u) == 0);
    send_image(image, sizeof(image));
    request[0] = FINISH;
    assert(process() == 3 && commit[0] == UINT32_MAX);
    assert(begin(sizeof(image), crc) == 0);
    send_image(image, sizeof(image));
    request[0] = FINISH;
    assert(process() == 0 && commit[0] == UPDATE_MAGIC && commit[2] == crc);
    assert(memcmp(flash, image, sizeof(image)) == 0 && writes == 7);
    request[0] = INFO;
    assert(process() == 0 && reply[11] == CAP_RESTART && reply[12] == 1u);
    request[0] = RESTART;
    assert(process() == 0);
    assert(begin(sizeof(image), crc) == 0 && commit[0] == UINT32_MAX);
    request[0] = RESTART;
    assert(process() == 3);
    fail_write = true;
    for (unsigned offset = 0; offset < 232; offset += 58)
        assert(write_chunk(offset, (const uint8_t *)image + offset, 58) == 0);
    assert(write_chunk(232, (const uint8_t *)image + 232, 24) == 2);
    request[0] = FINISH;
    assert(process() == 3 && commit[0] == UINT32_MAX);
    puts("Foundation recovery transfer checks passed");
    if (argc > 1) {
        test_application(argv[1]);
    }
    return 0;
}
