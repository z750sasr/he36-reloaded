/*
 * HE36 Reloaded - USB session recovery. See he36_usb_session.h.
 *
 * Measured basis for the ladder (docs/USB.md):
 *   - FRAME_NO is static when no host is attached, and counts 8000/s with a
 *     host on the other end;
 *   - tud_disconnect()/tud_connect() do nothing on this port (the WCH USBHS
 *     DCD implements neither), so the detach is done by writing CONTROL bit 4;
 *   - a host that lost a device mid-transfer keeps the port in a failed state
 *     until it observes a detach, which is why the ladder starts there;
 *   - a host can also send frames and never configure us: that is the stuck
 *     enumeration this board actually showed (EP0 at NAK, "Device Descriptor
 *     Request Failed"). The watcher answers that with a rebuild, not a detach,
 *     and only after HE36_USB_WATCH_ENUM_MS so a slow BIOS is not punished.
 *   - tud_deinit() + tusb_init() is a complete re-init: usbd_deinit() calls
 *     the class driver's deinit and usbd_init() calls its init, and dcd_init()
 *     re-programs the PHY, the interrupt mask and the endpoint state.
 *
 * Two ladders share this file. After a host has answered once, the watcher's
 * ladder above runs and is bounded by its own attempt count. Before that, the
 * bring-up ladder runs (usb_watch.c, he36_usb_boot_*): a power-up where the
 * host never sees the device is a state with nothing to lose, so it retries -
 * and spends a small budget of chip resets, which is the only operation that
 * repeats the analogue start-up a device-stack rebuild cannot. That budget is
 * kept in the .noinit mailbox across the resets, so it cannot loop.
 */
#include "he36_usb_session.h"
#ifdef HE36_LIBHMK
#include "hid.h"
#endif

#ifdef HE36_USB_SESSION_DESC_STATS
#include "he36_usb_descriptors.h"
#endif

#include "he36_platform.h"
#include "he36_regs.h"
#include "he36_mailbox.h"
#include "he36_usb_hs.h"
#include "he36_usb_watch.h"

#include "tusb.h"
#ifdef HE36_USB_REMOTE_WAKEUP
#include "device/dcd.h"
#include "he36_calibration.h"
#include "he36_settings.h"
#include "he36_usb_power.h"
#include "matrix.h"
#endif

/* core_riscv.h: NVIC->CFGR = NVIC_KEY3 | (1 << 7) requests a system reset. */
#define HE36_NVIC_KEY3 0xBEEF0000u
#define HE36_NVIC_RESET_REQ (1u << 7)

static he36_usb_watch_t s_watch;
static he36_usb_boot_t s_boot;
static he36_usb_session_stats_t s_stats;
static uint16_t s_prev_frame;
static uint8_t s_boot_spent;   /* resets this power-up has spent, mirrored */
static int s_started;
static int s_suspended;
#ifdef HE36_LIBHMK
static bool s_lamp;
static bool s_lamp_silent;
#endif

#ifdef HE36_USB_REMOTE_WAKEUP
static he36_usb_power_t s_power;
static volatile bool s_reset_pending;
static uint32_t s_held[(NUM_KEYS + 31u) / 32u];
static uint32_t s_resume_at, s_native_at_suspend, s_wake_signal_at_attempt;
static bool s_flash_grace, s_resume_injected;
static struct {
    uint32_t suspend, resume, authorized, denied, physical, suppressed;
    uint32_t attempts, accepted, timeouts, confirmed, native, fallback, cancelled;
} s_wake_stats;

static void wake_clear(void)
{
    if (s_power.pending || s_power.waiting || he36_usbhs_wake_active())
        ++s_wake_stats.cancelled;
    he36_usbhs_wake_cancel();
    s_power = (he36_usb_power_t){0};
    s_suspended = 0;
    s_resume_injected = false;
    s_flash_grace = false;
}

void tud_event_hook_cb(uint8_t rhport, uint32_t event, bool in_isr)
{
    (void)rhport;
    (void)in_isr;
    if (event == DCD_EVENT_BUS_RESET || event == DCD_EVENT_UNPLUGGED) {
        he36_usbhs_wake_reset();
        s_reset_pending = true;
    }
}

