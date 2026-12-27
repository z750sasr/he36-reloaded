#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "device/dcd.h"
#include "he36_mailbox.h"
#include "he36_platform.h"
#include "he36_usb_session.h"
#include "he36_usb_watch.h"
#include "he36_usb_hs.h"
#include "matrix.h"
#include "tusb.h"

he36_mailbox_t g_he36_mailbox;
key_state_t key_matrix[NUM_KEYS];
bool he36_input_suppressed;
static bool inited, mounted, suspended, guided, signaling;
static uint32_t now, attempts, completed, native, barriers;
static uint16_t frame;
static bool expect_detach, clock_failed;
static unsigned pullup_changes;

uint32_t he36_millis(void) { return now; }
uint16_t he36_usbhs_frame(void) { return frame; }
bool tud_inited(void) { return inited; }
bool tud_mounted(void) { return mounted; }
bool tud_suspended(void) { return suspended; }
bool tud_remote_wakeup(void) { assert(mounted && suspended); ++attempts; return signaling = true; }
bool tud_deinit(uint8_t port) { (void)port; inited = mounted = false; return true; }
bool tud_rhport_init(uint8_t port, const tusb_rhport_init_t *init)
{ (void)port; (void)init; return inited = true; }
bool he36_cal_guided(void) { return guided; }
bool he36_usbhs_wake_active(void) { return signaling; }
void he36_usbhs_wake_cancel(void) { signaling = false; }
void he36_usbhs_wake_reset(void) { signaling = false; }
uint32_t he36_usbhs_wake_completed(void) { return completed; }
uint32_t he36_usbhs_resume_irqs(void) { return native; }
bool he36_usbhs_confirm_resume(void) { assert(suspended && mounted); suspended = false; return true; }
void hid_keyboard_queue_barrier(void) { ++barriers; }
void hid_keyboard_suspend_boundary(void) { ++barriers; }
void hid_keyboard_transport_reset(void) {}
void hid_reset_reports(void) {}
void he36_pump_set(he36_pump_fn pump) { (void)pump; }
void he36_usbhs_poll(void) {}
void he36_usbhs_soft_reset(void) {}
int he36_usbhs_clock_enable(void) { return clock_failed ? -1 : 0; }
uint32_t he36_usbhs_line_state(void) { return 0; }
void he36_usbhs_pullup(int on)
{
    assert(expect_detach && on == (int)(pullup_changes & 1u));
    ++pullup_changes;
}
void he36_delay_ms(uint32_t delay) { now += delay; }

static void step(uint32_t ms)
{
    now += ms;
    he36_usb_session_poll();
}

static void sleep_bus(bool allowed)
{
    suspended = true;
    tud_suspend_cb(allowed);
    assert(he36_usb_wake_tracking() && he36_usb_flash_deferred());
}

static void host_frames(bool native_indication)
{
    uint32_t before = barriers;
    native += native_indication;
    frame = (frame + 1u) & 2047u;
    step(1u);
    assert(suspended);
    frame = (frame + 1u) & 2047u;
    step(1u);
    assert(!suspended && barriers == before + 1u);
    tud_resume_cb();
    tud_resume_cb();
    assert(barriers == before + 2u && !he36_usb_wake_tracking());
    assert(he36_usb_flash_deferred());
    step(10u);
    assert(!he36_usb_flash_deferred());
}

static void check_lamp(void)
{
    he36_usb_session_stats_t stats;
    mounted = suspended = false;
    now = UINT32_MAX - HE36_USB_BOOT_MS;
    he36_usb_session_set_lamp(true);
    he36_usb_session_begin(0);
    for (unsigned i = 0; i < 60; ++i) {
        he36_usb_session_set_lamp(true);
        step(HE36_USB_BOOT_SLOW_MS);
    }
    he36_usb_session_stats(&stats);
    assert(!stats.frames && !stats.reattaches && !stats.rebuilds && !stats.reboots);

    /* A partial enumeration, a long silent interval and a late host. */
    ++frame;
    step(1u);
    step(1u);
    step(600000u);
    ++frame;
    step(1u);
    mounted = true;
    tud_mount_cb();
    ++frame;
    step(1u);
    he36_usb_session_stats(&stats);
    assert(stats.frames == 3u && stats.longest_gap_ms >= 600000u);

    /* A selective suspend still permits only host-authorized physical wake. */
    const uint32_t before = attempts;
    sleep_bus(true);
    step(600000u);
    he36_usb_wake_sample(2u, true, 90u);
    step(1u);
    assert(attempts == before + 1u && signaling);
    signaling = false;
    ++completed;
    host_frames(false);
    sleep_bus(false);
    he36_usb_wake_sample(2u, true, 90u);
    step(600000u);
    assert(attempts == before + 1u && !signaling);
    host_frames(true);

    /* Shutdown can leave a stale mounted flag and no suspend callback. */
    ++frame;
    step(1u);
    step(1u);
    step(HE36_USB_WATCH_DEAD_MS - 1u);
    assert(!he36_usb_session_lamp_silent());
    step(1u);
    assert(he36_usb_session_lamp_silent());
    for (unsigned i = 0; i < 12; ++i)
        step(HE36_USB_WATCH_RETRY_MS);
    assert(he36_usb_session_lamp_silent());
    ++frame;
    step(1u);
    assert(!he36_usb_session_lamp_silent());
    he36_usb_session_stats(&stats);
    assert(!stats.reattaches && !stats.rebuilds && !stats.reboots);
    mounted = false;
    tud_umount_cb();
    he36_usb_session_set_lamp(false);
    step(0u);
    step(HE36_USB_WATCH_DEAD_MS - 1u);
    expect_detach = true;
    step(1u);
    assert(pullup_changes == 2u);
    expect_detach = false;

    /* Leaving lamp mode before a host appears restarts the cold window. */
    he36_usb_session_begin(0);
    he36_usb_session_set_lamp(true);
    step(600000u);
    he36_usb_session_set_lamp(false);
    step(HE36_USB_BOOT_MS - 1u);
    expect_detach = true;
    step(1u);
    assert(pullup_changes == 4u);

    /* An actual PHY clock fault must still enter cold recovery. */
    he36_usb_session_begin(0);
    he36_usb_session_set_lamp(true);
    clock_failed = true;
    g_he36_mailbox.clock_flags |= 8u;
    step(HE36_USB_BOOT_MS);
    assert(pullup_changes == 6u);
    he36_usb_session_stats(&stats);
    assert(stats.boot_reattaches == 1u && stats.reattaches == 1u);
}

