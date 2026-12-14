#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "eeconfig.h"
#include "hid.h"
#include "keycodes.h"
#include "tusb.h"
#include "usb_descriptors.h"
#ifdef HE36_USB_KEYBOARD_FAST_REARM
#include "he36_calibration.h"
static bool guided;
bool he36_cal_guided(void) { return guided; }
#endif
#ifdef HE36_USB_KEYBOARD_TRANSITION_QUEUE
#include "advanced_keys.h"
#include "deferred_actions.h"
#include "he36_usb_polling.h"
#include "layout.h"
#include "matrix.h"
#endif

static eeconfig_t config;
const eeconfig_t *eeconfig = &config;
const eeconfig_profile_t *he36_saved_fifth_profile;
bool he36_input_suppressed;
static bool mounted, suspended, endpoint_busy, event_pending, reject;
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 1
static uint8_t mock_protocol = HID_PROTOCOL_REPORT;
static uint16_t wire_length;
uint8_t tud_hid_n_get_protocol(uint8_t instance)
{
    assert(instance == USB_ITF_KEYBOARD);
    return mock_protocol;
}
#endif
static hid_nkro_kb_report_t keyboard;
static const void *snapshot;
static uint8_t raw_command[64];
static uint32_t now;
static unsigned attempts, submissions, raw_commands;
static unsigned shared[REPORT_ID_COUNT];
static uint16_t system_usage, consumer_usage;
static hid_mouse_report_t mouse;

uint32_t timer_read(void) { return now; }
uint8_t he36_mouse_speed(uint8_t profile) { (void)profile; return 2; }

bool command_enqueue(const uint8_t *data, uint16_t size)
{
    assert(size == sizeof(raw_command));
    memcpy(raw_command, data, size);
    ++raw_commands;
    return true;
}

#ifdef HE36_USB_STATUS_PAGES
static tusb_speed_t link_speed = TUSB_SPEED_HIGH;
tusb_speed_t tud_speed_get(void) { return link_speed; }
uint8_t he36_usb_boot_interval(void) { return 2u; }
#endif
bool tud_mounted(void) { return mounted; }
bool tud_suspended(void) { return suspended; }
bool tud_task_event_ready(void) { return event_pending; }

bool tud_hid_n_ready(uint8_t instance)
{
    return mounted && !suspended && (instance != USB_ITF_KEYBOARD || !endpoint_busy);
}

bool tud_hid_n_report(uint8_t instance, uint8_t id, const void *report, uint16_t size)
{
    assert(tud_hid_n_ready(instance));
    if (instance == USB_ITF_KEYBOARD) {
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 1
        assert(!id && (size == sizeof(keyboard) || size == 8));
        wire_length = size;
#else
        assert(!id && size == sizeof(keyboard));
#endif
        ++attempts;
        if (reject)
            return false;
        ++submissions;
        memset(&keyboard, 0, sizeof(keyboard));
        memcpy(&keyboard, report, size);
        snapshot = report;
        endpoint_busy = true;
    } else {
        assert(instance == USB_ITF_HID && id > 0 && id < REPORT_ID_COUNT);
        ++shared[id];
        if (id == REPORT_ID_SYSTEM_CONTROL)
            memcpy(&system_usage, report, size);
        if (id == REPORT_ID_CONSUMER_CONTROL)
            memcpy(&consumer_usage, report, size);
        if (id == REPORT_ID_MOUSE)
            memcpy(&mouse, report, size);
    }
    return true;
}

static void service(void) { ++now; hid_send_reports(); }

static bool key_down(uint8_t key)
{
    const unsigned usage = keycode_to_hid[key];
    return (keyboard.bitmap[usage / 8u] & (1u << (usage % 8u))) != 0;
}

static bool neutral(void)
{
    static const hid_nkro_kb_report_t released;
    return memcmp(&keyboard, &released, sizeof(keyboard)) == 0;
}

static void complete(void)
{
    const uint16_t size =
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 1
        wire_length;
#else
        sizeof(keyboard);
#endif
    assert(endpoint_busy && memcmp(snapshot, &keyboard, size) == 0);
    endpoint_busy = false;
    tud_hid_report_complete_cb(USB_ITF_KEYBOARD, (const uint8_t *)&keyboard, size);
}

