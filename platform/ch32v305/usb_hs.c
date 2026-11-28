/*
 * HE36 Reloaded - USBHS clock, PHY and interrupt wiring.
 *
 * Clock sequence from the WCH SDK's USBHS_RCC_Init()
 * (EVT/EXAM/USB/USBHS/DEVICE/.../ch32v30x_usbhs_device.c, commit 8b3699d):
 *   USB PLL source HSE -> PLL divide by 2 -> 4 MHz reference -> PHY PLL
 *   alive -> 48 MHz source -> USBHS AHB clock.
 *
 * The 48 MHz source is the one setting that is measured rather than assumed.
 * The vendor sequence takes it from the PHY (CFGR2 bit 31 = 1); PLLCLK/3 is
 * 144 MHz / 3 = 48.000 MHz exactly and is the alternative. HE36_USB48M_FROM_PHY
 * selects between them at build time because this board has not yet been shown
 * to accept either: with the USB2 pins cabled to a host the controller must
 * see a bus reset, and no reading has yet been taken in that state.
 *
 * Every step writes RCC_CFGR2; the bit positions match ch32v30x_rcc.h
 * (RCC_USBPLL_Div2 = 1 at [24], RCC_USBHSPLLCKREFCLK_4M = 1 at [28], USBPHY
 * PLL enable [30], 48 MHz from USBPHY [31]).
 */
#include "he36_usb_hs.h"
#include "he36_usb_session.h"

#include "he36_platform.h"
#include "he36_regs.h"
#include "ch32v30x.h"

#include "device/dcd.h"
#include "tusb.h"

_Static_assert(TUD_OPT_RHPORT == HE36_USB_RHPORT,
               "TinyUSB root port must match the WCH USBHS event routing");

#ifndef HE36_USB48M_FROM_PHY
#define HE36_USB48M_FROM_PHY 1
#endif

#define HE36_USBHS_CONTROL_ALL_CLR   (1u << 1)
#define HE36_USBHS_CONTROL_FORCE_RST (1u << 2)
/* ch32_usbhs_reg.h: USBHS_DEV_PU_EN is bit 4 of CONTROL. */
#define HE36_USBHS_CONTROL_PU_EN     (1u << 4)

/* USBHS INT_FG flags, ch32_usbhs_reg.h. */
#define HE36_USBHS_FLAG_BUS_RST   (1u << 0)
#define HE36_USBHS_FLAG_TRANSFER  (1u << 1)
#define HE36_USBHS_FLAG_SUSPEND   (1u << 2)
#define HE36_USBHS_FLAG_SETUP     (1u << 5)
#define HE36_USBHS_FLAG_ISO       (1u << 6)

/*
 * The PHY PLL is driven from the crystal, so the crystal has to be running
 * before the PLL is asked to lock. Nothing here may assume it is: a system
 * reset - NRST, the watchdog, the debugger's reset, the fault handler - returns
 * the RCC to its reset values (measured: CTLR 0x00006483 after reset halt), and
 * the clock stage's own probe has a finite budget. A board whose crystal needs
 * longer than that budget arrives here with HSERDY clear, and a USB controller
 * clocked from a dead reference asserts the device pull-up but never answers a
 * host request - which Windows reports as "Device Descriptor Request Failed",
 * exactly the state after which a port stays disabled until a real detach.
 *
 * The budget is one second, not the 200 ms it used to be. The cost of waiting
 * is one second of boot on a board whose crystal is dead; the cost of not
 * waiting is a keyboard that is invisible until it is power-cycled.
 */
#define HE36_USBHS_HSE_WAIT_MS 1000u

static int hse_running(void)
{
    uint32_t i;

    if ((HE36_RCC->CTLR & HE36_RCC_CTLR_HSERDY) != 0u) {
        return 0;
    }

    HE36_RCC->CTLR &= ~HE36_RCC_CTLR_HSEBYP;
    HE36_RCC->CTLR |= HE36_RCC_CTLR_HSEON;

    for (i = 0u; i < HE36_USBHS_HSE_WAIT_MS; i++) {
        if ((HE36_RCC->CTLR & HE36_RCC_CTLR_HSERDY) != 0u) {
            return 0;
        }
        he36_delay_us(1000u);
    }

    return -1;
}