bool he36_usb_wake_tracking(void)
{
    return s_suspended && !s_reset_pending;
}

void he36_usb_wake_sample(unsigned key, bool press_edge, uint8_t distance)
{
    uint32_t *const held = &s_held[key / 32u];
    const uint32_t mask = 1u << (key % 32u);
    if (*held & mask) {
        if (!press_edge && distance <= 8u)
            *held &= ~mask;
        return;
    }
    if (!press_edge || he36_input_suppressed || he36_cal_guided())
        return;
    ++s_wake_stats.physical;
    if (!he36_usb_power_press(&s_power) && s_power.allowed)
        ++s_wake_stats.suppressed;
}

void he36_usb_wake_input_invalidated(void)
{
    s_power.pending = false;
}

bool he36_usb_flash_deferred(void)
{
    return tud_suspended() || s_suspended || he36_usbhs_wake_active() || s_flash_grace;
}

static void wake_poll(uint32_t now, uint16_t frame, bool mounted)
{
    if (s_reset_pending || (s_suspended && !mounted)) {
        wake_clear();
        s_reset_pending = false;
    }
    if (s_flash_grace && now - s_resume_at >= HE36_RESUME_FLASH_GRACE_MS)
        s_flash_grace = false;
    if (!s_suspended || !mounted || !tud_inited())
        return;
    const bool signaling = he36_usbhs_wake_active();
    if (he36_usb_power_progress(&s_power, frame, now, signaling)) {
        if (!tud_suspended() && !s_reset_pending) {
            /* A real SOF can clear TinyUSB's flag before its callback runs.
             * Converge local state even if that notification was lost. */
            tud_resume_cb();
            return;
        }
        const bool native = he36_usbhs_resume_irqs() != s_native_at_suspend;
        hid_keyboard_queue_barrier();
        /* TinyUSB's thread-context event path serializes its queue with IRQ85.
         * A native SOF that already cleared suspend makes this unnecessary. */
        if (!s_resume_injected && !s_reset_pending && he36_usbhs_confirm_resume()) {
            s_resume_injected = true;
            if (native)
                ++s_wake_stats.native;
            else
                ++s_wake_stats.fallback;
        }
        return;
    }
    if (!tud_suspended())
        return;
    if (he36_usb_power_timeout(&s_power, now)) {
        he36_usbhs_wake_cancel();
        ++s_wake_stats.timeouts;
    }
    if (he36_input_suppressed || he36_cal_guided())
        s_power.pending = false;
    if (!signaling && !s_reset_pending && he36_usb_power_due(&s_power, now)) {
        s_power.pending = false;
        s_power.attempt_at = now;
        ++s_wake_stats.attempts;
        s_wake_signal_at_attempt = he36_usbhs_wake_completed();
        const bool accepted = tud_remote_wakeup();
        s_wake_stats.accepted += accepted;
        /* Even a rejected request is rate-limited until a later physical edge. */
        s_power.waiting = true;
    }
}

void he36_usb_power_status(uint8_t page, uint32_t words[14])
{
    if (page == 0u) {
        words[9] = (tud_suspended() ? 1u : 0u) | (s_suspended ? 2u : 0u) |
            (s_power.allowed ? 4u : 0u) | (s_power.pending ? 8u : 0u) |
            (he36_usbhs_wake_active() ? 16u : 0u) | (s_power.waiting ? 32u : 0u);
        words[10] = s_wake_stats.suspend;
        words[11] = s_wake_stats.resume;
        words[12] = s_wake_stats.authorized;
        words[13] = s_wake_stats.denied;
    } else if (page == 1u) {
        words[10] = s_wake_stats.physical;
        words[11] = s_wake_stats.attempts;
        words[12] = s_wake_stats.accepted;
        words[13] = he36_usbhs_wake_completed();
    } else {
        words[10] = s_wake_stats.timeouts;
        words[11] = s_wake_stats.confirmed;
        words[12] = s_wake_stats.native;
        words[13] = s_wake_stats.fallback;
    }
}
#endif

