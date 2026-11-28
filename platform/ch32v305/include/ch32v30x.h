/*
 * HE36 Reloaded - minimal stand-in for the WCH ch32v30x.h header.
 *
 * TinyUSB's WCH device drivers include <ch32v30x.h> when CFG_TUSB_MCU is
 * OPT_MCU_CH32V307 and expect the controller register block, its base address
 * and the NVIC_EnableIRQ/NVIC_DisableIRQ calls. Everything else they need (all
 * the USB*_ bit masks) they define themselves in ch32_usbhs_reg.h /
 * ch32_usbfs_reg.h.
 *
 * This image builds the full-speed driver (dcd_ch32_usbfs.c, USBOTG_FS), but
 * the high-speed block stays here so the USBHS experiment remains compilable
 * from the same tree.
 *
 * The register layout below is copied field for field from the WCH SDK
 * header EVT/EXAM/SRC/Peripheral/inc/ch32v30x.h (commit 8b3699d, lines
 * 766-896) so the endpoint aliases in the driver resolve to the documented
 * offsets. Nothing here is invented: gaps and padding come from the SDK.
 */
#ifndef HE36_CH32V30X_H
#define HE36_CH32V30X_H

#include <stdint.h>
#include "he36_regs.h"

#ifndef __IO
#define __IO volatile
#endif

