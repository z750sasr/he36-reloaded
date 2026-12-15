#undef NDEBUG
#include <assert.h>
#include <stdio.h>

#include "advanced_keys.h"
#include "deferred_actions.h"
#include "device/usbd_pvt.h"
#include "eeconfig.h"
#include "hardware/hardware.h"
#include "hid.h"
#include "keycodes.h"
#include "layout.h"
#include "matrix.h"
#include "tusb.h"
#include "usb_descriptors.h"
#include "xinput.h"
#include "lib/usqrt.h"

static eeconfig_t config;
const eeconfig_t *eeconfig = &config;
const eeconfig_profile_t *he36_saved_fifth_profile;
bool he36_input_suppressed;
static uint16_t raw[NUM_KEYS];
static uint32_t now;
static bool calibrating;
static bool connected;
static bool busy;
static hid_nkro_kb_report_t keyboard;
static hid_mouse_report_t mouse;
static uint16_t consumer, system_usage;
static xinput_report_t gamepad;
static const void *gamepad_buffer;
static unsigned keyboard_packets, mouse_packets, gamepad_packets;

uint32_t timer_read(void) { return calibrating ? ++now : now; }
uint16_t analog_read(uint8_t key) {
#ifdef MATRIX_INVERT_ADC_VALUES
    return ADC_MAX_VALUE - raw[key];
#else
    return raw[key];
#endif
}
void analog_task(void) {}
void board_enter_bootloader(void) { assert(false); }
uint8_t he36_mouse_speed(uint8_t profile) { (void)profile; return 2; }
bool command_enqueue(const uint8_t *buffer, uint16_t size)
{ (void)buffer; (void)size; return false; }

bool wear_leveling_write(uint32_t address, const void *data, uint32_t size)
{
    assert(address + size <= sizeof(config));
    memcpy((uint8_t *)&config + address, data, size);
    return true;
}

bool tud_mounted(void) { return connected; }
bool tud_suspended(void) { return false; }
bool tud_hid_n_ready(uint8_t instance) { (void)instance; return connected && !busy; }
bool tud_hid_n_report(uint8_t instance, uint8_t id, const void *report, uint16_t size)
{
    assert(connected && !busy);
    if (instance == USB_ITF_KEYBOARD) {
        assert(!id && size == sizeof(keyboard));
        memcpy(&keyboard, report, size);
        ++keyboard_packets;
    } else {
        assert(instance == USB_ITF_HID);
        switch (id) {
        case REPORT_ID_SYSTEM_CONTROL:
            assert(size == sizeof(system_usage));
            memcpy(&system_usage, report, size);
            break;
        case REPORT_ID_CONSUMER_CONTROL:
            assert(size == sizeof(consumer));
            memcpy(&consumer, report, size);
            break;
        case REPORT_ID_MOUSE:
            assert(size == sizeof(mouse));
            memcpy(&mouse, report, size);
            ++mouse_packets;
            break;
        default: assert(false);
        }
    }
    return true;
}

bool usbd_open_edpt_pair(uint8_t port, const uint8_t *descriptors, uint8_t count,
                         uint8_t type, uint8_t *out, uint8_t *in)
{
    (void)descriptors;
    assert(port == 0 && count == 2 && type == TUSB_XFER_INTERRUPT);
    *out = 4;
    *in = 0x84;
    return true;
}
bool usbd_edpt_busy(uint8_t port, uint8_t endpoint)
{ assert(port == 0 && endpoint == 0x84); return busy; }
bool usbd_edpt_claim(uint8_t port, uint8_t endpoint)
{ return !usbd_edpt_busy(port, endpoint); }
bool usbd_edpt_release(uint8_t port, uint8_t endpoint)
{ return !usbd_edpt_busy(port, endpoint); }
bool usbd_edpt_xfer(uint8_t port, uint8_t endpoint, uint8_t *data, uint16_t size)
{
    assert(!usbd_edpt_busy(port, endpoint) && size == sizeof(gamepad));
    memcpy(&gamepad, data, size);
    gamepad_buffer = data;
    ++gamepad_packets;
    return true;
}