static void session_reset_chip(void)
{
    /* The same request the fault handler uses. It is a system reset, not a
     * jump: the RCC, the GPIO configuration and the PHY all return to their
     * reset values, which is exactly what makes this the useful last step -
     * it repeats the start-up the digital ladders can only replay. */
    HE36_PFIC->CFGR = HE36_NVIC_KEY3 | HE36_NVIC_RESET_REQ;
    for (;;) {
        /* not reached */
    }
}

/*
 * Record what the PHY thinks the bus is doing while the pull-up is down. It is
 * the only way to tell "the host ignored our detach" from "our detach never
 * happened": USB_SUSPEND[5:4] is the D+/D- line state, and a real detach takes
 * the line out of J. Packed into boot_actions bits 26..29 for the host-side
 * reader (tools/read_state.py).
 */
static void session_note_line(uint32_t shift)
{
    uint32_t line = he36_usbhs_line_state();

    g_he36_mailbox.boot_actions &= ~(0x3u << shift);
    g_he36_mailbox.boot_actions |= line << shift;
}

static void session_reattach(uint32_t hold_ms)
{
    he36_usbhs_pullup(0);
    he36_delay_ms(2u);
    session_note_line(26u);
    he36_delay_ms(hold_ms);
    he36_usbhs_pullup(1);
    he36_delay_ms(2u);
    session_note_line(28u);
    s_stats.reattaches++;
}

static void session_rebuild(void)
{
    /* The controller interrupt can land in the middle of this, and the DCD
     * would then dispatch an event into a device stack that is half torn
     * down. One mask around the whole sequence costs nothing. */
    he36_irq_disable(HE36_IRQ_USBHS);
    /* Do not let a delay pump dispatch events into the stack while it is being
     * torn down or rebuilt. The short reset window is far below the host's
     * enumeration timeout, and the controller is reinitialised immediately. */
    he36_pump_set(0);

    /* Order matters: drop the device stack first so its endpoints and DMA
     * windows are released before the PHY loses its clock. */
#ifdef HE36_USB_REMOTE_WAKEUP
    wake_clear();
    s_reset_pending = false;
#endif
    (void)tud_deinit(HE36_USB_RHPORT);
#ifdef HE36_USB_RELIABLE_KEYBOARD
    hid_keyboard_transport_reset();
#endif
    he36_delay_ms(2u);
    he36_usbhs_soft_reset();
    if (he36_usbhs_clock_enable() != 0) {
        g_he36_mailbox.clock_flags |= 8u;
    } else {
        g_he36_mailbox.clock_flags &= ~8u;
    }
    (void)tud_init(HE36_USB_RHPORT);
    he36_pump_set(he36_usbhs_poll);
    s_suspended = 0;
    /* A rebuild is itself a detach: the host will start over, so give the new
     * enumeration the full delay rather than the remainder of the old one. */
    s_watch.enum_waiting = 0u;
    s_stats.rebuilds++;

    he36_irq_enable(HE36_IRQ_USBHS);
}

void he36_usb_session_begin(uint8_t boot_reboots)
{
    uint16_t frame = he36_usbhs_frame();

    he36_usb_watch_init(&s_watch);
#ifdef HE36_LIBHMK
    s_lamp_silent = false;
#endif
    s_watch.last_frame = frame;
    he36_usb_boot_init(&s_boot, he36_millis(), boot_reboots);
    s_prev_frame = frame;
    s_boot_spent = boot_reboots;
    s_suspended = 0;
    s_stats.reattaches = 0u;
    s_stats.rebuilds = 0u;
    s_stats.reboots = 0u;
    s_stats.frames = 0u;
    s_stats.longest_gap_ms = 0u;
    s_stats.boot_reattaches = 0u;
    s_stats.boot_rebuilds = 0u;
    s_started = 1;
}

#ifdef HE36_LIBHMK
bool he36_usb_session_lamp_silent(void)
{
    return s_lamp_silent;
}

