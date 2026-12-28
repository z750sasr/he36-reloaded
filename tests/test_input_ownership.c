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

#ifdef HE36_INPUT_BENCH
#undef assert
#define assert(expr) do { if (!(expr)) __builtin_trap(); } while (0)
#endif

#ifdef HE36_SEVEN_PROFILES
#include "he36_settings.h"
void he36_settings_init(void) {}
void he36_settings_changed(void) {}
#else
static eeconfig_t config;
const eeconfig_t *eeconfig = &config;
const eeconfig_profile_t *he36_saved_fifth_profile;
#endif
bool he36_input_suppressed;
static uint16_t raw[NUM_KEYS];
static uint32_t now;
static bool calibrating;
static bool connected;
static bool busy, refuse_claim, refuse_submit;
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

#ifndef HE36_SEVEN_PROFILES
bool wear_leveling_write(uint32_t address, const void *data, uint32_t size)
{
    assert(address + size <= sizeof(config));
    memcpy((uint8_t *)&config + address, data, size);
    return true;
}

#endif

bool tud_mounted(void) { return connected; }
bool tud_suspended(void) { return false; }
#ifdef HE36_USB_KEYBOARD_TRANSITION_QUEUE
#include "he36_usb_polling.h"
bool tud_task_event_ready(void) { return false; }
uint8_t he36_usb_polling_interval(bool high_speed) { (void)high_speed; return 1; }
#endif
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
{ return !refuse_claim && !usbd_edpt_busy(port, endpoint); }
bool usbd_edpt_release(uint8_t port, uint8_t endpoint)
{ return !usbd_edpt_busy(port, endpoint); }
bool usbd_edpt_xfer(uint8_t port, uint8_t endpoint, uint8_t *data, uint16_t size)
{
    assert(!usbd_edpt_busy(port, endpoint) && size == sizeof(gamepad));
    if (refuse_submit) return false;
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
#ifdef HE36_USB_KEYBOARD_TRANSITION_QUEUE
    const unsigned submitted = keyboard_packets;
#endif
    ++now;
    layout_task();
    xinput_task();
#ifdef HE36_USB_KEYBOARD_TRANSITION_QUEUE
    if (submitted != keyboard_packets)
        tud_hid_report_complete_cb(USB_ITF_KEYBOARD, (const uint8_t *)&keyboard, sizeof(keyboard));
#endif
}

