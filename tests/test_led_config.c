#include <string.h>

#include "test_framework.h"
#include "he36_led_config.h"

void test_led_config(void)
{
    uint8_t request[64] = {0u};
    uint8_t response[64] = {0u};
    uint8_t rgb[60] = {0u};

    he36_led_config_init(0u);
    HE36_CHECK(he36_led_config_get_keys(0u, 0u, 0u, 1u, rgb));
    HE36_CHECK_EQ(rgb[0], 24u);
    HE36_CHECK_EQ(rgb[1], 24u);
    HE36_CHECK_EQ(rgb[2], 24u);

    /* One-based RGB command payload; values are clamped to board channel cap. */
    request[0] = HE36_COMMAND_SET_LED_KEYS;
    request[1] = 2u;
    request[2] = 25u;
    request[3] = 2u;
    request[4] = 255u;
    request[5] = 7u;
    request[6] = 3u;
    request[7] = 1u;
    request[8] = 2u;
    HE36_CHECK(he36_led_config_process(request, response));
    HE36_CHECK_EQ(response[0], HE36_COMMAND_SET_LED_KEYS);
    HE36_CHECK_EQ(response[1], 0u);
    HE36_CHECK(he36_led_config_get_keys(2u, 0u, 25u, 2u, rgb));
    HE36_CHECK_EQ(rgb[0], HE36_LED_CHANNEL_CAP);
    HE36_CHECK_EQ(rgb[1], 7u);
    HE36_CHECK_EQ(rgb[2], 3u);
    HE36_CHECK_EQ(rgb[3], 1u);
    HE36_CHECK_EQ(rgb[4], 2u);
    HE36_CHECK_EQ(rgb[5], 0u);

    /* Profile-local state: a write to profile 2 cannot alter profile 0. */
    HE36_CHECK(he36_led_config_get_keys(0u, 0u, 25u, 2u, rgb));
    HE36_CHECK_EQ(rgb[0], 24u);
    HE36_CHECK_EQ(rgb[1], 24u);
    HE36_CHECK_EQ(rgb[2], 24u);

    request[0] = HE36_COMMAND_GET_LED_KEYS;
    request[1] = 2u;
    request[2] = 25u;
    request[3] = 2u;
    HE36_CHECK(he36_led_config_process(request, response));
    HE36_CHECK_EQ(response[1], 0u);
    HE36_CHECK_EQ(response[5], HE36_LED_CHANNEL_CAP);
    HE36_CHECK_EQ(response[6], 7u);
    HE36_CHECK_EQ(response[7], 3u);
    HE36_CHECK_EQ(response[8], 1u);

    request[0] = HE36_COMMAND_SET_LED_BAR;
    request[1] = 2u;
    request[2] = 4u;
    request[3] = 1u;
    request[4] = 9u;
    request[5] = 8u;
    request[6] = 7u;
    HE36_CHECK(he36_led_config_process(request, response));
    HE36_CHECK(he36_led_config_get_bar(2u, 0u, 4u, 1u, rgb));
    HE36_CHECK_EQ(rgb[0], 9u);
    HE36_CHECK_EQ(rgb[1], 8u);
    HE36_CHECK_EQ(rgb[2], 7u);

    /* Malformed commands fail closed and do not change palette data. */
    request[0] = HE36_COMMAND_SET_LED_KEYS;
    request[1] = 4u;
    request[2] = 35u;
    request[3] = 2u;
    memset(&request[4], 0, 6u);
    HE36_CHECK(he36_led_config_process(request, response));
    HE36_CHECK_EQ(response[1], 2u);
    HE36_CHECK(he36_led_config_get_keys(2u, 0u, 25u, 2u, rgb));
    HE36_CHECK_EQ(rgb[0], HE36_LED_CHANNEL_CAP);

    request[0] = 0x94u;
    HE36_CHECK(!he36_led_config_process(request, response));
    HE36_CHECK(!he36_led_config_set_keys(0u, 0u, 36u, 1u, rgb));
    HE36_CHECK(!he36_led_config_get_bar(0u, 0u, 5u, 1u, rgb));
    HE36_CHECK(!he36_led_config_set_keys(0u, 0u, 0u, 1u, NULL));

    /* The high nibble selects the Fn layer; unchanged keys inherit base. */
    HE36_CHECK(he36_led_config_get_keys(2u, 1u, 25u, 1u, rgb));
    HE36_CHECK_EQ(rgb[0], HE36_LED_CHANNEL_CAP);
    request[0] = HE36_COMMAND_SET_LED_KEYS;
    request[1] = 0x12u;
    request[2] = 25u;
    request[3] = 1u;
    request[4] = 5u;
    HE36_CHECK(he36_led_config_process(request, response));
    HE36_CHECK_EQ(response[1], 0u);
    HE36_CHECK_EQ(response[2], 0x12u);
    HE36_CHECK(he36_led_config_get_keys(2u, 1u, 25u, 2u, rgb));
    HE36_CHECK_EQ(rgb[0], 5u);
    HE36_CHECK_EQ(rgb[3], 1u);
    HE36_CHECK(he36_led_config_get_keys(2u, 2u, 25u, 1u, rgb));
    HE36_CHECK_EQ(rgb[0], HE36_LED_CHANNEL_CAP);
    HE36_CHECK(he36_led_config_get_keys(1u, 1u, 25u, 1u, rgb));
    HE36_CHECK_EQ(rgb[0], 24u);
    request[1] = 0x32u;
    HE36_CHECK(he36_led_config_process(request, response));
    HE36_CHECK_EQ(response[1], 2u);

    request[0] = HE36_COMMAND_MOUSE_SPEED;
    request[1] = 2u;
    request[2] = 1u;
    request[3] = HE36_MOUSE_SPEED_MAX;
    HE36_CHECK(he36_led_config_process(request, response));
    HE36_CHECK_EQ(response[1], 0u);
    HE36_CHECK_EQ(response[3], HE36_MOUSE_SPEED_MAX);
    HE36_CHECK_EQ(he36_mouse_speed(1u), 4u);
    request[3] = HE36_MOUSE_SPEED_MAX + 1u;
    HE36_CHECK(he36_led_config_process(request, response));
    HE36_CHECK_EQ(response[1], 2u);
    HE36_CHECK_EQ(he36_mouse_speed(2u), HE36_MOUSE_SPEED_MAX);
}
