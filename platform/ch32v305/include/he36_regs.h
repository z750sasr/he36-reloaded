/*
 * HE36 Reloaded - CH32V305 register definitions used by this firmware.
 *
 * Only the peripherals this project touches are described. Offsets match the
 * CH32V30x reference manual and were cross-checked against the WCH SDK header
 * EVT/EXAM/SRC/Peripheral/inc/ch32v30x.h (commit 8b3699d).
 */
#ifndef HE36_REGS_H
#define HE36_REGS_H

#include <stdint.h>
#include <stddef.h>

#define HE36_REG32(addr) (*(volatile uint32_t *)(addr))

/* ---------------- reset and clock control (0x40021000) ---------------- */
typedef struct {
    volatile uint32_t CTLR;
    volatile uint32_t CFGR0;
    volatile uint32_t INTR;
    volatile uint32_t APB2PRSTR;
    volatile uint32_t APB1PRSTR;
    volatile uint32_t AHBPCENR;
    volatile uint32_t APB2PCENR;
    volatile uint32_t APB1PCENR;
    volatile uint32_t BDCTLR;
    volatile uint32_t RSTSCKR;
    volatile uint32_t AHBRSTR;
    volatile uint32_t CFGR2;
} he36_rcc_regs_t;

#define HE36_RCC ((he36_rcc_regs_t *)0x40021000u)

#define HE36_RCC_CTLR_HSION     (1u << 0)
#define HE36_RCC_CTLR_HSIRDY    (1u << 1)
#define HE36_RCC_CTLR_HSEON     (1u << 16)
#define HE36_RCC_CTLR_HSERDY    (1u << 17)
#define HE36_RCC_CTLR_HSEBYP    (1u << 18) /* 1: OSC_IN driven by a clock, oscillator off */
#define HE36_RCC_CTLR_PLLON     (1u << 24)
#define HE36_RCC_CTLR_PLLRDY    (1u << 25)

#define HE36_RCC_CFGR0_SW_MASK  (3u << 0)
#define HE36_RCC_CFGR0_SWS_MASK (3u << 2)
#define HE36_RCC_CFGR0_SWS_PLL  (2u << 2)
#define HE36_RCC_CFGR0_HPRE_MASK (0xFu << 4)
#define HE36_RCC_CFGR0_PPRE1_MASK (7u << 8)
#define HE36_RCC_CFGR0_PPRE1_DIV2 (4u << 8)
#define HE36_RCC_CFGR0_PPRE2_MASK (7u << 11)
#define HE36_RCC_CFGR0_PPRE2_DIV2 (4u << 11)
#define HE36_RCC_CFGR0_PLLSRC   (1u << 16)
#define HE36_RCC_CFGR0_PLLXTPRE (1u << 17)
#define HE36_RCC_CFGR0_PLLMULL_MASK (0xFu << 18)
#define HE36_RCC_CFGR0_SW_PLL   (2u << 0)

/* extended control (0x40023800): bit 4 selects an undivided HSI PLL input */
typedef struct {
    volatile uint32_t EXTEN_CTR;
    volatile uint32_t EXTEN_CTR2;
} he36_exten_regs_t;

#define HE36_EXTEN ((he36_exten_regs_t *)0x40023800u)
#define HE36_EXTEN_PLL_HSI_PRE (1u << 4)

/* ---------------- general purpose I/O (0x40010800 + 0x400 per port) ---- */
typedef struct {
    volatile uint32_t CFGLR;
    volatile uint32_t CFGHR;
    volatile uint32_t INDR;
    volatile uint32_t OUTDR;
    volatile uint32_t BSHR;
    volatile uint32_t BCR;
    volatile uint32_t LCKR;
} he36_gpio_regs_t;

#define HE36_GPIOA ((he36_gpio_regs_t *)0x40010800u)
#define HE36_GPIOB ((he36_gpio_regs_t *)0x40010C00u)
#define HE36_GPIOC ((he36_gpio_regs_t *)0x40011000u)
#define HE36_GPIOD ((he36_gpio_regs_t *)0x40011400u)