static void fail(void)
{
    endpoint_busy = false;
    tud_hid_report_failed_cb(USB_ITF_KEYBOARD, HID_REPORT_TYPE_INPUT, (const uint8_t *)&keyboard, 0);
}

static void reset(void)
{
    he36_input_suppressed = suspended = endpoint_busy = event_pending = reject = false;
    mounted = true;
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 1
    mock_protocol = HID_PROTOCOL_REPORT;
#endif
    attempts = submissions = raw_commands = 0;
    memset(shared, 0, sizeof(shared));
    hid_init();
    hid_reset_reports();
}

static void delivery(void)
{
    reset();
    mounted = false;
    service();
    assert(!attempts);
    mounted = true;
    endpoint_busy = true;
    service();
    assert(!attempts);
    endpoint_busy = false;
    reject = true;
    service();
    assert(attempts == 1 && submissions == 0);
    reject = false;
    service();
    assert(submissions == 1 && neutral());
    service();
    assert(submissions == 1);
    complete();
    service();
    assert(submissions == 1);

    hid_keycode_add(KC_A);
    service();
    assert(submissions == 2 && key_down(KC_A));
    hid_keycode_remove(KC_A);
    service();
    assert(submissions == 2 && key_down(KC_A));
    complete();
    service();
    assert(submissions == 3 && neutral());
    fail();
    service();
    assert(submissions == 4 && neutral());
    complete();
    service();
    assert(submissions == 4);
}

static void invalid_events(void)
{
    reset();
    service();
    static const uint8_t bad[sizeof(keyboard)] = {0xff};
    endpoint_busy = false;
    tud_hid_report_complete_cb(USB_ITF_KEYBOARD, bad, sizeof(keyboard) - 1);
    service();
    assert(submissions == 2);
    endpoint_busy = false;
    tud_hid_report_complete_cb(USB_ITF_KEYBOARD, bad, sizeof(keyboard));
    service();
    assert(submissions == 3);
    complete();
    tud_hid_report_complete_cb(USB_ITF_KEYBOARD, bad, sizeof(keyboard));
    service();
    assert(submissions == 4);

    now = 0xfffffff0u;
    service();
    assert(submissions == 4 && endpoint_busy);
    endpoint_busy = false;
    event_pending = true;
    service();
    assert(submissions == 4);
    event_pending = false;
    service();
    assert(submissions == 4);
    service();
    assert(submissions == 5 && neutral());
    complete();
}

static void suppression_and_ownership(void)
{
    reset();
    hid_keycode_add(KC_A);
    hid_keycode_add(KC_A);
    hid_keycode_add(KC_LEFT_SHIFT);
    service();
    assert(submissions == 1 && key_down(KC_A));
    assert(keyboard.modifiers != 0);
    const uint8_t modifier = keyboard.modifiers;
    hid_keycode_remove(KC_A);
    he36_input_suppressed = true;
    service();
    assert(submissions == 1 && key_down(KC_A));
    complete();
    service();
    assert(submissions == 2 && neutral());
    fail();
    he36_input_suppressed = false;
    service(); /* A failed neutral remains a barrier even after unsuppression. */
    assert(submissions == 3 && neutral());
    complete();
    service();
    assert(submissions == 4 && key_down(KC_A) && keyboard.modifiers == modifier);
    complete();
    service();
    assert(submissions == 4);
    hid_keycode_remove(KC_A);
    service();
    assert(submissions == 5 && !key_down(KC_A) && keyboard.modifiers == modifier);
    complete();
    hid_keycode_remove(KC_LEFT_SHIFT);
    service();
    assert(submissions == 6 && neutral());
    complete();
}

