#include <string.h>

#include "test_framework.h"
#include "wear_leveling.h"

void test_libhmk_ram_store(void)
{
    uint8_t input[4] = {0x12u, 0x34u, 0x56u, 0x78u};
    uint8_t output[4] = {0};
    uint8_t empty[4] = {0};

    wear_leveling_init();
    HE36_CHECK(wear_leveling_read(0u, empty, sizeof(empty)));
    for (unsigned i = 0; i < sizeof(empty); i++) {
        HE36_CHECK_EQ(empty[i], 0xFFu);
    }

    HE36_CHECK(wear_leveling_write(17u, input, sizeof(input)));
    HE36_CHECK(wear_leveling_read(17u, output, sizeof(output)));
    HE36_CHECK(memcmp(input, output, sizeof(input)) == 0);

    HE36_CHECK(!wear_leveling_read(WL_VIRTUAL_SIZE, output, 1u));
    HE36_CHECK(!wear_leveling_write(WL_VIRTUAL_SIZE - 1u, input, sizeof(input)));
    HE36_CHECK(!wear_leveling_read(0u, NULL, 1u));
    HE36_CHECK(!wear_leveling_write(0u, NULL, 1u));

    HE36_CHECK(wear_leveling_erase());
    HE36_CHECK(wear_leveling_read(17u, output, sizeof(output)));
    for (unsigned i = 0; i < sizeof(output); i++) {
        HE36_CHECK_EQ(output[i], 0xFFu);
    }
}