/* CNF/MODE nibble encodings (RM: GPIO configuration table) */
#define HE36_GPIO_IN_FLOAT   0x4u
#define HE36_GPIO_IN_PULLUP  0x8u
#define HE36_GPIO_IN_PULLDN  0x8u /* with OUTDR bit cleared; see RM */
#define HE36_GPIO_OUT_PP_50  0x3u
#define HE36_GPIO_AF_PP_50   0xBu

/* ---------------- external interrupt / AFIO (0x40010000) -------------- */
typedef struct {
    volatile uint32_t ECR;
    volatile uint32_t PCFR1;
    volatile uint32_t EXTICR[4];
    uint32_t RESERVED0;
    volatile uint32_t PCFR2;
} he36_afio_regs_t;

_Static_assert(offsetof(he36_afio_regs_t, PCFR1) == 0x04u, "AFIO PCFR1 offset");
_Static_assert(offsetof(he36_afio_regs_t, PCFR2) == 0x1Cu, "AFIO PCFR2 offset");

#define HE36_AFIO ((he36_afio_regs_t *)0x40010000u)

/*
 * SWJ_CFG sits in PCFR1[26:24]. The values are the ones the WCH SDK encodes
 * (GPIO_Remap_SWJ_*), i.e. 0b010 keeps the two-wire SDI probe alive and frees
 * PB3/PB4 for the remapped SPI1.
 */
#define HE36_AFIO_SWJ_CFG_MASK   (7u << 24)
#define HE36_AFIO_SWJ_JTAG_OFF    (2u << 24) /* JTAG-DP off, SW-DP on */
#define HE36_AFIO_SPI1_REMAP      (1u << 0)  /* SPI1 on PB3/PB4/PB5 */

/* ---------------- USART1 (0x40013800) --------------------------------- */
typedef struct {
    volatile uint32_t STATR;
    volatile uint32_t DATAR;
    volatile uint32_t BRR;
    volatile uint32_t CTLR1;
    volatile uint32_t CTLR2;
    volatile uint32_t CTLR3;
    volatile uint32_t GPR;
    volatile uint32_t CTLR4;
} he36_usart_regs_t;

#define HE36_USART1 ((he36_usart_regs_t *)0x40013800u)

#define HE36_USART_STATR_RXNE (1u << 5)
#define HE36_USART_STATR_TC   (1u << 6)
#define HE36_USART_STATR_TXE  (1u << 7)
#define HE36_USART_CTLR1_RE   (1u << 2)
#define HE36_USART_CTLR1_TE   (1u << 3)
#define HE36_USART_CTLR1_UE   (1u << 13)

/* ---------------- flash interface (0x40022000) ----------------------- */
typedef struct {
    volatile uint32_t ACTLR;
    volatile uint32_t KEYR;
    volatile uint32_t OBKEYR;
    volatile uint32_t STATR;
    volatile uint32_t CTLR;
    volatile uint32_t ADDR;
    volatile uint32_t RESERVED;
    volatile uint32_t OBR;
    volatile uint32_t WPR;
    volatile uint32_t MODEKEYR;
} he36_flash_regs_t;

#define HE36_FLASH ((he36_flash_regs_t *)0x40022000u)
#define HE36_FLASH_STATR_BSY (1u << 0)

/* ---------------- system tick (0xE000F000) --------------------------- */
/*
 * The QingKe V4F system tick is a 64-bit up-counter, so CNT/CMP are accessed
 * as explicit word pairs here: RV32 has no 64-bit atomic load.
 */
typedef struct {
    volatile uint32_t CTLR;
    volatile uint32_t SR;
    volatile uint32_t CNT_L;
    volatile uint32_t CNT_H;
    volatile uint32_t CMP_L;
    volatile uint32_t CMP_H;
} he36_systick_regs_t;

#define HE36_SYSTICK ((he36_systick_regs_t *)0xE000F000u)
#define HE36_SYSTICK_CTLR_STE  (1u << 0)
#define HE36_SYSTICK_CTLR_STIE (1u << 1)
/* Measured on the board: STCLK=0 selects HCLK/8, STCLK=1 selects HCLK. */
#define HE36_SYSTICK_CTLR_STCLK (1u << 2) /* 1: HCLK (no prescaler) */