static const usbd_class_driver_t *driver(void)
{
    uint8_t count = 0;
    const usbd_class_driver_t *xinput = usbd_app_driver_get_cb(&count);
    assert(count == 1);
    return xinput;
}

static void attach(void)
{
    const uint8_t descriptor[] = {
        9, TUSB_DESC_INTERFACE, 0, 0, 2, TUSB_CLASS_VENDOR_SPECIFIC,
        XINPUT_SUBCLASS_DEFAULT, XINPUT_PROTOCOL_DEFAULT, 0,
        16, HID_DESC_TYPE_HID, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        7, TUSB_DESC_ENDPOINT, 0x84, TUSB_XFER_INTERRUPT, 32, 0, 1,
        7, TUSB_DESC_ENDPOINT, 4, TUSB_XFER_INTERRUPT, 32, 0, 1,
    };
    connected = true;
    hid_reset_reports(); /* Application tud_mount_cb uses this hook. */
    assert(driver()->open(0, (const tusb_desc_interface_t *)descriptor,
                          sizeof(descriptor)) == sizeof(descriptor));
}

static void run(void)
{
    ++now;
    layout_task();
    xinput_task();
}

static void set_key(unsigned key, bool held)
{
    key_matrix[key].is_pressed = held;
    key_matrix[key].distance = held ? 165 : 0;
}

static void sample(unsigned key, bool held)
{
    set_key(key, held);
    run();
}

static bool has_key(uint8_t code)
{
    const uint16_t usage = keycode_to_hid[code];
    return (keyboard.bitmap[usage / 8] & (1u << (usage & 7u))) != 0;
}

static void begin_case(void)
{
    memset(key_matrix, 0, sizeof(key_matrix));
    layout_release_inputs();
    memset(&config, 0, sizeof(config));
    for (unsigned p = 0; p < NUM_PROFILES; ++p) {
        eeconfig_profile_t *profile = &config.profiles[p];
        profile->tick_rate = 1;
        profile->gamepad_options = (gamepad_options_t)DEFAULT_GAMEPAD_OPTIONS;
        for (unsigned key = 0; key < NUM_KEYS; ++key)
            profile->actuation_map[key].actuation_point = 80;
    }
    config.calibration.initial_rest_value = 1000;
    config.calibration.initial_bottom_out_threshold = 1000;
    for (unsigned key = 0; key < NUM_KEYS; ++key)
        raw[key] = 1000;
    hid_init();
    xinput_init();
    layout_init();
    attach();
    for (unsigned i = 0; i < 4; ++i)
        run();
}

static bool button_held(uint8_t code)
{
    if (code >= KC_LEFT_CTRL && code <= KC_RIGHT_GUI)
        return (keyboard.modifiers & keycode_to_hid[code]) != 0;
    if (code >= SP_MOUSE_BUTTON_1 && code <= SP_MOUSE_BUTTON_5)
        return (mouse.buttons & keycode_to_hid[code]) != 0;
    return has_key(code);
}

static void test_shared_hid(void)
{
    const uint8_t codes[] = {
        KC_A, KC_LEFT_CTRL, KC_LEFT_SHIFT, KC_LEFT_ALT, KC_LEFT_GUI,
        KC_RIGHT_CTRL, KC_RIGHT_SHIFT, KC_RIGHT_ALT, KC_RIGHT_GUI,
        SP_MOUSE_BUTTON_1, SP_MOUSE_BUTTON_2, SP_MOUSE_BUTTON_3,
        SP_MOUSE_BUTTON_4, SP_MOUSE_BUTTON_5,
    };
    for (unsigned type = 0; type < sizeof(codes); ++type) {
        for (unsigned release_first = 0; release_first < 2; ++release_first) {
            begin_case();
            const uint8_t code = codes[type];
            config.profiles[0].keymap[0][0] = config.profiles[0].keymap[0][1] = code;
            sample(0, true);
            assert(button_held(code));
            unsigned packets = keyboard_packets + mouse_packets;
            sample(1, true);
            assert(button_held(code) && keyboard_packets + mouse_packets == packets);
            sample(release_first, false);
            assert(button_held(code) && keyboard_packets + mouse_packets == packets);
            sample(release_first ^ 1u, false);
            assert(!button_held(code) && keyboard_packets + mouse_packets == packets + 1);
        }
    }

    begin_case();
    for (unsigned key = 0; key < 3; ++key) {
        config.profiles[0].keymap[0][key] = KC_A;
        sample(key, true);
    }
    layout_register(0, KC_A); /* Reacquire from the same owner. */
    layout_unregister(5, KC_A); /* Another owner cannot release it. */
    layout_unregister(0, KC_B); /* Nor can a stale mismatched release. */
    sample(1, false);
    layout_unregister(1, KC_A);
    sample(0, false);
    assert(has_key(KC_A));
    sample(2, false);
    assert(!has_key(KC_A));

    begin_case();
    for (unsigned key = 0; key < 7; ++key) {
        config.profiles[0].keymap[0][key] = KC_A + key;
        sample(key, true);
    }
    assert(keyboard.keycodes[0] == keycode_to_hid[KC_B] && has_key(KC_A));
    sample(6, false);
    assert(keyboard.keycodes[0] == keycode_to_hid[KC_A]);
    sample(5, false);
    assert(keyboard.keycodes[5] == 0);
}

