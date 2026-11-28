/*
 * HE36 Reloaded - USB1 full-speed controller clock and interrupt wiring.
 *
 * See include/he36_usb_fs.h for why this board uses USBFS and not USBHS.
 */
#include "he36_usb_fs.h"

#include "he36_platform.h"
#include "he36_regs.h"
#include "ch32v30x.h"

#include "device/dcd.h"

#define HE36_USBFS_CTRL_CLR_ALL (1u << 1)

/* INT_FG flag bits in device mode (ch32_usbfs_reg.h). */
#define HE36_USBFS_INT_FG_BUS_RST  (1u << 0)
#define HE36_USBFS_INT_FG_TRANSFER (1u << 1)
#define HE36_USBFS_INT_FG_SUSPEND  (1u << 2)

/*
 * The USB PLL reference is the crystal, so the crystal has to be running
 * before the PLL is asked to lock. On a warm restart (the debugger resets the
 * core without resetting the RCC) nothing guarantees that, and a USB
 * controller clocked from a dead reference asserts the device pull-up but
 * never answers a host request.
 */
static int hse_running(void)
{
    uint32_t i;

    if ((HE36_RCC->CTLR & HE36_RCC_CTLR_HSERDY) != 0u) {
        return 0;
    }

    HE36_RCC->CTLR &= ~HE36_RCC_CTLR_HSEBYP;
    HE36_RCC->CTLR |= HE36_RCC_CTLR_HSEON;

    for (i = 0u; i < 200u; i++) {
        if ((HE36_RCC->CTLR & HE36_RCC_CTLR_HSERDY) != 0u) {
            return 0;
        }
        he36_delay_us(1000u);
    }

    return -1;
}

int he36_usbfs_clock_enable(void)
{
    uint32_t cfgr0;
    uint32_t cfgr2;
    uint32_t want;
    uint32_t i;
    int hse = hse_running();

    /* USBFS clock prescaler: PLL/3 (144 MHz / 3 = 48.000 MHz). */
    cfgr0 = HE36_RCC->CFGR0;
    cfgr0 &= ~HE36_RCC_CFGR0_USBFS_DIV_MASK;
    cfgr0 |= HE36_RCC_CFGR0_USBFS_DIV3;
    HE36_RCC->CFGR0 = cfgr0;

    /* USB PLL: crystal reference, 4 MHz, divided by 2, PHY alive, and the
     * 48 MHz controller clock taken from the PHY - the vendor sequence. */
    cfgr2 = HE36_RCC->CFGR2;
    cfgr2 &= ~(HE36_RCC_CFGR2_USBPLL_DIV_MASK | HE36_RCC_CFGR2_USBREF_MASK |
               HE36_RCC_CFGR2_USBPHY_ALIVE | HE36_RCC_CFGR2_USB48M_PHY |
               HE36_RCC_CFGR2_USBPLL_SRC_HSI);
    if (hse == 0) {
        cfgr2 |= HE36_RCC_CFGR2_USBPLL_SRC_HSE;
    } else {
        cfgr2 |= HE36_RCC_CFGR2_USBPLL_SRC_HSI;
    }
    cfgr2 |= HE36_RCC_CFGR2_USBPLL_DIV2 | HE36_RCC_CFGR2_USBREF_4M |
             HE36_RCC_CFGR2_USBPHY_ALIVE | HE36_RCC_CFGR2_USB48M_PHY;
    HE36_RCC->CFGR2 = cfgr2;

    HE36_RCC->AHBPCENR |= HE36_RCC_AHB_USBFSEN;

    /* Give the PHY PLL time to lock before the controller is allowed to run. */
    he36_delay_us(200);

    want = HE36_RCC_CFGR2_USBPLL_DIV2 | HE36_RCC_CFGR2_USBREF_4M |
           HE36_RCC_CFGR2_USBPHY_ALIVE | HE36_RCC_CFGR2_USB48M_PHY;

    for (i = 0u; i < 10u; i++) {
        if ((HE36_RCC->CFGR2 & want) == want) {
            break;
        }
        HE36_RCC->CFGR2 = cfgr2;
        he36_delay_us(100u);
    }

    return (hse == 0) ? 0 : -1;
}

void he36_usbfs_soft_reset(void)
{
    USBFSD->BASE_CTRL = HE36_USBFS_CTRL_CLR_ALL;
    he36_delay_us(10);
    USBFSD->BASE_CTRL = 0;
    he36_delay_us(10);
}

uint32_t he36_usbfs_status(void)
{
    return (uint32_t)USBFSD->BASE_CTRL | ((uint32_t)USBFSD->MIS_ST << 8) |
           ((uint32_t)USBFSD->INT_FG << 16);
}

static volatile uint32_t s_irq_count;
static volatile uint32_t s_bus_reset_count;
static volatile uint32_t s_suspend_count;
static volatile uint32_t s_transfer_count;

/* IRQn 83 (USBFS) lands here; the DCD ignores the rhport argument. */
void USBFS_IRQHandler(void)
{
    uint8_t flags = USBFSD->INT_FG;

    s_irq_count++;
    if ((flags & HE36_USBFS_INT_FG_BUS_RST) != 0u) {
        s_bus_reset_count++;
    }
    if ((flags & HE36_USBFS_INT_FG_SUSPEND) != 0u) {
        s_suspend_count++;
    }
    if ((flags & HE36_USBFS_INT_FG_TRANSFER) != 0u) {
        s_transfer_count++;
    }

    dcd_int_handler(0);
}

void he36_usbfs_snapshot(uint32_t out[8])
{
    out[0] = (uint32_t)USBFSD->BASE_CTRL | ((uint32_t)USBFSD->UDEV_CTRL << 8) |
             ((uint32_t)USBFSD->INT_EN << 16) | ((uint32_t)USBFSD->DEV_ADDR << 24);
    out[1] = (uint32_t)USBFSD->MIS_ST | ((uint32_t)USBFSD->INT_FG << 8) |
             ((uint32_t)USBFSD->INT_ST << 16);
    out[2] = (uint32_t)USBFSD->RX_LEN;
    out[3] = (uint32_t)USBFSD->UEP0_DMA;
    out[4] = s_irq_count;
    out[5] = s_bus_reset_count;
    out[6] = s_suspend_count;
    out[7] = s_transfer_count;
}