/* ---------------- interrupt controller ------------------------------- */
typedef struct {
    volatile uint32_t ISR[8];
    volatile uint32_t IPR[8];
    volatile uint32_t ITHRESDR;
    volatile uint32_t RESERVED;
    volatile uint32_t CFGR;
    volatile uint32_t GISR;
    volatile uint8_t  VTFIDR[4];
    uint8_t           RESERVED0[12];
    volatile uint32_t VTFADDR[4];
    uint8_t           RESERVED1[0x90];
    volatile uint32_t IENR[8];
    uint8_t           RESERVED2[0x60];
    volatile uint32_t IRER[8];
    uint8_t           RESERVED3[0x60];
    volatile uint32_t IPSR[8];
    uint8_t           RESERVED4[0x60];
    volatile uint32_t IPRR[8];
    uint8_t           RESERVED5[0x60];
    volatile uint32_t IACTR[8];
    uint8_t           RESERVED6[0xE0];
    volatile uint8_t  IPRIOR[256];
    uint8_t           RESERVED7[0x810];
    volatile uint32_t SCTLR;
} he36_pfic_regs_t;

#define HE36_PFIC ((he36_pfic_regs_t *)0xE000E000u)

/* ---------------- clock gate bits ------------------------------------ */
#define HE36_RCC_APB2_AFIOEN  (1u << 0)
#define HE36_RCC_APB2_GPIOAEN (1u << 2)
#define HE36_RCC_APB2_GPIOBEN (1u << 3)
#define HE36_RCC_APB2_GPIOCEN (1u << 4)
#define HE36_RCC_APB2_ADC1EN  (1u << 9)
#define HE36_RCC_APB2_ADC1RST (1u << 9)
#define HE36_RCC_APB2RST_MASK (0x1FFFu)
#define HE36_RCC_APB2RST_ADC1 HE36_RCC_APB2_ADC1RST
#define HE36_RCC_APB2_TIM1EN  (1u << 11)
#define HE36_RCC_APB2_SPI1EN  (1u << 12)
#define HE36_RCC_APB1_TIM3EN  (1u << 1)
#define HE36_RCC_APB1_TIM3RST (1u << 1)
#define HE36_RCC_APB1_SPI2RST (1u << 14)
#define HE36_RCC_APB1_TIM6EN  (1u << 4)
#define HE36_RCC_APB1_TIM4EN  (1u << 2)
#define HE36_RCC_APB1_SPI2EN  (1u << 14)
#define HE36_RCC_AHB_DMA1EN   (1u << 0)
#define HE36_RCC_AHB_USBHSEN  (1u << 11)
#define HE36_RCC_AHB_USBFSEN  (1u << 12) /* USB1 full-speed controller      */

/* CFGR2 bits used to clock the USBHS PHY (WCH SDK USBHS_RCC_Init order). */
#define HE36_RCC_CFGR2_USBPLL_SRC_HSE  (0u << 27) /* 0: HSE drives the USB PLL */
#define HE36_RCC_CFGR2_USBPLL_SRC_HSI  (1u << 27) /* 1: HSI, last resort only   */
#define HE36_RCC_CFGR2_USBPLL_DIV_MASK (7u << 24)
#define HE36_RCC_CFGR2_USBPLL_DIV2     (1u << 24) /* RCC_USBPLL_Div2 */
#define HE36_RCC_CFGR2_USBREF_MASK     (3u << 28)
#define HE36_RCC_CFGR2_USBREF_4M       (1u << 28) /* RCC_USBHSPLLCKREFCLK_4M */
#define HE36_RCC_CFGR2_USBPHY_ALIVE    (1u << 30)
#define HE36_RCC_CFGR2_USBPLL_DIV3     (2u << 24) /* RCC_USBPLL_Div3 */
#define HE36_RCC_CFGR2_USB48M_PHY      (1u << 31) /* 48 MHz from the USB PHY   */
#define HE36_RCC_CFGR2_USB48M_PLL      (0u << 31) /* 48 MHz from PLLCLK/3      */