void he36_usb_session_set_lamp(bool enabled)
{
    if (s_lamp == enabled)
        return;
    s_lamp = enabled;
    s_lamp_silent = false;
    if (s_started && !enabled) {
        /* Do not charge time on a power-only lead against recovery deadlines. */
        s_watch.dead = 0u;
        s_watch.attempts = 0u;
        s_watch.gave_up = 0u;
        if (!s_watch.saw_frames)
            he36_usb_boot_init(&s_boot, he36_millis(), s_boot_spent);
    }
}
#endif

void he36_usb_session_poll(void)
{
    uint32_t now;
    uint16_t frame;
    int mounted;
    int traffic;
    int boot_phase;
    he36_usb_action_t action;

    if (s_started == 0) {
        return;
    }

    now = he36_millis();
    frame = he36_usbhs_frame();
    traffic = (frame != s_prev_frame) ? 1 : 0;
    s_prev_frame = frame;
    mounted = tud_mounted() ? 1 : 0;
#ifdef HE36_USB_REMOTE_WAKEUP
    wake_poll(now, frame, mounted != 0);
#else
    /* The stock DCD does not deliver a resume callback here. */
    if (traffic != 0)
        s_suspended = 0;
#endif

#ifdef HE36_LIBHMK
    /* No SOFs are expected on a lamp supply. A cold detach stalls rendering
     * for two seconds and a chip reset restarts the idle timeout. Leave the
     * pull-up asserted for a late host. A failed PHY clock still requires
     * the normal recovery ladder. Real suspend and wake retain their policy. */
    if (s_lamp && !traffic && !s_suspended && !(g_he36_mailbox.clock_flags & 8u)) {
        if (s_watch.saw_frames) {
            if (!s_watch.dead) {
                s_watch.dead = 1u;
                s_watch.dead_since_ms = now;
            } else if (now - s_watch.dead_since_ms >= HE36_USB_WATCH_DEAD_MS) {
                /* Mount can outlive the PC. Hide stale host indicators only
                 * after a true gap, never in the interval between SOFs. */
                s_lamp_silent = true;
                /* A new host gets a fresh enumeration window. */
                s_watch.enum_waiting = 0u;
            }
        }
        return;
    }
    s_lamp_silent = false;
#endif
    /* Every frame still drives the stuck-enumeration and late-host checks. */
    action = he36_usb_watch_step(&s_watch, now, frame, s_suspended, mounted);

    if (s_watch.saw_frames == 0u) {
        he36_usb_action_t bringup = he36_usb_boot_step(&s_boot, now, traffic,
                                                       mounted, s_suspended);

        if (bringup != HE36_USB_ACT_NONE) {
            action = bringup;
        }
    } else if (s_boot_spent != 0u) {
        /* A host answered, so this power-up is not the cold-start failure any
         * more. Refund the budget: a later re-plug deserves a full one. */
        s_boot_spent = 0u;
        g_he36_mailbox.boot_reboots = 0u;
        g_he36_mailbox.seq++;
    }

    s_stats.frames = s_watch.frames;
    s_stats.longest_gap_ms = s_watch.longest_gap_ms;

    if (s_watch.saw_frames == 0u) {
        switch (action) {
        case HE36_USB_ACT_REATTACH:
            s_stats.boot_reattaches++;
            break;
        case HE36_USB_ACT_REBUILD:
            s_stats.boot_rebuilds++;
            break;
        default:
            break;
        }
    }

    /* Before a host has spoken, a detach has to look like a cable removal to a
     * hub that may already have failed the port; afterwards it only has to be
     * long enough to be seen. */
    boot_phase = (s_watch.saw_frames == 0u) ? 1 : 0;

    switch (action) {
    case HE36_USB_ACT_REATTACH:
        /*
         * A cold crystal can take seconds to start, and the clock stage has a
         * finite budget: it latches the HSI fallback and records it in
         * clock_flags bit 3. A USBHS link clocked from HSI (+-1%) can never
         * complete a high-speed handshake, so a one-shot analogue probe must not
         * decide the fate of the whole power-up. Re-probe on every bring-up
         * cycle and rebuild the stack the moment the real reference appears.
         */
        if (boot_phase != 0 && (g_he36_mailbox.clock_flags & 8u) != 0u &&
            he36_usbhs_clock_enable() == 0) {
            g_he36_mailbox.clock_flags &= ~8u;
            g_he36_mailbox.seq++;
            s_stats.boot_rebuilds++;
            session_rebuild();
            break;
        }
        session_reattach(boot_phase != 0 ? HE36_USB_SESSION_COLD_DETACH_MS
                                         : HE36_USB_SESSION_DETACH_MS);
        break;
    case HE36_USB_ACT_REBUILD:
        session_rebuild();
        break;
    case HE36_USB_ACT_REBOOT:
        s_stats.reboots++;
        if (s_watch.saw_frames == 0u) {
            /* Keep the spent resets where the next boot can read them, before
             * the reset erases nothing but this stack. */
            s_boot_spent = he36_usb_boot_reboots(&s_boot);
            g_he36_mailbox.boot_reboots = s_boot_spent;
            g_he36_mailbox.seq++;
        } else {
            /* If the reset request is somehow refused, do not try it again. */
            s_watch.gave_up = 1u;
        }
        session_reset_chip();
        break;
    default:
        break;
    }
}