#ifdef HE36_INPUT_BENCH
/* Entry point for tools/bench_input.py. Each mode starts in a fresh emulator. */
void exercise(unsigned step)
{
    if (step < 3) {
        config.options.xinput_enabled = step != 0;
        config.profiles[0].gamepad_options = (gamepad_options_t)DEFAULT_GAMEPAD_OPTIONS;
        config.profiles[0].keymap[0][0] = KC_A;
        if (step == 2)
            for (unsigned i = 0; i < 4; ++i)
                config.profiles[0].gamepad_buttons[i] = GP_BUTTON_LS_UP + i;
        hid_init();
        xinput_init();
        layout_init();
        attach();
        if (!step)
            driver()->reset(0);
        for (unsigned i = 0; i < 4; ++i)
            run();
        return;
    }
    if (step == 4)
        ++now;
    if (step == 5) {
        key_matrix[0].is_pressed = true;
        key_matrix[0].distance = 175;
#ifndef HE36_INPUT_BASELINE
        layout_matrix_changed();
#endif
    }
    layout_task();
    xinput_task();
}
#else
static void set_key(unsigned key, bool held)
{
    layout_matrix_changed();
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

#ifdef HE36_SEVEN_PROFILES
#include "command_staging.h"
static void test_fragmented_edits(void)
{
    /* Populate all but one draft block away from the destination. */
    assert(eeconfig_reset());
    for (unsigned b = 0; b < 127; ++b) {
        const unsigned pos = offsetof(eeconfig_t, profiles[b / 39]) + (b % 39) * 32;
        uint8_t value;
        assert(wear_leveling_read(pos, &value, 1));
        value ^= 0x80;
        assert(wear_leveling_write(pos, &value, 1));
    }
    command_out_staged_profile_t reply;
    command_in_staged_profile_t in = {.profile = 6, .len = 3};
    memset(in.data, 0xa1, sizeof(in.data));
    eeconfig_profile_t before, after;
    he36_read_profile(6, &before);
    assert(command_staged_transfer(COMMAND_SET_MACROS, &in, &reply));
    in.offset = 3;
    in.len = 53;
    memset(in.data, 0xb2, sizeof(in.data));
    assert(!command_staged_transfer(COMMAND_SET_MACROS, &in, &reply));
    assert(he36_draft_full());
    he36_read_profile(6, &after);
    assert(!memcmp(&before, &after, sizeof(before)));
    assert(eeconfig_reset_profile(2));
    assert(command_staged_transfer(COMMAND_SET_MACROS, &in, &reply));
    in.offset = 0;
    assert(command_staged_transfer(COMMAND_GET_MACROS, &in, &reply));
    for (unsigned i = 0; i < 56; ++i)
        assert(reply.data[i] == (i < 3 ? 0xa1 : 0xb2));
    assert(command_staged_transfer(COMMAND_GET_ADVANCED_KEYS, &in, &reply));
    assert(!memcmp(reply.data, before.advanced_keys, reply.len));
    in.len = 39;
    assert(command_staged_transfer(COMMAND_SET_ADVANCED_KEYS, &in, &reply));
    in.offset = 39;
    in.len = 1;
    assert(command_staged_transfer(COMMAND_SET_ADVANCED_KEYS, &in, &reply));
    in.offset = 0;
    assert(command_staged_transfer(COMMAND_GET_ADVANCED_KEYS, &in, &reply));
    for (unsigned i = 0; i < 40; ++i)
        assert(reply.data[i] == 0xb2);
    assert(command_staged_transfer(COMMAND_GET_MACROS, &in, &reply));
    assert(reply.data[0] == 0xa1 && reply.data[3] == 0xb2);
    in.offset = 1;
    assert(!command_staged_transfer(COMMAND_SET_MACROS, &in, &reply));
    in.offset = sizeof(before.macros) - 1;
    assert(command_staged_transfer(COMMAND_GET_MACROS, &in, &reply) && reply.len == 1);
    in.offset++;
    assert(!command_staged_transfer(COMMAND_GET_MACROS, &in, &reply));
    in.offset = 0;
    in.profile = NUM_PROFILES;
    assert(!command_staged_transfer(COMMAND_SET_MACROS, &in, &reply));
    puts("Fragmented settings, atomic rejection and readback checks passed");
}

#ifdef HE36_USB_KEYBOARD_TRANSITION_QUEUE
static void test_macro_queued_edges(void)
{
    const unsigned p = eeconfig->current_profile;
    const uint8_t tick_rate = 1;
    assert(EECONFIG_WRITE(profiles[p].tick_rate, &tick_rate));
    const macro_node_t steps[] = {
        {.action = MACRO_ACTION_TAP, .keycode = KC_X, .next = 1},
        {.action = MACRO_ACTION_TAP, .keycode = KC_X, .next = 2},
        {.action = MACRO_ACTION_PRESS, .keycode = KC_Y, .next = MACRO_NODE_NONE},
    };
    assert(EECONFIG_WRITE_N(profiles[p].macros, steps, sizeof(steps)));
    layout_load_advanced_keys();
    for (unsigned i = 0; i < 4; ++i)
        run();
    const unsigned before = keyboard_packets;
    busy = true;
    sample(1, true);
    sample(1, false);
    /* Resume before the configured four-millisecond stale-input barrier. */
    assert(keyboard_packets == before);
    busy = false;
    /* Two identical taps must have a real intervening key-up, and even
     * the trailing zero-delay PRESS needs its own down/up pair. */
    for (unsigned i = 0; i < 6; ++i) {
        run();
        assert(keyboard_packets == before + i + 1);
        assert(has_key(KC_X) == (i == 0 || i == 2));
        assert(has_key(KC_Y) == (i == 4));
    }
    run();
    assert(keyboard_packets == before + 6);

    /* Only keyboard reports have a transition queue. Other report classes
     * need one pass to submit their press even with a one-tick TAP. */
    const uint8_t taps[] = {SP_MOUSE_BUTTON_1, KC_AUDIO_MUTE, KC_SYSTEM_SLEEP};
    for (unsigned i = 0; i < sizeof(taps); ++i) {
        const macro_node_t tap = {.action = MACRO_ACTION_TAP, .keycode = taps[i],
                                  .next = MACRO_NODE_NONE};
        assert(EECONFIG_WRITE(profiles[p].macros[0], &tap));
        layout_load_advanced_keys();
        sample(1, true);
        const uint16_t down = i == 0 ? mouse.buttons : i == 1 ? consumer : system_usage;
        assert(down == keycode_to_hid[taps[i]]);
        sample(1, false);
        assert(!mouse.buttons && !consumer && !system_usage);
        run();
    }
}
#endif

int main(void)
{
    wear_leveling_init();
    eeconfig_init();
    const eeconfig_options_t options = {.xinput_enabled = true};
    assert(EECONFIG_WRITE(options, &options));
    for (unsigned p = 0; p < NUM_PROFILES; ++p) {
        const uint8_t letter = KC_A + p;
        const uint8_t next = SP_PROFILE_NEXT;
        const uint8_t last = PF(NUM_PROFILES - 1), swap = SP_PROFILE_SWAP;
        const uint8_t unused = PF(NUM_PROFILES);
        const uint8_t button = GP_BUTTON_A;
        const advanced_key_t macro = {.type = AK_TYPE_MACRO, .key = 1, .macro = {.head = 0}};
        const macro_node_t first = {.action = MACRO_ACTION_PRESS, .keycode = KC_Z,
                                     .delay = 4, .next = 1};
        const macro_node_t second = {.action = MACRO_ACTION_TAP, .keycode = KC_X,
                                      .next = MACRO_NODE_NONE};
        assert(EECONFIG_WRITE(profiles[p].keymap[0][0], &letter));
        assert(EECONFIG_WRITE(profiles[p].keymap[0][32], &unused));
        assert(EECONFIG_WRITE(profiles[p].keymap[0][33], &last));
        assert(EECONFIG_WRITE(profiles[p].keymap[0][34], &swap));
        assert(EECONFIG_WRITE(profiles[p].keymap[0][35], &next));
        assert(EECONFIG_WRITE(profiles[p].gamepad_buttons[0], &button));
        assert(EECONFIG_WRITE(profiles[p].advanced_keys[31], &macro));
        assert(EECONFIG_WRITE(profiles[p].macros[0], &first));
        assert(EECONFIG_WRITE(profiles[p].macros[1], &second));
    }
    hid_init();
    xinput_init();
    layout_init();
    attach();
    for (unsigned i = 0; i < 2 * NUM_PROFILES; ++i) {
        const unsigned p = i % NUM_PROFILES;
        assert(eeconfig->current_profile == p);
        assert(CURRENT_PROFILE.keymap[0][0] == KC_A + p);
        sample(0, true);
        assert(has_key(KC_A + p) && gamepad.buttons == XINPUT_BUTTON_A);
        sample(1, true);
        assert(has_key(KC_Z));
        busy = true;
        sample(35, true);
        assert(eeconfig->current_profile == (p + 1) % NUM_PROFILES);
        busy = false;
        for (unsigned j = 0; j < 8; ++j) {
            run();
            assert(!has_key(KC_A + p) && !has_key(KC_Z) && !has_key(KC_X));
            assert(!gamepad.buttons && eeconfig->current_profile == (p + 1) % NUM_PROFILES);
        }
        sample(0, false);
        sample(1, false);
        sample(35, false);
        /* Slot 31 must run on idle passes, independent of the switch.
         * A second press during playback must not restart the delay. */
        sample(1, true);
        sample(1, false);
        sample(1, true);
        run();
        assert(has_key(KC_Z) && !has_key(KC_X));
        run();
        assert(has_key(KC_Z) && has_key(KC_X));
        for (unsigned tick = 0; tick < DEFAULT_TICK_RATE + 2u; ++tick)
            run();
        assert(!has_key(KC_Z) && !has_key(KC_X));
        sample(1, false);
        sample(1, true);
        assert(has_key(KC_Z));
        sample(1, false);
        for (unsigned tick = 0; tick < 3; ++tick)
            run();
        assert(has_key(KC_Z) && has_key(KC_X));
        for (unsigned tick = 0; tick < DEFAULT_TICK_RATE + 2u; ++tick)
            run();
        assert(!has_key(KC_Z) && !has_key(KC_X));
    }
    sample(33, true);
    sample(33, false);
    assert(eeconfig->current_profile == NUM_PROFILES - 1);
    sample(32, true);
    sample(32, false);
    assert(eeconfig->current_profile == NUM_PROFILES - 1);
    for (unsigned i = 0; i < 2; ++i) {
        sample(34, true);
        sample(34, false);
        assert(eeconfig->current_profile == (i ? NUM_PROFILES - 1 : 0));
        assert(CURRENT_PROFILE.keymap[0][0] == KC_A + eeconfig->current_profile);
    }
#ifdef HE36_USB_KEYBOARD_TRANSITION_QUEUE
    test_macro_queued_edges();
#endif
    test_fragmented_edits();
    puts("Seven-profile unsaved mappings, macro cancellation, rearm and retry checks passed");
    return 0;
}
#else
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
    layout_gamepad_changed();
    key_matrix[2].distance = 80;
    key_matrix[3].distance = 180;
    run();
    const unsigned high = gamepad.lz;
    key_matrix[5].distance = 210;
    layout_distance_changed(5);
    run();
    const unsigned right = gamepad.rz;
    assert(right > 0 && gamepad.lz == high);
    key_matrix[3].distance = 0;
    layout_distance_changed(3);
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
    layout_matrix_changed();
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
    profile->macros[0] = (macro_node_t){.action = MACRO_ACTION_PRESS, .keycode = KC_A,
                                       .delay = 2, .next = 1};
    profile->macros[1] = (macro_node_t){.action = MACRO_ACTION_TAP, .keycode = KC_A,
                                       .delay = 3, .next = MACRO_NODE_NONE};
    layout_load_advanced_keys();
    sample(0, true);
    sample(1, true);
    assert(gamepad.buttons == XINPUT_BUTTON_A);
    sample(1, false);
    assert(has_key(KC_A) && !gamepad.buttons);
    sample(0, false);
    run(); /* The tap expires, but the persistent macro owner is still down. */
    assert(has_key(KC_A));
    run();
    assert(has_key(KC_A));
    run();
    assert(!has_key(KC_A));
    sample(0, true);
    sample(1, true);
    sample(1, false);
    for (unsigned i = 0; i < 6; ++i)
        run();
    assert(has_key(KC_A)); /* The physical owner outlives playback. */
    sample(0, false);
    assert(!has_key(KC_A));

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

static void test_macro_one_shot(void)
{
    begin_case();
    eeconfig_profile_t *p = &config.profiles[0];
    p->advanced_keys[31] = (advanced_key_t){.type = AK_TYPE_MACRO, .key = 0,
                                           .macro = {.head = 0}};
    p->advanced_keys[0] = (advanced_key_t){.type = AK_TYPE_MACRO, .key = 1,
                                          .macro = {.head = 2}};
    p->macros[0] = (macro_node_t){.action = MACRO_ACTION_PRESS, .keycode = KC_A,
                                  .delay = 4, .next = 1};
    p->macros[1] = (macro_node_t){.action = MACRO_ACTION_RELEASE, .keycode = KC_A,
                                  .next = MACRO_NODE_NONE};
    p->macros[2] = (macro_node_t){.action = MACRO_ACTION_PRESS, .keycode = KC_A,
                                  .delay = 6, .next = MACRO_NODE_NONE};
    layout_load_advanced_keys();
    now = UINT32_MAX - 2;
    sample(0, true);
    sample(0, false);
    assert(has_key(KC_A));
    sample(0, true); /* Active slot 31 ignores a new rising edge. */
    sample(0, false);
    assert(has_key(KC_A));
    run();
    assert(!has_key(KC_A));
    run();
    sample(0, true);
    sample(1, true);
    sample(0, false);
    sample(1, false);
    for (unsigned i = 0; i < 3; ++i) {
        run();
        assert(has_key(KC_A)); /* Slot 0 still owns A after slot 31 releases. */
    }
    run();
    assert(!has_key(KC_A));

    /* A held trigger cannot replay a completed sequence. */
    sample(1, true);
    assert(has_key(KC_A));
    for (unsigned i = 0; i < 6; ++i)
        run();
    assert(!has_key(KC_A));
    const unsigned before = keyboard_packets;
    for (unsigned i = 0; i < 12; ++i)
        sample(1, true);
    sample(1, false);
    assert(keyboard_packets == before);
    sample(1, true);
    sample(1, false);
    assert(has_key(KC_A));
    advanced_key_clear();
    run();
    assert(!has_key(KC_A));

    /* A completed terminal TAP needs no spare tick to become retriggerable. */
    p->tick_rate = 2;
    p->macros[0] = (macro_node_t){.action = MACRO_ACTION_TAP, .keycode = KC_X,
                                  .next = MACRO_NODE_NONE};
    for (unsigned n = 0; n < 3; ++n) {
        sample(0, true);
        assert(has_key(KC_X));
        sample(0, false);
        assert(!has_key(KC_X));
    }
}

static void test_macro_and_other_timers(void)
{
    begin_case();
    eeconfig_profile_t *p = &config.profiles[0];
    p->advanced_keys[0] = (advanced_key_t){.type = AK_TYPE_MACRO, .key = 0,
                                          .macro = {.head = 0}};
    p->advanced_keys[1] = (advanced_key_t){.type = AK_TYPE_TAP_HOLD, .key = 1,
        .tap_hold = {.tap_keycode = KC_B, .hold_keycode = KC_C, .tapping_term = 4}};
    p->advanced_keys[2] = (advanced_key_t){.type = AK_TYPE_TOGGLE, .key = 2,
        .toggle = {.keycode = KC_D, .tapping_term = 4}};
    p->macros[0] = (macro_node_t){.action = MACRO_ACTION_TAP, .keycode = KC_A,
                                  .delay = 6, .next = 1};
    p->macros[1] = (macro_node_t){.action = MACRO_ACTION_PRESS, .keycode = KC_E,
                                  .delay = 2, .next = MACRO_NODE_NONE};
    layout_load_advanced_keys();
    /* This fixture runs without a transition queue. Even a one-tick
     * leading TAP must survive long enough to submit its first report. */
    sample(0, true);
    assert(has_key(KC_A));
    sample(0, false);
    assert(!has_key(KC_A));
    sample(1, true);
    sample(1, false);
    assert(has_key(KC_B) && !has_key(KC_C));
    sample(2, true);
    sample(2, false);
    assert(has_key(KC_D) && !has_key(KC_E));
    run();
    assert(has_key(KC_D) && has_key(KC_E));
    run();
    run();
    assert(!has_key(KC_B) && !has_key(KC_C) && has_key(KC_D) && !has_key(KC_E));
    sample(2, true);
    sample(2, false);
    assert(!has_key(KC_D));
}

static void test_macro_faults_and_limits(void)
{
    begin_case();
    eeconfig_profile_t *p = &config.profiles[0];
    p->advanced_keys[0] = (advanced_key_t){.type = AK_TYPE_MACRO, .key = 0,
                                          .macro = {.head = 0}};
    p->macros[0] = (macro_node_t){.action = MACRO_ACTION_PRESS, .keycode = KC_A,
                                  .delay = 1, .next = 1};
    p->macros[1] = (macro_node_t){.action = MACRO_ACTION_PRESS, .keycode = KC_LEFT_SHIFT,
                                  .delay = 1, .next = 2};
    layout_load_advanced_keys();
    for (unsigned i = 0; i < 3; ++i) {
        p->macros[1].next = i == 0 ? NUM_MACRO_NODES : 2;
        p->macros[2].action = i == 1 ? MACRO_ACTION_NONE : MACRO_ACTION_COUNT;
        sample(0, true);
        sample(0, false);
        assert(has_key(KC_A) && button_held(KC_LEFT_SHIFT));
        run();
        assert(!has_key(KC_A) && !button_held(KC_LEFT_SHIFT));
    }
    p->advanced_keys[0].macro.head = NUM_MACRO_NODES;
    sample(0, true);
    sample(0, false);
    assert(!has_key(KC_A));
    p->advanced_keys[0].macro.head = 0;

    /* Every node is legal once. An attempted 65th step must stop rather
     * than loop back, even though its node index is valid. */
    for (unsigned i = 0; i < NUM_MACRO_NODES; ++i)
        p->macros[i] = (macro_node_t){.action = MACRO_ACTION_PRESS,
            .keycode = i == NUM_MACRO_NODES - 1 ? KC_B : KC_A, .delay = 1,
            .next = (i + 1) % NUM_MACRO_NODES};
    sample(0, true);
    sample(0, false);
    for (unsigned i = 2; i < NUM_MACRO_NODES; ++i)
        run();
    assert(has_key(KC_A) && has_key(KC_B));
    run();
    assert(!has_key(KC_A) && !has_key(KC_B));
    p->macros[0].next = 0;
    sample(0, true);
    assert(has_key(KC_A));
    sample(0, false);
    for (unsigned i = 1; i < NUM_MACRO_NODES; ++i)
        run();
    assert(!has_key(KC_A));
    p->macros[0].next = MACRO_NODE_NONE;
    p->macros[0].delay = 0;
    sample(0, true);
    assert(has_key(KC_A));
    run();
    assert(!has_key(KC_A));
    sample(0, false);
    /* Simulate a millisecond boundary between starting the macro and
     * servicing the same layout pass. The initial press must be observable. */
    p->macros[0].delay = 1;
    calibrating = true; /* Timer stub advances on every read. */
    sample(0, true);
    calibrating = false;
    assert(has_key(KC_A));
    sample(0, false);
    assert(!has_key(KC_A));
    puts("One-shot macro ownership, timer wrap, malformed chains and retrigger checks passed");
}

static void test_fixed_actuation(void)
{
    begin_case();
    const unsigned g = 18;
    eeconfig_profile_t *profile = &config.profiles[0];
    profile->keymap[0][g] = KC_G;
    profile->actuation_map[g] = (actuation_t){.actuation_point = 128};
    calibrating = true;
    matrix_init();
    calibrating = false;

    /* Approach 2 mm, then replay the one-count G chatter through EMA and HID. */
    raw[g] = 1252;
    for (unsigned i = 0; i < 90; ++i) {
        matrix_scan_bank(g, 1);
        run();
    }
    assert(key_matrix[g].distance == 127 && !has_key(KC_G));
    const unsigned before = keyboard_packets;
    const uint16_t adc[] = {1253, 1245, 1253, 1245, 1221, 1274, 1000};
    const uint8_t distance[] = {128, 127, 128, 127, 126, 128, 117};
    const unsigned edges[] = {1, 1, 1, 1, 2, 3, 4};
    for (unsigned i = 0; i < sizeof(adc) / sizeof(adc[0]); ++i) {
        raw[g] = adc[i];
        matrix_scan_bank(g, 1);
        run();
        assert(key_matrix[g].distance == distance[i]);
        assert(has_key(KC_G) == (bool)(edges[i] & 1u));
        assert(keyboard_packets == before + edges[i]);
    }

    /* A forced DKS override uses the original threshold. Even a one-count
       actuation setting must release at rest. */
    matrix_disable_rapid_trigger(g, true);
    raw[g] = key_matrix[g].adc_filtered = 1246;
    matrix_scan_bank(g, 1);
    assert(key_matrix[g].is_pressed);
    raw[g] = key_matrix[g].adc_filtered = 1245;
    matrix_scan_bank(g, 1);
    assert(!key_matrix[g].is_pressed);
    matrix_disable_rapid_trigger(g, false);
    profile->actuation_map[g].actuation_point = 1;
    matrix_scan_bank(g, 1);
    assert(key_matrix[g].is_pressed);
    raw[g] = key_matrix[g].adc_filtered = 1000;
    matrix_scan_bank(g, 1);
    assert(!key_matrix[g].is_pressed);
    puts("Fixed actuation G chatter, release and immediate re-press checks passed");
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

static void test_idle_and_rearm(void)
{
    begin_case();
    eeconfig_profile_t *p = &config.profiles[0];
    const unsigned key = NUM_KEYS - 1u;
    p->keymap[0][key] = KC_A;
    config.profiles[1].keymap[0][key] = KC_B;
    busy = true;
    sample(key, true);
    assert(!has_key(KC_A));
    busy = false;
    run(); /* No new input, but the pending HID transfer still needs service. */
    assert(has_key(KC_A));
    assert(layout_set_profile(1));
    run();
    assert(!has_key(KC_A) && !has_key(KC_B));
    key_matrix[key].is_pressed = false;
    layout_matrix_changed();
    run();
    key_matrix[key].distance = 8;
    layout_distance_changed(key); /* Distance alone clears the rest guard. */
    run();
    sample(key, true);
    assert(has_key(KC_B));
    sample(key, false);

    begin_case();
    config.options.xinput_enabled = true;
    p->gamepad_buttons[key] = GP_BUTTON_LT;
    run();
    unsigned n = gamepad_packets;
    key_matrix[key].distance = 180;
    layout_distance_changed(key);
    refuse_claim = true;
    run();
    refuse_claim = false;
    refuse_submit = true;
    run();
    assert(gamepad_packets == n);
    refuse_submit = false;
    run();
    assert(gamepad_packets == n + 1 && gamepad.lz > 0);
    const unsigned previous = gamepad.lz;
    for (unsigned i = 0; i < 10; ++i)
        run();
    assert(gamepad_packets == n + 1);
    assert(driver()->xfer_cb(0, 0x84, XFER_RESULT_SUCCESS, sizeof(gamepad)-1));
    run();
    assert(gamepad_packets == n + 2 && gamepad.lz == previous);
    p->gamepad_buttons[key] = GP_BUTTON_RT;
    layout_gamepad_changed();
    run();
    assert(!gamepad.lz && gamepad.rz == previous);
    he36_input_suppressed = true;
    run();
    assert(!gamepad.rz);
    he36_input_suppressed = false;
    run();
    assert(gamepad.rz == previous);
    p->gamepad_buttons[key] = GP_BUTTON_NONE;
    layout_gamepad_changed();
    run();
    assert(!gamepad.rz && !gamepad.lz);
}

static void test_advanced_idle(void)
{
    begin_case();
    eeconfig_profile_t *p = &config.profiles[0];
    p->advanced_keys[NUM_ADVANCED_KEYS - 1] = (advanced_key_t){
        .type = AK_TYPE_TAP_HOLD, .key = 0,
        .tap_hold = {.tap_keycode = KC_A, .hold_keycode = KC_B, .tapping_term = 3}};
    p->advanced_keys[0] = (advanced_key_t){.type = AK_TYPE_TOGGLE, .key = 1,
        .toggle = {.keycode = KC_C, .tapping_term = 2}};
    layout_load_advanced_keys();
    now = UINT32_MAX - 2;
    sample(0, true);
    sample(1, true);
    run();
    assert(!has_key(KC_B) && has_key(KC_C));
    run(); /* Both timers expire across the millisecond wrap. */
    assert(has_key(KC_B) && has_key(KC_C));
    sample(1, false);
    assert(!has_key(KC_C));
    sample(0, false);
    assert(!has_key(KC_B));
    sample(0, true);
    assert(layout_set_profile(1));
    for (unsigned i = 0; i < 5; ++i)
        run();
    assert(!has_key(KC_A) && !has_key(KC_B));

    begin_case();
    p->keymap[0][0] = KC_A;
    p->keymap[0][1] = KC_B;
    p->advanced_keys[1] = (advanced_key_t){.type = AK_TYPE_NULL_BIND, .key = 0,
        .null_bind = {.secondary_key = 1, .behavior = NB_BEHAVIOR_DISTANCE}};
    layout_load_advanced_keys();
    sample(0, true);
    sample(1, true);
    key_matrix[0].distance = 200;
    layout_distance_changed(0);
    run();
    assert(has_key(KC_A) && !has_key(KC_B));
    key_matrix[1].distance = 220;
    layout_distance_changed(1);
    run();
    assert(!has_key(KC_A) && has_key(KC_B));
    sample(0, false);
    sample(1, false);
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
    test_macro_one_shot();
    test_macro_and_other_timers();
    test_macro_faults_and_limits();
    test_fixed_actuation();
    test_rapid_trigger();
    test_idle_and_rearm();
    test_advanced_idle();
    test_reconnect_and_fault();
    puts("Input ownership checks passed");
    return 0;
}
#endif
#endif