/*
 * CFGR0[23:22] is the USBFS (USB1, full-speed) clock prescaler:
 * 0 -> PLL/1, 1 -> PLL/2, 2 -> PLL/3. At 144 MHz the only in-spec value is
 * PLL/3 = 48.000 MHz.
 */
#define HE36_RCC_CFGR0_USBFS_DIV_MASK (3u << 22)
#define HE36_RCC_CFGR0_USBFS_DIV3     (2u << 22)

/*
 * ADC clock prescaler lives in CFGR0[15:14] (RCC_ADCCLKConfig in the WCH SDK
 * writes this field, not CFGR2). The value names match the RM: 0 -> /2,
 * 1 -> /4, 2 -> /6, 3 -> /8.
 */
#define HE36_RCC_CFGR0_ADCPRE_MASK  (3u << 14)
#define HE36_RCC_CFGR0_ADCPRE_DIV2  (0u << 14)
#define HE36_RCC_CFGR0_ADCPRE_DIV4  (1u << 14)
#define HE36_RCC_CFGR0_ADCPRE_DIV6  (2u << 14)
#define HE36_RCC_CFGR0_ADCPRE_DIV8  (3u << 14)

/* ---------------- analog to digital converter 1 (0x40012400) --------- */
typedef struct {
    volatile uint32_t STATR;
    volatile uint32_t CTLR1;
    volatile uint32_t CTLR2;
    volatile uint32_t SAMPTR1; /* SMP10..SMP17, 3 bits each */
    volatile uint32_t SAMPTR2; /* SMP0..SMP9,  3 bits each */
    volatile uint32_t IOFR1;
    volatile uint32_t IOFR2;
    volatile uint32_t IOFR3;
    volatile uint32_t IOFR4;
    volatile uint32_t WDHTR;
    volatile uint32_t WDLTR;
    volatile uint32_t RSQR1; /* SQ13..SQ16 + L[23:20] */
    volatile uint32_t RSQR2; /* SQ7..SQ12 */
    volatile uint32_t RSQR3; /* SQ1..SQ6 */
    volatile uint32_t ISQR;
    volatile uint32_t IDATAR1;
    volatile uint32_t IDATAR2;
    volatile uint32_t IDATAR3;
    volatile uint32_t IDATAR4;
    volatile uint32_t RDATAR;
    volatile uint32_t RESERVED0;
    volatile uint32_t AUX;
} he36_adc_regs_t;

#define HE36_ADC1 ((he36_adc_regs_t *)0x40012400u)

#define HE36_ADC_STATR_EOC  (1u << 1)
#define HE36_ADC_STATR_STRT (1u << 4)

#define HE36_ADC_CTLR1_SCAN  (1u << 8)
#define HE36_ADC_CTLR1_AWDE  (1u << 23)

#define HE36_ADC_CTLR2_ADON    (1u << 0)
#define HE36_ADC_CTLR2_CONT    (1u << 1)
#define HE36_ADC_CTLR2_CAL     (1u << 2)
#define HE36_ADC_CTLR2_RSTCAL  (1u << 3)
#define HE36_ADC_CTLR2_DMA     (1u << 8)
#define HE36_ADC_CTLR2_EXTSEL_MASK (7u << 17)
#define HE36_ADC_CTLR2_EXTSEL_T4_CC4 0x000A0000u
#define HE36_ADC_CTLR2_EXTTRIG  (1u << 20)
#define HE36_ADC_CTLR2_ALIGN   (1u << 11)
#define HE36_ADC_CTLR2_SWSTART (1u << 22)

/* Sample time codes from the CH32V30x ADC table. */
#define HE36_ADC_SMP_1_5   0u
#define HE36_ADC_SMP_7_5   1u
#define HE36_ADC_SMP_13_5  2u
#define HE36_ADC_SMP_28_5  3u
#define HE36_ADC_SMP_41_5  4u
#define HE36_ADC_SMP_55_5  5u
#define HE36_ADC_SMP_71_5  6u
#define HE36_ADC_SMP_239_5 7u

#define HE36_ADC_RSQR1_L(n) (((uint32_t)(n) & 0xFu) << 20)