static void test_single_usage_reports(void)
{
    const uint8_t pairs[][2] = {
        {KC_AUDIO_VOL_UP, KC_AUDIO_MUTE},
        {KC_SYSTEM_SLEEP, KC_SYSTEM_WAKE},
    };
    for (unsigned type = 0; type < 2; ++type) {
        begin_case();
        uint16_t *value = type == 0 ? &consumer : &system_usage;
        const uint8_t a = pairs[type][0], b = pairs[type][1];
        config.profiles[0].keymap[0][0] = config.profiles[0].keymap[0][1] = a;
        config.profiles[0].keymap[0][2] = b;
        sample(0, true);
        sample(2, true);
        sample(1, true);
        assert(*value == keycode_to_hid[b]);
        sample(0, false);
        assert(*value == keycode_to_hid[b]);
        sample(2, false);
        assert(*value == keycode_to_hid[a]);
        sample(1, false);
        assert(*value == 0);
    }
}

static void test_gamepad(void)
{
    for (unsigned release_first = 0; release_first < 2; ++release_first) {
        begin_case();
        config.options.xinput_enabled = true;
        config.profiles[0].gamepad_buttons[0] =
            config.profiles[0].gamepad_buttons[1] = GP_BUTTON_A;
        run();
        sample(0, true);
        unsigned packets = gamepad_packets;
        sample(1, true);
        sample(release_first, false);
        assert(gamepad.buttons == XINPUT_BUTTON_A && gamepad_packets == packets);
        sample(release_first ^ 1u, false);
        assert(gamepad.buttons == 0 && gamepad_packets == packets + 1);
    }

    config.profiles[0].gamepad_buttons[2] = GP_BUTTON_LT;
    config.profiles[0].gamepad_buttons[3] = GP_BUTTON_LT;
    config.profiles[0].gamepad_buttons[5] = GP_BUTTON_RT;
    key_matrix[2].distance = 80;
    key_matrix[3].distance = 180;
    run();
    const unsigned high = gamepad.lz;
    key_matrix[5].distance = 210;
    run();
    const unsigned right = gamepad.rz;
    assert(right > 0 && gamepad.lz == high);
    key_matrix[3].distance = 0;
    run();
    assert(gamepad.lz > 0 && gamepad.lz < high && gamepad.rz == right);
    const unsigned left = gamepad.lz;
    config.profiles[0].keymap[0][4] = MO(1);
    sample(0, true);
    assert(gamepad.buttons == XINPUT_BUTTON_A && gamepad.lz == left && gamepad.rz == right);
    sample(4, true);
    run();
    assert(gamepad.buttons == XINPUT_BUTTON_A && gamepad.lz == 0 && gamepad.rz == 0);
    sample(0, false);
    assert(gamepad.buttons == 0);
    sample(4, false);
    config.profiles[1].gamepad_buttons[0] = GP_BUTTON_B;
    sample(0, true);
    assert(gamepad.buttons == XINPUT_BUTTON_A);
    assert(layout_set_profile(1));
    run();
    assert(gamepad.buttons == 0);
    sample(0, false);
    sample(0, true);
    assert(gamepad.buttons == XINPUT_BUTTON_B);
}