int main(void)
{
    inited = mounted = true;
    now = UINT32_MAX - 5u;
    frame = 2046u;
    he36_usb_session_begin(0);
    tud_mount_cb();
    ++frame;
    step(0);
    sleep_bus(true);

    key_matrix[0].is_pressed = true;
    /* First epoch already began, so restart it with the key held. */
    host_frames(false);
    sleep_bus(true);
    he36_usb_wake_sample(0, true, 90u);
    he36_usb_wake_sample(0, false, 9u);
    he36_usb_wake_sample(0, true, 90u);
    step(6u);
    assert(!attempts);
    he36_usb_wake_sample(0, false, 0u);
    he36_input_suppressed = true;
    he36_usb_wake_sample(0, true, 90u);
    he36_input_suppressed = false;
    guided = true;
    he36_usb_wake_sample(0, true, 90u);
    guided = false;
    step(0u);
    assert(!attempts);
    he36_usb_wake_sample(0, true, 90u);
    he36_usb_wake_input_invalidated();
    step(0u);
    assert(!attempts);
    he36_usb_wake_sample(0, true, 90u);
    step(0u);
    assert(attempts == 1u && signaling);
    he36_usb_wake_sample(1, true, 90u);
    step(5u);
    assert(attempts == 1u && suspended);
    signaling = false;
    ++completed;
    host_frames(true);

    now = UINT32_MAX - 2u;
    sleep_bus(true);
    he36_usb_wake_sample(1, true, 90u);
    step(5u);
    assert(attempts == 1u);
    step(1u);
    assert(attempts == 2u);
    signaling = false;
    ++completed;
    step(250u);
    assert(attempts == 2u && suspended);
    step(600000u);
    assert(attempts == 2u && suspended);
    he36_usb_wake_sample(1, true, 90u);
    step(1u);
    assert(attempts == 3u);
    tud_event_hook_cb(0, DCD_EVENT_BUS_RESET, true);
    mounted = suspended = false;
    step(0u);
    assert(!signaling && !he36_usb_wake_tracking());
    mounted = true;
    tud_mount_cb();

    sleep_bus(false);
    he36_usb_wake_sample(1, true, 90u);
    step(600000u);
    assert(attempts == 3u);
    host_frames(false);

    sleep_bus(false);
    suspended = false; /* Stack saw a real SOF, but its resume callback was lost. */
    step(1u);
    assert(he36_usb_wake_tracking());
    frame = (frame + 1u) & 2047u;
    step(1u);
    assert(he36_usb_wake_tracking());
    frame = (frame + 1u) & 2047u;
    step(1u);
    assert(!he36_usb_wake_tracking());

    sleep_bus(true);
    frame = (frame + 1u) & 2047u;
    step(1u); /* One isolated frame jump must neither resume nor block wake indefinitely. */
    he36_usb_wake_sample(1, true, 90u);
    step(5u);
    assert(attempts == 3u && suspended);
    step(1u);
    assert(attempts == 4u);
    mounted = suspended = false;
    tud_umount_cb();
    assert(!signaling && !he36_usb_wake_tracking());

    he36_usb_session_stats_t stats;
    he36_usb_session_stats(&stats);
    assert(!stats.reattaches && !stats.rebuilds && !stats.reboots);
    uint32_t words[14] = {0};
    he36_usb_power_status(2, words);
    assert(words[10] == 1u && words[11] == 1u && words[12] == 1u && words[13] == 2u);
    check_lamp();
    puts("USB wake, resume, cancellation, long suspend and power-only lamp checks passed");
}