static void sessions_and_suspend(void)
{
    reset();
    hid_keycode_add(KC_LEFT_SHIFT);
    hid_keycode_add(KC_A);
    service();
    assert(submissions == 1 && key_down(KC_A));
    mounted = false;
    hid_keyboard_transport_reset(); /* teardown hook */
    hid_keycode_remove(KC_A);
    service();
    assert(submissions == 1);
    endpoint_busy = false;
    mounted = true;
    hid_reset_reports(); /* configuration/mount hook */
    event_pending = true;
    service();
    assert(submissions == 1);
    tud_hid_report_complete_cb(USB_ITF_KEYBOARD, (const uint8_t *)&keyboard, sizeof(keyboard));
    event_pending = false;
    service();
    assert(submissions == 2 && !key_down(KC_A) && keyboard.modifiers != 0);

    suspended = true;
    hid_keycode_add(KC_B);
    now += 30000;
    service();
    assert(submissions == 2);
    suspended = false; /* readiness restored by the stack, no app resume hook */
    service();
    assert(submissions == 2 && endpoint_busy);
    complete();
    service();
    assert(submissions == 3 && key_down(KC_B));
    complete();

    mounted = false; /* bus reset may have no unmount callback */
    service();
    mounted = true;
    hid_reset_reports();
    service();
    assert(submissions == 4 && key_down(KC_B) && keyboard.modifiers != 0);
    complete();
}

static void unrelated_interfaces(void)
{
    reset();
    service();
    complete();
    const uint8_t command[64] = {0xa5, 1, 3, 8};
    tud_hid_set_report_cb(USB_ITF_RAW_HID, 0, HID_REPORT_TYPE_OUTPUT, command, sizeof(command));
    assert(raw_commands == 1 && memcmp(raw_command, command, sizeof(command)) == 0);
    tud_hid_set_report_cb(USB_ITF_HID, 0, HID_REPORT_TYPE_OUTPUT, command, sizeof(command));
    assert(raw_commands == 1);
    tud_hid_report_complete_cb(USB_ITF_HID, NULL, 0);
    tud_hid_report_failed_cb(USB_ITF_HID, HID_REPORT_TYPE_INPUT, NULL, 0);
    tud_hid_report_failed_cb(USB_ITF_RAW_HID, HID_REPORT_TYPE_OUTPUT, NULL, 0);
    tud_hid_report_failed_cb(USB_ITF_KEYBOARD, HID_REPORT_TYPE_OUTPUT, NULL, 0);
    hid_keycode_add(KC_SYSTEM_POWER);
    hid_keycode_add(KC_AUDIO_VOL_UP);
    hid_keycode_add(SP_MOUSE_BUTTON_1);
    service();
    assert(submissions == 1 && system_usage == keycode_to_hid[KC_SYSTEM_POWER]);
    uint8_t id = REPORT_ID_SYSTEM_CONTROL;
    tud_hid_report_complete_cb(USB_ITF_HID, &id, 1);
    assert(consumer_usage == keycode_to_hid[KC_AUDIO_VOL_UP]);
    id = REPORT_ID_CONSUMER_CONTROL;
    tud_hid_report_complete_cb(USB_ITF_HID, &id, 1);
    assert(mouse.buttons != 0);
}

#ifdef HE36_USB_KEYBOARD_TRANSITION_QUEUE
static uint8_t polling_ms = 8;

uint8_t he36_usb_polling_interval(bool high_speed)
{
    return high_speed ? 2u : polling_ms;
}

void layout_register_owned(uint16_t owner, uint8_t key, uint8_t code)
{
    (void)owner;
    (void)key;
    hid_keycode_add(code);
}

void layout_unregister_owned(uint16_t owner, uint8_t code)
{
    (void)owner;
    hid_keycode_remove(code);
}

key_state_t key_matrix[NUM_KEYS];

void matrix_disable_rapid_trigger(uint8_t key, bool disable)
{
    (void)key;
    (void)disable;
}

void layout_release_advanced_inputs(void)
{
    hid_keyboard_queue_barrier();
}

static void change(uint8_t code, bool pressed)
{
    if (pressed)
        hid_keycode_add(code);
    else
        hid_keycode_remove(code);
    hid_keyboard_commit();
}