int he36_usbhs_clock_enable(void)
{
    uint32_t cfgr2;
    uint32_t i;
    int hse = hse_running();

    cfgr2 = HE36_RCC->CFGR2;
    cfgr2 &= ~(HE36_RCC_CFGR2_USBPLL_DIV_MASK | HE36_RCC_CFGR2_USBREF_MASK
               | HE36_RCC_CFGR2_USBPHY_ALIVE | HE36_RCC_CFGR2_USB48M_PHY
               | HE36_RCC_CFGR2_USBPLL_SRC_HSI);
    if (hse == 0) {
        cfgr2 |= HE36_RCC_CFGR2_USBPLL_SRC_HSE;
    } else {
        /* No crystal: HSI keeps the controller testable, but +-1% is far
         * outside the +-500 ppm a high-speed link needs, so this cannot
         * enumerate reliably and is reported as a failure. */
        cfgr2 |= HE36_RCC_CFGR2_USBPLL_SRC_HSI;
    }
    cfgr2 |= HE36_RCC_CFGR2_USBPLL_DIV2 | HE36_RCC_CFGR2_USBREF_4M;
    cfgr2 |= HE36_RCC_CFGR2_USBPHY_ALIVE;
#if HE36_USB48M_FROM_PHY
    cfgr2 |= HE36_RCC_CFGR2_USB48M_PHY;
#else
    cfgr2 |= HE36_RCC_CFGR2_USB48M_PLL;
#endif
    HE36_RCC->CFGR2 = cfgr2;

    HE36_RCC->AHBPCENR |= HE36_RCC_AHB_USBHSEN;

    /* The PHY PLL needs to lock before the controller is allowed to run. */
    he36_delay_us(200);

    for (i = 0u; i < 10u; i++) {
        if ((HE36_RCC->CFGR2 &
             (HE36_RCC_CFGR2_USBPLL_DIV2 | HE36_RCC_CFGR2_USBREF_4M |
              HE36_RCC_CFGR2_USBPHY_ALIVE)) ==
            (HE36_RCC_CFGR2_USBPLL_DIV2 | HE36_RCC_CFGR2_USBREF_4M |
             HE36_RCC_CFGR2_USBPHY_ALIVE)) {
            break;
        }
        HE36_RCC->CFGR2 = cfgr2;
        he36_delay_us(100u);
    }

    return (hse == 0) ? 0 : -1;
}

void he36_usbhs_soft_reset(void)
{
    USBHSD->CONTROL = HE36_USBHS_CONTROL_ALL_CLR | HE36_USBHS_CONTROL_FORCE_RST;
    he36_delay_us(10);
    USBHSD->CONTROL = 0;
    he36_delay_us(10);
}

/*
 * Host liveness. FRAME_NO counts the frames (SOFs) the host sends: 8000 per
 * second at high speed, 1000 at full speed, and zero when nobody is on the
 * other end of the cable. It is the only "is the host still there" signal this
 * controller offers without an interrupt, because the DCD's suspend flag only
 * fires on a graceful suspend, not on a pulled cable.
 */
uint16_t he36_usbhs_frame(void)
{
    return (uint16_t)(USBHSD->FRAME_NO & 0x07FFu);
}

/*
 * D+ pull-up. TinyUSB's WCH USBHS port does not implement dcd_connect()/
 * dcd_disconnect(), so tud_connect()/tud_disconnect() are silent no-ops here
 * and a host that has marked the port failed never sees a detach. Writing the
 * bit is what produces a real electrical detach, which is the only event that
 * makes a host enumerate the device from scratch.
 */
void he36_usbhs_pullup(int on)
{
    if (on) {
        USBHSD->CONTROL = (uint8_t)(USBHSD->CONTROL | HE36_USBHS_CONTROL_PU_EN);
    } else {
        USBHSD->CONTROL = (uint8_t)(USBHSD->CONTROL & ~HE36_USBHS_CONTROL_PU_EN);
    }
}

/*
 * The D+/D- line state the PHY reports: USB_SUSPEND[5:4], read-only. 0 is SE0
 * (no device or a reset), 1 is J (idle full-speed), 2 is K. Sampling it while
 * the pull-up is down is the only way to prove a detach actually reached the
 * wire without a scope (D-041).
 */