static void test_press_time_binding(void)
{
    begin_case();
    config.profiles[0].keymap[0][0] = KC_A;
    config.profiles[0].keymap[0][1] = MO(1);
    config.profiles[0].keymap[1][0] = KC_B;
    config.profiles[1].keymap[0][0] = KC_C;
    sample(0, true);
    sample(1, true);
    assert(has_key(KC_A) && !has_key(KC_B));
    sample(0, false);
    assert(!has_key(KC_A) && !has_key(KC_B));
    sample(0, true);
    assert(has_key(KC_B));
    assert(layout_set_profile(1));
    run();
    assert(!has_key(KC_B) && !has_key(KC_C) && layout_get_current_layer() == 0);
    key_matrix[0].is_pressed = false; /* New threshold releases above rest. */
    run();
    sample(0, true);
    assert(!has_key(KC_C));
    sample(0, false);
    sample(0, true);
    assert(has_key(KC_C));
}

static void test_virtual_inputs(void)
{
    begin_case();
    eeconfig_profile_t *profile = &config.profiles[0];
    config.options.xinput_enabled = true;
    profile->gamepad_buttons[1] = GP_BUTTON_A;
    profile->keymap[0][0] = KC_A;
    profile->advanced_keys[0] = (advanced_key_t){.type = AK_TYPE_MACRO, .key = 1,
                                               .macro = {.head = 0}};
    profile->macros[0] = (macro_node_t){.action = MACRO_ACTION_PRESS, .keycode = KC_A, .next = 1};
    profile->macros[1] = (macro_node_t){.action = MACRO_ACTION_TAP, .keycode = KC_A,
                                       .next = MACRO_NODE_NONE};
    layout_load_advanced_keys();
    sample(0, true);
    sample(1, true);
    assert(gamepad.buttons == XINPUT_BUTTON_A);
    run();
    run(); /* Macro's tap expires while its persistent A remains active. */
    sample(0, false);
    assert(has_key(KC_A));
    sample(1, false);
    assert(!has_key(KC_A) && gamepad.buttons == 0);
    sample(0, true);
    sample(1, true);
    sample(1, false);
    assert(has_key(KC_A));
    sample(0, false);

    begin_case();
    profile->keymap[0][0] = KC_A;
    profile->advanced_keys[0] = (advanced_key_t){.type = AK_TYPE_TAP_HOLD, .key = 1,
        .tap_hold = {.tapping_term = 8, .tap_keycode = KC_A, .hold_keycode = KC_LEFT_SHIFT}};
    layout_load_advanced_keys();
    sample(0, true);
    sample(1, true);
    sample(1, false);
    for (unsigned i = 0; i < 4; ++i)
        run();
    assert(has_key(KC_A));
    sample(0, false);
    assert(!has_key(KC_A));

    begin_case();
    profile->advanced_keys[0] = (advanced_key_t){.type = AK_TYPE_DYNAMIC_KEYSTROKE, .key = 0,
        .dynamic_keystroke = {.bottom_out_point = 250, .keycodes = {KC_A, KC_A},
            .bitmap = {DKS_ACTION_PRESS | (DKS_ACTION_RELEASE << 6),
                       DKS_ACTION_PRESS | (DKS_ACTION_RELEASE << 6)}}};
    layout_load_advanced_keys();
    sample(0, true);
    run();
    run();
    assert(has_key(KC_A));
    sample(0, false);
    assert(!has_key(KC_A));
    sample(0, true);
    assert(layout_set_profile(1)); /* Cancel the still-pending presses. */
    run();
    run();
    assert(!has_key(KC_A));

    begin_case();
    profile->advanced_keys[0] = (advanced_key_t){.type = AK_TYPE_DYNAMIC_KEYSTROKE, .key = 0,
        .dynamic_keystroke = {.bottom_out_point = 250, .keycodes = {KC_A},
            .bitmap = {DKS_ACTION_PRESS | (DKS_ACTION_RELEASE << 6)}}};
    layout_load_advanced_keys();
    sample(0, true);
    sample(0, false); /* The press is still queued. */
    run();
    assert(!has_key(KC_A));
}