static void queued_taps(void)
{
    reset();
    service();
    complete();
    endpoint_busy = true;
    change(KC_A, true);
    change(KC_A, true); /* A second owner leaves logical state unchanged. */
    change(KC_A, false);
    change(KC_A, false);
    service();
    assert(submissions == 1);
    endpoint_busy = false;
    reject = true;
    service();
    assert(submissions == 1);
    reject = false;
    service();
    assert(submissions == 2 && key_down(KC_A));
    fail();
    service();
    assert(submissions == 3 && key_down(KC_A));
    complete();
    service();
    assert(submissions == 4 && neutral());
    complete();
    service();
    assert(submissions == 4);
}

static void deferred_chord(void)
{
    reset();
    service();
    complete();
    endpoint_busy = true;
    deferred_action_init();
    config.profiles[0].tick_rate = 0;
    const deferred_action_t first = {
        .key = 1, .owner = 1, .keycode = KC_A, .type = DEFERRED_ACTION_TYPE_TAP
    };
    deferred_action_t second = first;
    second.owner = 2;
    second.keycode = KC_B;
    assert(deferred_action_push(&first) && deferred_action_push(&second));
    deferred_action_process();
    deferred_action_process();
    endpoint_busy = false;
    service();
    assert(submissions == 2 && key_down(KC_A) && key_down(KC_B));
    complete();
    service();
    assert(submissions == 3 && neutral());
    complete();
}

static void same_pass_macro_tap(void)
{
    reset();
    service();
    complete();
    endpoint_busy = true;

    eeconfig_profile_t *profile = &config.profiles[0];
    profile->tick_rate = 1;
    profile->advanced_keys[0] = (advanced_key_t){
        .type = AK_TYPE_MACRO, .key = 1, .macro = {.head = 0}
    };
    profile->macros[0] = (macro_node_t){
        .action = MACRO_ACTION_TAP, .keycode = KC_A, .next = MACRO_NODE_NONE
    };
    advanced_key_init();
    const advanced_key_event_t press = {.type = AK_EVENT_TYPE_PRESS, .key = 1, .ak_index = 0};
    advanced_key_process(&press);
    advanced_key_tick(true); /* The one-tick tap can already expire here. */
    hid_keyboard_commit();
    assert(submissions == 1);

    endpoint_busy = false;
    service();
    assert(submissions == 2 && key_down(KC_A));
    complete();
    service();
    assert(submissions == 3 && neutral());
    complete();
}

#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 1
static void protocol_switch(void)
{
    reset();
    service();
    assert(wire_length == 28);
    complete();
    change(KC_A, true);
    service();
    change(KC_B, true);
    change(KC_B, false); /* Historical tap must not survive SET_PROTOCOL. */
    mock_protocol = HID_PROTOCOL_BOOT;
    tud_hid_set_protocol_cb(USB_ITF_KEYBOARD, mock_protocol);
    complete(); /* Still reports the earlier 28-byte packet. */
    service();
    assert(wire_length == 8 && neutral());
    complete();
    service();
    assert(wire_length == 8 && keyboard.keycodes[0] == keycode_to_hid[KC_A]);
    complete();
    for (unsigned i = KC_B; i <= KC_F; ++i)
        hid_keycode_add(i);
    hid_keycode_add(KC_LEFT_SHIFT);
    hid_keyboard_commit();
    service();
    assert(wire_length == 8 && keyboard.modifiers == 2u && keyboard.keycodes[5] == keycode_to_hid[KC_F]);
    complete();
    change(KC_G, true);
    service();
    assert(wire_length == 8 && keyboard.modifiers == 2u && keyboard.reserved == 0);
    for (unsigned i = 0; i < 6; ++i)
        assert(keyboard.keycodes[i] == 1);
    complete();
    change(KC_G, false);
    service();
    assert(keyboard.keycodes[5] == keycode_to_hid[KC_F]);
    complete();

    mock_protocol = HID_PROTOCOL_REPORT;
    tud_hid_set_protocol_cb(USB_ITF_KEYBOARD, mock_protocol);
    service();
    assert(wire_length == 28 && neutral());
    complete();
    service();
    assert(wire_length == 28 && key_down(KC_A) && key_down(KC_F));
    complete();
}
#endif