typedef struct {
    __IO uint8_t  CONTROL;
    __IO uint8_t  HOST_CTRL;
    __IO uint8_t  INT_EN;
    __IO uint8_t  DEV_AD;
    __IO uint16_t FRAME_NO;
    __IO uint8_t  SUSPEND;
    __IO uint8_t  RESERVED0;
    __IO uint8_t  SPEED_TYPE;
    __IO uint8_t  MIS_ST;
    __IO uint8_t  INT_FG;
    __IO uint8_t  INT_ST;
    __IO uint16_t RX_LEN;
    __IO uint16_t RESERVED1;
    __IO uint32_t ENDP_CONFIG;
    __IO uint32_t ENDP_TYPE;
    __IO uint32_t BUF_MODE;
    __IO uint32_t UEP0_DMA;
    __IO uint32_t UEP1_RX_DMA;
    __IO uint32_t UEP2_RX_DMA;
    __IO uint32_t UEP3_RX_DMA;
    __IO uint32_t UEP4_RX_DMA;
    __IO uint32_t UEP5_RX_DMA;
    __IO uint32_t UEP6_RX_DMA;
    __IO uint32_t UEP7_RX_DMA;
    __IO uint32_t UEP8_RX_DMA;
    __IO uint32_t UEP9_RX_DMA;
    __IO uint32_t UEP10_RX_DMA;
    __IO uint32_t UEP11_RX_DMA;
    __IO uint32_t UEP12_RX_DMA;
    __IO uint32_t UEP13_RX_DMA;
    __IO uint32_t UEP14_RX_DMA;
    __IO uint32_t UEP15_RX_DMA;
    __IO uint32_t UEP1_TX_DMA;
    __IO uint32_t UEP2_TX_DMA;
    __IO uint32_t UEP3_TX_DMA;
    __IO uint32_t UEP4_TX_DMA;
    __IO uint32_t UEP5_TX_DMA;
    __IO uint32_t UEP6_TX_DMA;
    __IO uint32_t UEP7_TX_DMA;
    __IO uint32_t UEP8_TX_DMA;
    __IO uint32_t UEP9_TX_DMA;
    __IO uint32_t UEP10_TX_DMA;
    __IO uint32_t UEP11_TX_DMA;
    __IO uint32_t UEP12_TX_DMA;
    __IO uint32_t UEP13_TX_DMA;
    __IO uint32_t UEP14_TX_DMA;
    __IO uint32_t UEP15_TX_DMA;
    __IO uint16_t UEP0_MAX_LEN;
    __IO uint16_t RESERVED2;
    __IO uint16_t UEP1_MAX_LEN;
    __IO uint16_t RESERVED3;
    __IO uint16_t UEP2_MAX_LEN;
    __IO uint16_t RESERVED4;
    __IO uint16_t UEP3_MAX_LEN;
    __IO uint16_t RESERVED5;
    __IO uint16_t UEP4_MAX_LEN;
    __IO uint16_t RESERVED6;
    __IO uint16_t UEP5_MAX_LEN;
    __IO uint16_t RESERVED7;
    __IO uint16_t UEP6_MAX_LEN;
    __IO uint16_t RESERVED8;
    __IO uint16_t UEP7_MAX_LEN;
    __IO uint16_t RESERVED9;
    __IO uint16_t UEP8_MAX_LEN;
    __IO uint16_t RESERVED10;
    __IO uint16_t UEP9_MAX_LEN;
    __IO uint16_t RESERVED11;
    __IO uint16_t UEP10_MAX_LEN;
    __IO uint16_t RESERVED12;
    __IO uint16_t UEP11_MAX_LEN;
    __IO uint16_t RESERVED13;
    __IO uint16_t UEP12_MAX_LEN;
    __IO uint16_t RESERVED14;
    __IO uint16_t UEP13_MAX_LEN;
    __IO uint16_t RESERVED15;
    __IO uint16_t UEP14_MAX_LEN;
    __IO uint16_t RESERVED16;
    __IO uint16_t UEP15_MAX_LEN;
    __IO uint16_t RESERVED17;
    __IO uint16_t UEP0_TX_LEN;
    __IO uint8_t  UEP0_TX_CTRL;
    __IO uint8_t  UEP0_RX_CTRL;
    __IO uint16_t UEP1_TX_LEN;
    __IO uint8_t  UEP1_TX_CTRL;
    __IO uint8_t  UEP1_RX_CTRL;
    __IO uint16_t UEP2_TX_LEN;
    __IO uint8_t  UEP2_TX_CTRL;
    __IO uint8_t  UEP2_RX_CTRL;
    __IO uint16_t UEP3_TX_LEN;
    __IO uint8_t  UEP3_TX_CTRL;
    __IO uint8_t  UEP3_RX_CTRL;
    __IO uint16_t UEP4_TX_LEN;
    __IO uint8_t  UEP4_TX_CTRL;
    __IO uint8_t  UEP4_RX_CTRL;
    __IO uint16_t UEP5_TX_LEN;
    __IO uint8_t  UEP5_TX_CTRL;
    __IO uint8_t  UEP5_RX_CTRL;
    __IO uint16_t UEP6_TX_LEN;
    __IO uint8_t  UEP6_TX_CTRL;
    __IO uint8_t  UEP6_RX_CTRL;
    __IO uint16_t UEP7_TX_LEN;
    __IO uint8_t  UEP7_TX_CTRL;
    __IO uint8_t  UEP7_RX_CTRL;
    __IO uint16_t UEP8_TX_LEN;
    __IO uint8_t  UEP8_TX_CTRL;
    __IO uint8_t  UEP8_RX_CTRL;
    __IO uint16_t UEP9_TX_LEN;
    __IO uint8_t  UEP9_TX_CTRL;
    __IO uint8_t  UEP9_RX_CTRL;
    __IO uint16_t UEP10_TX_LEN;
    __IO uint8_t  UEP10_TX_CTRL;
    __IO uint8_t  UEP10_RX_CTRL;
    __IO uint16_t UEP11_TX_LEN;
    __IO uint8_t  UEP11_TX_CTRL;
    __IO uint8_t  UEP11_RX_CTRL;
    __IO uint16_t UEP12_TX_LEN;
    __IO uint8_t  UEP12_TX_CTRL;
    __IO uint8_t  UEP12_RX_CTRL;
    __IO uint16_t UEP13_TX_LEN;
    __IO uint8_t  UEP13_TX_CTRL;
    __IO uint8_t  UEP13_RX_CTRL;
    __IO uint16_t UEP14_TX_LEN;
    __IO uint8_t  UEP14_TX_CTRL;
    __IO uint8_t  UEP14_RX_CTRL;
    __IO uint16_t UEP15_TX_LEN;
    __IO uint8_t  UEP15_TX_CTRL;
    __IO uint8_t  UEP15_RX_CTRL;
} USBHSD_TypeDef;