static void test_rapid_trigger(void)
{
    begin_case();
    eeconfig_profile_t *profile = &config.profiles[0];
    profile->keymap[0][0] = profile->keymap[0][1] = KC_A;
    profile->actuation_map[1] = (actuation_t){
        .actuation_point = 80, .rt_up = 10, .rt_down = 10, .continuous = true,
    };
    calibrating = true;
    matrix_init();
    calibrating = false;
    sample(0, true);
    const uint16_t sequence[] = {1900, 1500, 1900, 1000};
    const bool pressed[] = {true, false, true, false};
    const unsigned packets = keyboard_packets;
    for (unsigned step = 0; step < 4; ++step) {
        raw[1] = sequence[step];
        for (unsigned i = 0; i < 45; ++i) {
            matrix_scan_bank(1, 1);
            run();
        }
        assert(key_matrix[1].is_pressed == pressed[step]);
        assert(has_key(KC_A) && keyboard_packets == packets);
    }
    sample(0, false);
    assert(!has_key(KC_A));
}

static void test_reconnect_and_fault(void)
{
    begin_case();
    config.options.xinput_enabled = true;
    config.profiles[0].keymap[0][0] = KC_A;
    config.profiles[0].keymap[0][1] = SP_MOUSE_BUTTON_1;
    config.profiles[0].gamepad_buttons[0] = GP_BUTTON_A;
    run();
    sample(0, true);
    sample(1, true);
    assert(has_key(KC_A) && mouse.buttons && gamepad.buttons);
    const unsigned packets = keyboard_packets;
    const unsigned gamepad_before = gamepad_packets;
    connected = false;
    driver()->reset(0);
    sample(1, false);
    attach();
    for (unsigned i = 0; i < 4; ++i)
        run();
    assert(has_key(KC_A) && !mouse.buttons && gamepad.buttons);
    assert(keyboard_packets == packets + 1 && gamepad_packets == gamepad_before + 1);

    sample(1, true);
    busy = true;
    layout_input_fault();
    run();
    assert(has_key(KC_A) && mouse.buttons && gamepad.buttons);
    assert(memcmp(gamepad_buffer, &gamepad, sizeof(gamepad)) == 0);
    busy = false;
    run();
    run();
    assert(!has_key(KC_A) && !mouse.buttons && !gamepad.buttons);
    sample(0, false);
    sample(0, true);
    assert(!has_key(KC_A) && !gamepad.buttons);
}

/* Reference arithmetic from the stage before GP-01. Keep the full
 * normalization and circular path even for cardinal vectors. */
static unsigned reference_curve(unsigned value, const uint8_t curve[4][2])
{
    if (value > curve[3][0])
        return 255u;
    if (value <= curve[0][0])
        return 0u;
    unsigned i = 0;
    while (curve[i + 1][0] < value)
        ++i;
    return curve[i][1] + ((int)curve[i + 1][1] - curve[i][1]) *
        ((int)value - curve[i][0]) / ((int)curve[i + 1][0] - curve[i][0]);
}

static void reference_stick(unsigned x, unsigned y, const gamepad_options_t *options,
                            unsigned *out_x, unsigned *out_y)
{
    unsigned ax = x, ay = y;
    const unsigned magnitude = usqrt32(x * x + y * y);
    if (magnitude) {
        const unsigned mx = x > y ? 255u : x * 255u / y;
        const unsigned my = y > x ? 255u : y * 255u / x;
        const unsigned normalized = magnitude * 255u / usqrt32(mx * mx + my * my);
        const unsigned curved = reference_curve(normalized, options->analog_curve);
        if (normalized > options->analog_curve[3][0]) {
            ax = x ? 255u : 0u;
            ay = y ? 255u : 0u;
        } else {
            ax = mx * curved / 255u;
            ay = my * curved / 255u;
        }
    }
    *out_x = options->square_joystick ? ax : ax * usqrt16(65025u - (ay * ay >> 1)) / 255u;
    *out_y = options->square_joystick ? ay : ay * usqrt16(65025u - (ax * ax >> 1)) / 255u;
}