#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 2
static void control_reports(void)
{
    reset();
    service();
    complete();
    uint8_t report[32], host_led = 0xff;
    memset(report, 0x55, sizeof(report));
    assert(tud_hid_get_report_cb(USB_ITF_KEYBOARD, 0, HID_REPORT_TYPE_OUTPUT, report, sizeof(report)) == 0);
    tud_hid_set_report_cb(USB_ITF_KEYBOARD, 0, HID_REPORT_TYPE_OUTPUT, &host_led, 0);
    assert(!hid_keyboard_host_leds(&host_led));
    host_led = 0xE2;
    tud_hid_set_report_cb(USB_ITF_KEYBOARD, 0, HID_REPORT_TYPE_OUTPUT, &host_led, 1);
    assert(hid_keyboard_host_leds(&host_led) && host_led == 2);
    assert(tud_hid_get_report_cb(USB_ITF_KEYBOARD, 0, HID_REPORT_TYPE_OUTPUT, report, sizeof(report)) == 1);
    assert(report[0] == 2 && report[1] == 0x55);
    assert(tud_hid_get_report_cb(USB_ITF_KEYBOARD, 0, HID_REPORT_TYPE_FEATURE, report, sizeof(report)) == 0);

    change(KC_A, true);
    change(KC_A, false);
    assert(tud_hid_get_report_cb(USB_ITF_KEYBOARD, 0, HID_REPORT_TYPE_INPUT, report, sizeof(report)) == 28);
    assert(report[2] == 0); /* Current state, with the ordered press still queued. */
    service();
    assert(key_down(KC_A));
    complete();
    service();
    assert(neutral());
    complete();
    for (unsigned i = 0; i < 3u; ++i) {
        const uint8_t rates[] = {1, 125, 255};
        const unsigned before = submissions;
        assert(tud_hid_set_idle_cb(USB_ITF_KEYBOARD, rates[i]));
        now += rates[i] * 4u - 2u;
        service();
        assert(submissions == before);
        service();
        assert(submissions == before + 1 && neutral());
        complete();
    }
    tud_hid_set_idle_cb(USB_ITF_KEYBOARD, 1);
    now += 4;
    service();
    fail();
    const unsigned failed = submissions;
    service();
    assert(submissions == failed + 1);
    complete();
    tud_hid_set_idle_cb(USB_ITF_KEYBOARD, 0);
    now += 2000;
    service();
    assert(submissions == failed + 1);

    mock_protocol = HID_PROTOCOL_BOOT;
    tud_hid_set_protocol_cb(USB_ITF_KEYBOARD, mock_protocol);
    service();
    complete();
    hid_keycode_add(KC_A);
    assert(tud_hid_get_report_cb(USB_ITF_KEYBOARD, 0, HID_REPORT_TYPE_INPUT, report, 3) == 3);
    assert(report[2] == keycode_to_hid[KC_A]);
    he36_input_suppressed = true;
    assert(tud_hid_get_report_cb(USB_ITF_KEYBOARD, 0, HID_REPORT_TYPE_INPUT, report, 28) == 8);
    assert(report[2] == 0);

    suspended = true;
    assert(hid_keyboard_host_leds(&host_led) && host_led == 2);
    mounted = false;
    hid_keyboard_transport_reset();
    assert(!hid_keyboard_host_leds(&host_led));
}
#endif

#ifdef HE36_USB_REMOTE_WAKEUP
static void suspend_sync(void)
{
    reset();
    service(); /* A pre-suspend neutral is already owned by TinyUSB. */
    assert(neutral());
    hid_keyboard_suspend_boundary();
    suspended = true;
    change(KC_A, true);
    change(KC_A, false);
    change(KC_B, true);
    service();
    assert(submissions == 1u);
    suspended = false;
    hid_keyboard_queue_barrier();
    complete();
    service();
    assert(submissions == 2u && neutral());
    complete();
    service();
    assert(submissions == 3u && key_down(KC_B) && !key_down(KC_A));
    complete();

    // Release a previously reported key while asleep.
    hid_keyboard_suspend_boundary();
    suspended = true;
    change(KC_B, false);
    service();
    suspended = false;
    hid_keyboard_queue_barrier();
    service();
    assert(submissions == 4u && neutral());
    complete();
    service();
    assert(submissions == 4u);
}
#endif