void he36_usb_session_stats(he36_usb_session_stats_t *out)
{
    if (out == 0) {
        return;
    }
    *out = s_stats;
}

/*
 * TinyUSB hooks. A host that suspends an idle keyboard stops sending frames,
 * which is indistinguishable from an unplug by the frame counter alone: the
 * library tells us which of the two happened.
 */
void tud_suspend_cb(bool remote_wakeup_en)
{
#ifdef HE36_USB_REMOTE_WAKEUP
    if (s_reset_pending || !tud_mounted() || !tud_suspended() || s_suspended)
        return;
    s_power = (he36_usb_power_t){
        .since = he36_millis(), .frame = he36_usbhs_frame(), .allowed = remote_wakeup_en,
    };
    for (unsigned key = 0; key < NUM_KEYS; ++key) {
        if ((key & 31u) == 0u)
            s_held[key / 32u] = 0u;
        if (key_matrix[key].is_pressed || key_matrix[key].distance > 8u)
            s_held[key / 32u] |= 1u << (key % 32u);
    }
    s_native_at_suspend = he36_usbhs_resume_irqs();
    ++s_wake_stats.suspend;
    s_wake_stats.authorized += remote_wakeup_en;
    s_wake_stats.denied += !remote_wakeup_en;
    hid_keyboard_suspend_boundary();
#else
    (void)remote_wakeup_en;
#ifdef HE36_USB_KEYBOARD_TRANSITION_QUEUE
    hid_keyboard_queue_barrier();
#endif
#endif
    s_suspended = 1;
}

void tud_resume_cb(void)
{
#ifdef HE36_USB_REMOTE_WAKEUP
    if (!s_suspended || s_reset_pending)
        return;
    ++s_wake_stats.resume;
    s_wake_stats.confirmed += s_power.waiting && !he36_usbhs_wake_active() &&
                             s_wake_signal_at_attempt != he36_usbhs_wake_completed();
    he36_usbhs_wake_cancel();
    s_power = (he36_usb_power_t){0};
    s_resume_injected = false;
    s_flash_grace = true;
    s_resume_at = he36_millis();
    hid_keyboard_queue_barrier();
#endif
    s_suspended = 0;
}

void tud_mount_cb(void)
{
#ifdef HE36_USB_REMOTE_WAKEUP
    wake_clear();
    s_reset_pending = false;
#endif
    s_suspended = 0;
#ifdef HE36_LIBHMK
    hid_reset_reports();
#endif
#ifdef HE36_USB_SESSION_DESC_STATS
    he36_usb_desc_note_mount();
#endif
}

void tud_umount_cb(void)
{
#ifdef HE36_USB_REMOTE_WAKEUP
    wake_clear();
    s_reset_pending = false;
#endif
#ifdef HE36_USB_RELIABLE_KEYBOARD
    hid_keyboard_transport_reset();
#endif
    /* The host dropped us. Let the frame counter decide when it is really
     * gone; a umount event alone is often followed by a re-enumeration. */
}