/* ---------------- DMA controller 1 (0x40020000) ---------------------- */
typedef struct {
    volatile uint32_t INTFR;
    volatile uint32_t INTFCR;
} he36_dma_regs_t;

typedef struct {
    volatile uint32_t CFGR;
    volatile uint32_t CNTR;
    volatile uint32_t PADDR;
    volatile uint32_t MADDR;
} he36_dma_channel_regs_t;

#define HE36_DMA1    ((he36_dma_regs_t *)0x40020000u)
#define HE36_DMA1_CH1 ((he36_dma_channel_regs_t *)0x40020008u)
#define HE36_DMA1_CH3 ((he36_dma_channel_regs_t *)0x40020030u)
#define HE36_DMA1_CH4 ((he36_dma_channel_regs_t *)0x40020044u)
#define HE36_DMA1_CH5 ((he36_dma_channel_regs_t *)0x40020058u)

#define HE36_DMA_INTFR_GIF1  (1u << 0)
#define HE36_DMA_INTFR_TC1   (1u << 1)
#define HE36_DMA_INTFR_HT1   (1u << 2)
#define HE36_DMA_INTFR_TE1   (1u << 3)
#define HE36_DMA_INTFCR_CGIF1 (1u << 0)
#define HE36_DMA_INTFCR_CTC1  (1u << 1)
#define HE36_DMA_INTFCR_CHT1  (1u << 2)
#define HE36_DMA_INTFCR_CTE1  (1u << 3)

#define HE36_DMA_CFGR_EN        (1u << 0)
#define HE36_DMA_CFGR_TCIE      (1u << 1)
#define HE36_DMA_CFGR_HTIE      (1u << 2)
#define HE36_DMA_CFGR_TEIE      (1u << 3)
#define HE36_DMA_CFGR_DIR       (1u << 4) /* 0: peripheral -> memory */
#define HE36_DMA_CFGR_PL_LOW    (0u << 12)
#define HE36_DMA_CFGR_PL_MEDIUM (1u << 12)
#define HE36_DMA_CFGR_PL_HIGH   (2u << 12)
#define HE36_DMA_CFGR_PL_VERY_HIGH (3u << 12)
#define HE36_DMA_CFGR_CIRC      (1u << 5)
#define HE36_DMA_CFGR_PINC      (1u << 6)
#define HE36_DMA_CFGR_MINC      (1u << 7)
#define HE36_DMA_CFGR_PSIZE_HW  (1u << 8)
#define HE36_DMA_CFGR_MSIZE_HW  (1u << 10)