static void barriers(void)
{
    reset();
    service();
    complete();
    change(KC_A, true);
    service();
    assert(submissions == 2 && key_down(KC_A));
    for (unsigned i = 0; i < 8; ++i)
        change(KC_A, (i & 1u) != 0u); /* Includes the in-flight head. */
    change(KC_A, false);
    change(KC_B, true);
    complete(); /* The old head may complete, but cannot pop a new record. */
    service();
    assert(submissions == 3 && neutral());
    complete();
    service();
    assert(submissions == 4 && !key_down(KC_A) && key_down(KC_B));
    complete();

    change(KC_A, true);
    change(KC_A, false);
    he36_input_suppressed = true;
    service();
    assert(submissions == 5 && neutral());
    complete();
    he36_input_suppressed = false;
    service();
    assert(submissions == 6 && !key_down(KC_A) && key_down(KC_B));
    complete();

    change(KC_A, true);
    service();
    change(KC_A, false);
    suspended = true;
    hid_keyboard_queue_barrier();
    service();
    assert(submissions == 7 && key_down(KC_A));
    suspended = false;
    complete();
    service();
    assert(submissions == 8 && neutral());
    complete();

    change(KC_A, true);
    mounted = false;
    hid_keyboard_transport_reset();
    change(KC_A, false);
    mounted = true;
    hid_reset_reports();
    service();
    assert(submissions == 9 && !key_down(KC_A) && key_down(KC_B));
    complete();

    change(KC_A, true);
    service();
    change(KC_A, false);
    hid_keyboard_queue_enter_recovery();
    complete();
    service();
    assert(submissions == 11 && neutral());
    complete();
    change(KC_A, true);
    service();
    assert(submissions == 11);
}

static void stale_report_age(void)
{
    /* Different configured USB intervals yield different bounds. */
    for (uint8_t interval = 1; interval <= 8; interval *= 2u) {
        polling_ms = interval;
        reset();
        service();
        complete();
        now = UINT32_MAX - 2u;
        endpoint_busy = true;
        change(KC_A, true);
        change(KC_A, false);
        now += interval * 4u - 1u;
        endpoint_busy = false;
        service(); /* Oldest report reaches the limit across counter wrap. */
        assert(submissions == 2 && neutral());
        complete();
        service();
        assert(submissions == 2);
    }
}

#ifdef HE36_USB_KEYBOARD_FAST_REARM
static void queued_release(void)
{
    reset();
    service();
    complete();
    change(KC_A, true);
    service();
    change(KC_A, false);
    assert(submissions == 2 && key_down(KC_A));
}

static void fast_rearm(void)
{
    queued_release();
    hid_keyboard_rearm_queued(); /* An in-flight press still owns the endpoint. */
    assert(submissions == 2 && key_down(KC_A));
    complete();
    assert(submissions == 2); /* Callback alone never submits. */
    hid_keyboard_rearm_queued();
    assert(submissions == 3 && neutral());
    complete();
    hid_keyboard_rearm_queued();
    assert(submissions == 3);

    queued_release();
    complete();
    reject = true;
    hid_keyboard_rearm_queued();
    unsigned first_attempts = attempts;
    reject = false;
    hid_keyboard_rearm_queued(); /* Only one early attempt. */
    assert(submissions == 2 && attempts == first_attempts);
    service();
    assert(submissions == 3 && neutral());

    queued_release();
    complete();
    event_pending = true;
    hid_keyboard_rearm_queued();
    assert(submissions == 2);
    event_pending = false;
    service();
    assert(submissions == 3 && neutral());

    queued_release();
    complete();
    guided = true;
    hid_keyboard_rearm_queued();
    guided = false;
    assert(submissions == 2);

    queued_release();
    complete();
    he36_input_suppressed = true;
    hid_keyboard_rearm_queued();
    assert(submissions == 2);

    queued_release();
    complete();
    hid_keyboard_queue_barrier();
    hid_keyboard_rearm_queued();
    assert(submissions == 2);
    service();
    assert(submissions == 3 && neutral());

    queued_release();
    fail();
    hid_keyboard_rearm_queued();
    assert(submissions == 2);
    service();
    assert(submissions == 3 && key_down(KC_A));
    puts("USB foreground fast rearm, barriers and normal retry passed");
}
#endif