static void analog_scan(uint8_t nx, uint8_t px, uint8_t ny, uint8_t py)
{
    const uint8_t values[] = {nx, px, ny, py};
    xinput_begin_scan();
    for (unsigned i = 0; i < 4; ++i) {
        key_matrix[i].distance = values[i];
        xinput_process(i, true);
    }
    xinput_task();
}

static void test_gamepad_analog(void)
{
    begin_case();
    eeconfig_profile_t *const profile = &config.profiles[0];
    gamepad_options_t *const options = &profile->gamepad_options;
    profile->gamepad_buttons[0] = GP_BUTTON_LS_LEFT;
    profile->gamepad_buttons[1] = GP_BUTTON_LS_RIGHT;
    profile->gamepad_buttons[2] = GP_BUTTON_LS_DOWN;
    profile->gamepad_buttons[3] = GP_BUTTON_LS_UP;
    const uint8_t curve[4][2] = {{12, 0}, {72, 172}, {181, 138}, {228, 219}};
    memcpy(options->analog_curve, curve, sizeof(curve));
    for (unsigned mode = 0; mode < 5; ++mode) {
        const uint8_t linear[4][2] = {{0, 0}, {85, 85}, {170, 170}, {255, 255}};
        memcpy(options->analog_curve, mode == 4 ? linear : curve, sizeof(curve));
        options->square_joystick = mode & 1u;
        options->snappy_joystick = mode & 2u;
        for (unsigned x = 0; x <= 255; ++x) {
            for (unsigned y = 0; y <= 255; ++y) {
                unsigned ax, ay;
                reference_stick(x, y, options, &ax, &ay);
                const bool right = x & 1u;
                const bool up = y & 1u;
                analog_scan(right ? 0 : x, right ? x : 0,
                            up ? 0 : y, up ? y : 0);
                assert(gamepad.joysticks[0] == (right ? (int)ax : -(int)ax) * 128);
                assert(gamepad.joysticks[1] == (up ? (int)ay : -(int)ay) * 128);
            }
        }
    }
    memcpy(options->analog_curve, curve, sizeof(curve));
    options->snappy_joystick = true;
    options->square_joystick = true;

    analog_scan(80, 80, 0, 0);
    assert(gamepad.joysticks[0] < 0); /* Snappy ties retain the negative direction. */
    options->snappy_joystick = false;
    analog_scan(80, 80, 0, 0);
    assert(!gamepad.joysticks[0]);
    analog_scan(0, 80, 0, 0);
    const unsigned previous = gamepad_packets;
    const int16_t last_x = gamepad.joysticks[0];
    busy = true;
    analog_scan(0, 90, 0, 0);
    analog_scan(0, 100, 0, 0);
    assert(gamepad_packets == previous && gamepad.joysticks[0] == last_x);
    busy = false;
    xinput_task();
    assert(gamepad_packets == previous + 1 &&
           gamepad.joysticks[0] == (int)reference_curve(100, curve) * 128);
    xinput_task();
    assert(gamepad_packets == previous + 1);
    assert(driver()->xfer_cb(0, 0x84, XFER_RESULT_FAILED, 0));
    xinput_task();
    assert(gamepad_packets == previous + 2);

    options->analog_curve[1][1] = 111;
    analog_scan(0, 100, 0, 0);
    assert(gamepad.joysticks[0] == (int)reference_curve(100, options->analog_curve) * 128);
    he36_input_suppressed = true;
    xinput_task();
    assert(!gamepad.joysticks[0]);
    he36_input_suppressed = false;
    xinput_task();
    assert(gamepad.joysticks[0]);
    const unsigned before_resume = gamepad_packets;
    connected = false;
    xinput_task();
    assert(gamepad_packets == before_resume);
    connected = true;
    xinput_task();
    assert(gamepad_packets == before_resume + 1u && gamepad.joysticks[0]);
    puts("XInput 327680 vectors, coalescing, retry and resume checks passed");
}

int main(void)
{
    test_shared_hid();
    test_single_usage_reports();
    test_gamepad();
    for (uint32_t n = 0; n <= 130050u; ++n)
        assert(usqrt17(n) == usqrt32(n));
    test_gamepad_analog();
    test_press_time_binding();
    test_virtual_inputs();
    test_rapid_trigger();
    test_reconnect_and_fault();
    puts("Input ownership checks passed");
    return 0;
}