/* ---------------- timer PWM (RM chapters 14/15; SDK TIM_TypeDef) ------- */
/* 16-bit registers at word spacing; only CH2/CH3 are enabled by RGB. */
typedef struct {
    volatile uint16_t CTLR1; uint16_t RESERVED0;
    volatile uint16_t CTLR2; uint16_t RESERVED1;
    volatile uint16_t SMCFGR; uint16_t RESERVED2;
    volatile uint16_t DMAINTENR; uint16_t RESERVED3;
    volatile uint16_t INTFR; uint16_t RESERVED4;
    volatile uint16_t SWEVGR; uint16_t RESERVED5;
    volatile uint16_t CHCTLR1; uint16_t RESERVED6;
    volatile uint16_t CHCTLR2; uint16_t RESERVED7;
    volatile uint16_t CCER; uint16_t RESERVED8;
    volatile uint16_t CNT; uint16_t RESERVED9;
    volatile uint16_t PSC; uint16_t RESERVED10;
    volatile uint16_t ATRLR; uint16_t RESERVED11;
    volatile uint16_t RPTCR; uint16_t RESERVED12;
    volatile uint16_t CH1CVR; uint16_t RESERVED13;
    volatile uint16_t CH2CVR; uint16_t RESERVED14;
    volatile uint16_t CH3CVR; uint16_t RESERVED15;
    volatile uint16_t CH4CVR; uint16_t RESERVED16;
    volatile uint16_t BDTR; uint16_t RESERVED17;
} he36_tim_regs_t;
#define HE36_TIM1 ((he36_tim_regs_t *)0x40012C00u)
#define HE36_TIM3 ((he36_tim_regs_t *)0x40000400u)
#define HE36_TIM4 ((he36_tim_regs_t *)0x40000800u)
#define HE36_TIM6 ((he36_tim_regs_t *)0x40001000u)
_Static_assert(offsetof(he36_tim_regs_t, CH2CVR) == 0x38u, "TIM CH2 offset");
_Static_assert(offsetof(he36_tim_regs_t, CH3CVR) == 0x3Cu, "TIM CH3 offset");
_Static_assert(offsetof(he36_tim_regs_t, BDTR) == 0x44u, "TIM BDTR offset");
#define HE36_TIM_CEN (1u << 0)
#define HE36_TIM_TRGO_OC4REF (7u << 4)
#define HE36_TIM_OPM (1u << 3)
#define HE36_TIM_OC4_MODE_MASK (7u << 12)
#define HE36_TIM_OC4_PWM2 (7u << 12)
#define HE36_TIM_CC4E (1u << 12)
#define HE36_TIM_ARPE (1u << 7)
#define HE36_TIM_UDE (1u << 8)
#define HE36_TIM_UG (1u << 0)
#define HE36_TIM_PWM1_PRELOAD 0x68u
#define HE36_TIM_CC2E (1u << 4)
#define HE36_TIM_CC3E (1u << 8)
#define HE36_TIM_CC3NE (1u << 10)
#define HE36_TIM_CC3NP (1u << 11)
#define HE36_TIM_MOE (1u << 15)
#define HE36_TIM_OSSI (1u << 10)
#define HE36_TIM_OSSR (1u << 11)
#define HE36_AFIO_TIM1_MASK (3u << 6)
#define HE36_AFIO_TIM3_MASK (3u << 10)
#define HE36_AFIO_TIM3_PARTIAL (2u << 10)

/* ---------------- serial peripheral interface ------------------------- */
/*
 * CH32V30x SPI registers are 16-bit wide and sit on 4-byte boundaries, so each
 * one is followed by a reserved halfword. SPI1 lives at 0x40013000 (APB2) and
 * SPI2 at 0x40003800 (APB1); DATAR is therefore at +0x0C for both, which is
 * also where the OEM LED code pointed its DMA channel.
 */
typedef struct {
    volatile uint16_t CTLR1;
    volatile uint16_t RESERVED0;
    volatile uint16_t CTLR2;
    volatile uint16_t RESERVED1;
    volatile uint16_t STATR;
    volatile uint16_t RESERVED2;
    volatile uint16_t DATAR;
    volatile uint16_t RESERVED3;
    volatile uint16_t CRCR;
    volatile uint16_t RESERVED4;
    volatile uint16_t RCRCR;
    volatile uint16_t RESERVED5;
    volatile uint16_t TCRCR;
    volatile uint16_t RESERVED6;
    volatile uint16_t I2SCFGR;
    volatile uint16_t RESERVED7;
    volatile uint16_t I2SPR;
    volatile uint16_t RESERVED8;
} he36_spi_regs_t;

#define HE36_SPI1 ((he36_spi_regs_t *)0x40013000u)
#define HE36_SPI2 ((he36_spi_regs_t *)0x40003800u)

#define HE36_SPI_CTLR2_TXDMAEN   (1u << 1)
#define HE36_SPI_CTLR1_CPHA      (1u << 0)
#define HE36_SPI_CTLR1_CPOL      (1u << 1)
#define HE36_SPI_CTLR1_MSTR      (1u << 2)
#define HE36_SPI_CTLR1_BR_DIV2   (0u << 3)
#define HE36_SPI_CTLR1_BR_DIV4   (1u << 3)
#define HE36_SPI_CTLR1_BR_DIV8   (2u << 3)
#define HE36_SPI_CTLR1_BR_DIV16  (3u << 3)
#define HE36_SPI_CTLR1_BR_DIV32  (4u << 3)
#define HE36_SPI_CTLR1_BR_DIV64  (5u << 3)
#define HE36_SPI_CTLR1_BR_DIV128 (6u << 3)
#define HE36_SPI_CTLR1_BR_DIV256 (7u << 3)
#define HE36_SPI_CTLR1_SPE       (1u << 6)
#define HE36_SPI_CTLR1_LSBFIRST  (1u << 7)
#define HE36_SPI_CTLR1_SSI       (1u << 8)
#define HE36_SPI_CTLR1_SSM       (1u << 9)
#define HE36_SPI_CTLR1_DFF       (1u << 11)