uint32_t he36_usbhs_line_state(void)
{
    return ((uint32_t)USBHSD->SUSPEND >> 4) & 0x3u;
}

uint32_t he36_usbhs_status(void)
{
    return ((uint32_t)USBHSD->MIS_ST << 24) | ((uint32_t)USBHSD->INT_FG << 16)
           | ((uint32_t)USBHSD->HOST_CTRL << 8) | (uint32_t)USBHSD->CONTROL;
}

static volatile uint32_t s_irq_count;
static volatile uint32_t s_bus_reset_count;
static volatile uint32_t s_suspend_count;
static volatile uint32_t s_transfer_count;

#define HE36_USBHS_FLAG_SERVICE_MASK                                          \
    (HE36_USBHS_FLAG_BUS_RST | HE36_USBHS_FLAG_TRANSFER |                    \
     HE36_USBHS_FLAG_SUSPEND | HE36_USBHS_FLAG_SETUP | HE36_USBHS_FLAG_ISO)

/*
 * One service pass. The controller latches a flag until software writes it
 * back, so this may be called as often as the main loop likes; it never sees
 * the same flag twice.
 */
static void usbhs_service(void)
{
    uint8_t const fg = USBHSD->INT_FG;

    s_irq_count++;
    if ((fg & HE36_USBHS_FLAG_BUS_RST) != 0u) {
        s_bus_reset_count++;
    }
    if ((fg & HE36_USBHS_FLAG_SUSPEND) != 0u) {
        s_suspend_count++;
    }
    if ((fg & (HE36_USBHS_FLAG_TRANSFER | HE36_USBHS_FLAG_SETUP)) != 0u) {
        s_transfer_count++;
    }
    dcd_int_handler(HE36_USB_RHPORT);
}

/* IRQn 85 (USBHS) lands here; the DCD ignores the rhport argument. */
void USBHS_IRQHandler(void)
{
    usbhs_service();
}

/*
 * Polled service path.
 *
 * Hardware bring-up measured INT_FG holding latched BUS_RST/SUSPEND/SETUP
 * flags while the PFIC never raised IRQn 85 again after a single delivery, so
 * the controller cannot be relied on to be serviced by an interrupt. TinyUSB's
 * device state machine does not care which context calls dcd_int_handler(), so
 * the main loop drives it directly and the interrupt stays wired as a bonus
 * path. Both entry points share usbhs_service(), so the counters count events,
 * not deliveries.
 */
void he36_usbhs_poll(void)
{
    if ((USBHSD->INT_FG & HE36_USBHS_FLAG_SERVICE_MASK) == 0u) {
        return;
    }

    /* Keep the (possible) interrupt path from entering the DCD at the same
     * time; the PFIC has no priority-based exclusion here. */
    he36_irq_disable(HE36_IRQ_USBHS);
    usbhs_service();
    he36_irq_enable(HE36_IRQ_USBHS);
}

void he36_usbhs_snapshot(uint32_t out[8])
{
    out[0] = (uint32_t)USBHSD->CONTROL | ((uint32_t)USBHSD->HOST_CTRL << 8) |
             ((uint32_t)USBHSD->INT_EN << 16);
    out[1] = (uint32_t)USBHSD->FRAME_NO | ((uint32_t)USBHSD->SUSPEND << 16);
    out[2] = (uint32_t)USBHSD->SPEED_TYPE | ((uint32_t)USBHSD->MIS_ST << 8) |
             ((uint32_t)USBHSD->INT_FG << 16) | ((uint32_t)USBHSD->INT_ST << 24);
    out[3] = (s_bus_reset_count & 0xFFFFu) | (s_irq_count << 16);
    out[4] = (s_transfer_count & 0xFFFFu) | (s_suspend_count << 16);
    out[5] = (uint32_t)USBHSD->ENDP_CONFIG;
    out[6] = (uint32_t)USBHSD->UEP0_DMA;
    out[7] = (uint32_t)USBHSD->DEV_AD | ((uint32_t)USBHSD->RX_LEN << 16);
}