#ifdef HE36_USB_KEYBOARD_EARLY_DISPATCH
static unsigned early_dispatches;
static bool dispatch_keyboard_completion;

void he36_tud_task_one(void)
{
    assert(event_pending);
    ++early_dispatches;
    event_pending = false;
    if (dispatch_keyboard_completion)
        complete();
}

static void early_dispatch(void)
{
    reset();
    event_pending = true;
    hid_keyboard_dispatch_early();
    assert(early_dispatches == 0); /* No in-flight keyboard transfer. */

    queued_release();
    hid_keyboard_dispatch_early();
    assert(early_dispatches == 0 && submissions == 2); /* No USB event. */
    event_pending = true;
    hid_keyboard_dispatch_early();
    assert(early_dispatches == 1 && submissions == 2 && key_down(KC_A));
    event_pending = true;
    suspended = true;
    hid_keyboard_dispatch_early();
    assert(early_dispatches == 1 && submissions == 2);
    suspended = false;
    dispatch_keyboard_completion = true;
    hid_keyboard_dispatch_early();
    assert(early_dispatches == 2 && submissions == 3 && neutral());
    hid_keyboard_dispatch_early();
    assert(early_dispatches == 2 && submissions == 3);
    complete();
    puts("USB early foreground dispatch and queued successor passed");
}
#endif
#endif

int main(void)
{
    delivery();
    invalid_events();
    suppression_and_ownership();
    sessions_and_suspend();
    unrelated_interfaces();
#ifdef HE36_USB_KEYBOARD_TRANSITION_QUEUE
    queued_taps();
    deferred_chord();
    same_pass_macro_tap();
    stale_report_age();
#ifdef HE36_USB_KEYBOARD_FAST_REARM
    fast_rearm();
#endif
#ifdef HE36_USB_KEYBOARD_EARLY_DISPATCH
    early_dispatch();
#endif
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 1
    protocol_switch();
#endif
#if defined(HE36_COMPAT_STAGE) && HE36_COMPAT_STAGE >= 2
    control_reports();
#endif
#ifdef HE36_USB_STATUS_PAGES
    uint32_t config_page[14] = {0}, transfers[14] = {0}, queue[14] = {0};
    reset();
    hid_keyboard_status_page(0, config_page);
    assert(config_page[0] == 2 && config_page[2] == 2 && config_page[4] == 1);
    assert(config_page[6] == HID_PROTOCOL_REPORT && config_page[7] == sizeof(keyboard));
    link_speed = TUSB_SPEED_FULL;
    hid_keyboard_status_page(0, config_page);
    assert(config_page[0] == 1);
    reject = true;
    service();
    reject = false;
    service();
    complete();
    hid_keyboard_status_page(1, transfers);
    assert(transfers[0] >= 2 && transfers[0] - transfers[1] == transfers[2]);
    assert(transfers[2] && transfers[3] && !transfers[8]);
    hid_keyboard_status_page(2, queue);
    assert(queue[2] == 8 && queue[8] <= queue[9]);
#endif
#ifdef HE36_USB_REMOTE_WAKEUP
    suspend_sync();
#endif
    barriers();
#ifdef HE36_TRANSPORT_DIAGNOSTICS
    uint32_t first[15] = {0}, second[15] = {0};
    hid_keyboard_diagnostics(first);
    hid_keyboard_diagnostics(second);
    assert(!memcmp(first, second, sizeof(first)));
    assert(first[0] == 0 && first[1] == 8 && first[2] == 8);
    assert(first[3] != 0 && first[4] != 0 && first[5] != 0);
    assert(first[7] != 0 && first[9] != 0 && first[12] == 32);
#endif
    puts("USB-P2 keyboard transport checks passed");
#else
    puts("USB-P1 keyboard transport checks passed");
#endif
    return 0;
}