/*
 * USB1 full-speed device controller (USBOTG_FS in the SDK header), copied
 * field for field from ch32v30x.h lines 978-1029 of the same commit. TinyUSB's
 * dcd_ch32_usbfs.c indexes UEP0_DMA..UEP7_DMA as a uint32 array and
 * UEP0_TX_LEN..UEP7_TX_LEN with a stride of two halfwords, so the packing of
 * the TX_LEN/TX_CTRL/RX_CTRL triples has to match the SDK exactly.
 */
typedef struct {
    __IO uint8_t  BASE_CTRL;
    __IO uint8_t  UDEV_CTRL;
    __IO uint8_t  INT_EN;
    __IO uint8_t  DEV_ADDR;
    __IO uint8_t  RESERVE0;
    __IO uint8_t  MIS_ST;
    __IO uint8_t  INT_FG;
    __IO uint8_t  INT_ST;
    __IO uint16_t RX_LEN;
    __IO uint16_t RESERVE1;
    __IO uint8_t  UEP4_1_MOD;
    __IO uint8_t  UEP2_3_MOD;
    __IO uint8_t  UEP5_6_MOD;
    __IO uint8_t  UEP7_MOD;
    __IO uint32_t UEP0_DMA;
    __IO uint32_t UEP1_DMA;
    __IO uint32_t UEP2_DMA;
    __IO uint32_t UEP3_DMA;
    __IO uint32_t UEP4_DMA;
    __IO uint32_t UEP5_DMA;
    __IO uint32_t UEP6_DMA;
    __IO uint32_t UEP7_DMA;
    __IO uint16_t UEP0_TX_LEN;
    __IO uint8_t  UEP0_TX_CTRL;
    __IO uint8_t  UEP0_RX_CTRL;
    __IO uint16_t UEP1_TX_LEN;
    __IO uint8_t  UEP1_TX_CTRL;
    __IO uint8_t  UEP1_RX_CTRL;
    __IO uint16_t UEP2_TX_LEN;
    __IO uint8_t  UEP2_TX_CTRL;
    __IO uint8_t  UEP2_RX_CTRL;
    __IO uint16_t UEP3_TX_LEN;
    __IO uint8_t  UEP3_TX_CTRL;
    __IO uint8_t  UEP3_RX_CTRL;
    __IO uint16_t UEP4_TX_LEN;
    __IO uint8_t  UEP4_TX_CTRL;
    __IO uint8_t  UEP4_RX_CTRL;
    __IO uint16_t UEP5_TX_LEN;
    __IO uint8_t  UEP5_TX_CTRL;
    __IO uint8_t  UEP5_RX_CTRL;
    __IO uint16_t UEP6_TX_LEN;
    __IO uint8_t  UEP6_TX_CTRL;
    __IO uint8_t  UEP6_RX_CTRL;
    __IO uint16_t UEP7_TX_LEN;
    __IO uint8_t  UEP7_TX_CTRL;
    __IO uint8_t  UEP7_RX_CTRL;
    __IO uint32_t RESERVE2;
    __IO uint32_t OTG_CR;
    __IO uint32_t OTG_SR;
} USBFSD_TypeDef;

#define USBFS_BASE HE36_USBFS_BASE
#define USBFSD     ((USBFSD_TypeDef *)USBFS_BASE)
/* The WCH SDK calls the same block USBOTG_FS and names the vector both ways. */
#define USBOTG_FS  USBFSD
#define USBFS_BASE_USED 1
#define USBFS_IRQn ((int)HE36_IRQ_USBFS)
#define OTG_FS_IRQn USBFS_IRQn

#define USBHS_BASE HE36_USBHS_BASE
#define USBHSD     ((USBHSD_TypeDef *)USBHS_BASE)
#define USBHS_IRQn ((int)HE36_IRQ_USBHS)

static inline void NVIC_EnableIRQ(int irq)
{
    he36_irq_enable((unsigned)irq);
}

static inline void NVIC_DisableIRQ(int irq)
{
    he36_irq_disable((unsigned)irq);
}

#endif /* HE36_CH32V30X_H */