#define HE36_SPI_STATR_RXNE      (1u << 0)
#define HE36_SPI_STATR_TXE       (1u << 1)
#define HE36_SPI_STATR_BSY       (1u << 7)

/* ---------------- USB device controllers ------------------------------ */
/* USB2 high-speed (not routed to this board's connector). */
#define HE36_USBHS_BASE 0x40023400u
/* USB1 full-speed: the pair wired to the USB-C connector (PA11/PA12). */
#define HE36_USBFS_BASE 0x50000000u

/* ---------------- interrupt helpers ----------------------------------- */
/* PFIC IENR/IRER: one bit per IRQn, 32 per word. IRQn 83 is USBFS, 85 USBHS. */
#define HE36_IRQ_DMA1_CH1 27u
#define HE36_IRQ_USBFS 83u
#define HE36_IRQ_TIM6 70u
#define HE36_IRQ_USBHS 85u

static inline void he36_irq_enable(unsigned irq)
{
    HE36_PFIC->IENR[irq >> 5] = 1u << (irq & 31u);
}

static inline void he36_irq_disable(unsigned irq)
{
    HE36_PFIC->IRER[irq >> 5] = 1u << (irq & 31u);
}

/* ---------------- flash controller bits ------------------------------ */
#define HE36_FLASH_KEY1 0x45670123u
#define HE36_FLASH_KEY2 0xCDEF89ABu

#define HE36_FLASH_STATR_WRBSY (1u << 1)
#define HE36_FLASH_STATR_WRPRTERR (1u << 4)
#define HE36_FLASH_STATR_EOP   (1u << 5)

#define HE36_FLASH_CTLR_PG        (1u << 0)
#define HE36_FLASH_CTLR_PER       (1u << 1)  /* 4 KiB sector erase */
#define HE36_FLASH_CTLR_STRT      (1u << 6)
#define HE36_FLASH_CTLR_LOCK      (1u << 7)
#define HE36_FLASH_CTLR_PAGE_PG   (1u << 16) /* 256 B page program */
#define HE36_FLASH_CTLR_PAGE_ER   (1u << 17) /* 256 B page erase */
#define HE36_FLASH_CTLR_PG_STRT   (1u << 21)

#define HE36_FLASH_SECTOR_SIZE 4096u
#define HE36_FLASH_PAGE_SIZE   256u

/* ---------------- GPIO helpers --------------------------------------- */
#define HE36_GPIO_AIN 0x0u /* CNF=00 MODE=00: analog input */

static inline void he36_gpio_clock(he36_gpio_regs_t *port)
{
    uint32_t bit;

    if (port == HE36_GPIOA) {
        bit = HE36_RCC_APB2_GPIOAEN;
    } else if (port == HE36_GPIOB) {
        bit = HE36_RCC_APB2_GPIOBEN;
    } else if (port == HE36_GPIOC) {
        bit = HE36_RCC_APB2_GPIOCEN;
    } else {
        bit = 1u << 5; /* GPIODEN */
    }
    HE36_RCC->APB2PCENR |= bit;
}

/* nit: 4-bit CNF/MODE code, see HE36_GPIO_* above. */
static inline void he36_gpio_config(he36_gpio_regs_t *port, unsigned pin, uint32_t nib)
{
    volatile uint32_t *reg = (pin < 8u) ? &port->CFGLR : &port->CFGHR;
    unsigned shift = 4u * (pin & 7u);

    *reg = (*reg & ~(0xFu << shift)) | ((nib & 0xFu) << shift);
}

/* Atomic single-cycle set/reset through BSHR: low half sets, high half clears. */
static inline void he36_gpio_write(he36_gpio_regs_t *port, uint32_t mask, uint32_t value)
{
    port->BSHR = (mask & value) | ((~value & mask) << 16);
}

#endif /* HE36_REGS_H */
