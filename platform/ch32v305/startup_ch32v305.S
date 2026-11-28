/*
 * HE36 Reloaded - CH32V305 reset path and exception/interrupt vector table.
 *
 * Written for this project from the CH32V305 reference material. The vector
 * slots are indexed by mcause; slot 0 holds the initial stack pointer, slot 1
 * is reserved, slots 2..15 are core exceptions and slots 16..103 are the
 * peripheral interrupt numbers (IRQn) listed in ch32v30x.h.
 *
 * Reset entry: flash is mapped at 0x00000000 on reset (reference manual
 * V2.4 section 1.3). The linker uses its canonical address, 0x08000000.
 * Enter that canonical mapping with an absolute jump BEFORE any PC-relative
 * address setup; otherwise la gp/sp/data computes addresses 0x08000000 too low.
 * The vector table holds the initial SP in slot 0, not a reset entry.
 *
 * Every handler is weak: a strong C definition overrides the default trap.
 */
    .section .init,"ax",@progbits
    .global _start
    .type   _start, @function
_start:
    .option push
    .option norvc
    .option norelax             /* must remain absolute, never AUIPC/JAL */
    lui     t0, %hi(handle_reset)
    addi    t0, t0, %lo(handle_reset)
    jalr    zero, 0(t0)
    .option pop
    .size   _start, . - _start

#ifdef HE36_FOUNDATION_APP
#include "he36_recovery.h"
    .section .foundation_id,"a",@progbits
    .word HE36_APP_FORMAT
    .word HE36_APP_START
#endif

    /* The 64-byte alignment comes from the linker script, not from .align:
       an assembler alignment directive at the very start of a section emits
       filler bytes, which would shift _vector_base and break mtvec. */
    .section .vector,"ax",@progbits
    .global _vector_base
_vector_base:
#include "vector_table.inc"
    .size   _vector_base, . - _vector_base

/*
 * Reset path: establish gp/sp, initialise .data/.bss, configure the QingKe V4F
 * control registers (pipelining, interrupt nesting with hardware stack, FPU),
 * point mtvec at the table, then hand over to C.
 */
    .section .text.handle_reset,"ax",@progbits
    .weak   handle_reset
    .type   handle_reset, @function
handle_reset:
    .option push
    .option norelax
    la      gp, __global_pointer$
    .option pop
    la      sp, _estack

#if defined(HE36_PERSISTENT_SETTINGS) || defined(HE36_RECOVERY_IMAGE)
    la      a0, _ram_text_lma
    la      a1, _ram_text_start
    la      a2, _ram_text_end
6:  bgeu    a1, a2, 7f
    lw      t0, 0(a0)
    sw      t0, 0(a1)
    addi    a0, a0, 4
    addi    a1, a1, 4
    j       6b
7:
    .option push
    .option arch, +zifencei
    fence.i
    .option pop
#endif

    /* Copy .data initialisers from flash to RAM. */
    la      a0, _data_lma
    la      a1, _data_vma
    la      a2, _edata
1:  bgeu    a1, a2, 2f
    lw      t0, 0(a0)
    sw      t0, 0(a1)
    addi    a0, a0, 4
    addi    a1, a1, 4
    j       1b
2:
    /* Zero .bss. */
    la      a0, _sbss
    la      a1, _ebss
3:  bgeu    a0, a1, 4f
    sw      zero, 0(a0)
    addi    a0, a0, 4
    j       3b
4:
    /* 0xBC0: enable pipelining and instruction prediction (QingKe V4F). */
    li      t0, 0x1f
    csrw    0xbc0, t0
    /* 0x804: interrupt nesting + hardware prologue/epilogue stack. */
    li      t0, 0x0b
    csrw    0x804, t0
    /* mstatus: FS=3 (FPU on), MPIE=1, MIE=1. */
    li      t0, 0x6088
    csrw    mstatus, t0
    /* fcsr: reset FPU exception flags/rounding. */
    csrw    0x003, zero
    /* mtvec: absolute address, vectored mode (low bits = 3). */
    la      t0, _vector_base
    ori     t0, t0, 3
    csrw    mtvec, t0

#ifdef HE36_RECOVERY_IMAGE
    call    he36_recovery_boot
#endif
    jal     SystemInit
    call    main
5:  j       5b
    .size   handle_reset, . - handle_reset

/*
 * Default trap. Records the fault in the debug mailbox before parking the core
 * so a debugger can read mcause/mepc/mtval without symbol access.
 */
    .section .text.Default_Handler,"ax",@progbits
    .weak   Default_Handler
    .type   Default_Handler, @function
Default_Handler:
    /* he36_fault_record(cause, epc, tval, ra, sp): ra and sp still hold the
     * faulting context here, and they are what names the site. It never
     * returns: it records the trap and restarts the core. */
    csrr    a0, mcause
    csrr    a1, mepc
    csrr    a2, mtval
    mv      a3, ra
    mv      a4, sp
    call    he36_fault_record
6:  j       6b
    .size   Default_Handler, . - Default_Handler

/* Weak aliases: strong C definitions win at link time. */
    .weak   NMI_Handler
    .set    NMI_Handler, Default_Handler
    .weak   HardFault_Handler
    .set    HardFault_Handler, Default_Handler
    .weak   Ecall_M_Mode_Handler
    .set    Ecall_M_Mode_Handler, Default_Handler
    .weak   Ecall_U_Mode_Handler
    .set    Ecall_U_Mode_Handler, Default_Handler
    .weak   Break_Point_Handler
    .set    Break_Point_Handler, Default_Handler
    .weak   SysTick_Handler
    .set    SysTick_Handler, Default_Handler
    .weak   SW_Handler
    .set    SW_Handler, Default_Handler
    .weak   WWDG_IRQHandler
    .set    WWDG_IRQHandler, Default_Handler
    .weak   PVD_IRQHandler
    .set    PVD_IRQHandler, Default_Handler
    .weak   TAMPER_IRQHandler
    .set    TAMPER_IRQHandler, Default_Handler
    .weak   RTC_IRQHandler
    .set    RTC_IRQHandler, Default_Handler
    .weak   FLASH_IRQHandler
    .set    FLASH_IRQHandler, Default_Handler
    .weak   RCC_IRQHandler
    .set    RCC_IRQHandler, Default_Handler
    .weak   EXTI0_IRQHandler
    .set    EXTI0_IRQHandler, Default_Handler
    .weak   EXTI1_IRQHandler
    .set    EXTI1_IRQHandler, Default_Handler
    .weak   EXTI2_IRQHandler
    .set    EXTI2_IRQHandler, Default_Handler
    .weak   EXTI3_IRQHandler
    .set    EXTI3_IRQHandler, Default_Handler
    .weak   EXTI4_IRQHandler
    .set    EXTI4_IRQHandler, Default_Handler
    .weak   DMA1_Channel1_IRQHandler
    .set    DMA1_Channel1_IRQHandler, Default_Handler
    .weak   DMA1_Channel2_IRQHandler
    .set    DMA1_Channel2_IRQHandler, Default_Handler
    .weak   DMA1_Channel3_IRQHandler
    .set    DMA1_Channel3_IRQHandler, Default_Handler
    .weak   DMA1_Channel4_IRQHandler
    .set    DMA1_Channel4_IRQHandler, Default_Handler
    .weak   DMA1_Channel5_IRQHandler
    .set    DMA1_Channel5_IRQHandler, Default_Handler
    .weak   DMA1_Channel6_IRQHandler
    .set    DMA1_Channel6_IRQHandler, Default_Handler
    .weak   DMA1_Channel7_IRQHandler
    .set    DMA1_Channel7_IRQHandler, Default_Handler
    .weak   ADC1_2_IRQHandler
    .set    ADC1_2_IRQHandler, Default_Handler
    .weak   USB_HP_CAN1_TX_IRQHandler
    .set    USB_HP_CAN1_TX_IRQHandler, Default_Handler
    .weak   USB_LP_CAN1_RX0_IRQHandler
    .set    USB_LP_CAN1_RX0_IRQHandler, Default_Handler
    .weak   CAN1_RX1_IRQHandler
    .set    CAN1_RX1_IRQHandler, Default_Handler
    .weak   CAN1_SCE_IRQHandler
    .set    CAN1_SCE_IRQHandler, Default_Handler
    .weak   EXTI9_5_IRQHandler
    .set    EXTI9_5_IRQHandler, Default_Handler
    .weak   TIM1_BRK_IRQHandler
    .set    TIM1_BRK_IRQHandler, Default_Handler
    .weak   TIM1_UP_IRQHandler
    .set    TIM1_UP_IRQHandler, Default_Handler
    .weak   TIM1_TRG_COM_IRQHandler
    .set    TIM1_TRG_COM_IRQHandler, Default_Handler
    .weak   TIM1_CC_IRQHandler
    .set    TIM1_CC_IRQHandler, Default_Handler
    .weak   TIM2_IRQHandler
    .set    TIM2_IRQHandler, Default_Handler
    .weak   TIM3_IRQHandler
    .set    TIM3_IRQHandler, Default_Handler
    .weak   TIM4_IRQHandler
    .set    TIM4_IRQHandler, Default_Handler
    .weak   I2C1_EV_IRQHandler
    .set    I2C1_EV_IRQHandler, Default_Handler
    .weak   I2C1_ER_IRQHandler
    .set    I2C1_ER_IRQHandler, Default_Handler
    .weak   I2C2_EV_IRQHandler
    .set    I2C2_EV_IRQHandler, Default_Handler
    .weak   I2C2_ER_IRQHandler
    .set    I2C2_ER_IRQHandler, Default_Handler
    .weak   SPI1_IRQHandler
    .set    SPI1_IRQHandler, Default_Handler
    .weak   SPI2_IRQHandler
    .set    SPI2_IRQHandler, Default_Handler
    .weak   USART1_IRQHandler
    .set    USART1_IRQHandler, Default_Handler
    .weak   USART2_IRQHandler
    .set    USART2_IRQHandler, Default_Handler
    .weak   USART3_IRQHandler
    .set    USART3_IRQHandler, Default_Handler
    .weak   EXTI15_10_IRQHandler
    .set    EXTI15_10_IRQHandler, Default_Handler
    .weak   RTCAlarm_IRQHandler
    .set    RTCAlarm_IRQHandler, Default_Handler
    .weak   USBWakeUp_IRQHandler
    .set    USBWakeUp_IRQHandler, Default_Handler
    .weak   TIM8_BRK_IRQHandler
    .set    TIM8_BRK_IRQHandler, Default_Handler
    .weak   TIM8_UP_IRQHandler
    .set    TIM8_UP_IRQHandler, Default_Handler
    .weak   TIM8_TRG_COM_IRQHandler
    .set    TIM8_TRG_COM_IRQHandler, Default_Handler
    .weak   TIM8_CC_IRQHandler
    .set    TIM8_CC_IRQHandler, Default_Handler
    .weak   RNG_IRQHandler
    .set    RNG_IRQHandler, Default_Handler
    .weak   SDIO_IRQHandler
    .set    SDIO_IRQHandler, Default_Handler
    .weak   TIM5_IRQHandler
    .set    TIM5_IRQHandler, Default_Handler
    .weak   SPI3_IRQHandler
    .set    SPI3_IRQHandler, Default_Handler
    .weak   UART4_IRQHandler
    .set    UART4_IRQHandler, Default_Handler
    .weak   UART5_IRQHandler
    .set    UART5_IRQHandler, Default_Handler
    .weak   TIM6_IRQHandler
    .set    TIM6_IRQHandler, Default_Handler
    .weak   TIM7_IRQHandler
    .set    TIM7_IRQHandler, Default_Handler
    .weak   DMA2_Channel1_IRQHandler
    .set    DMA2_Channel1_IRQHandler, Default_Handler
    .weak   DMA2_Channel2_IRQHandler
    .set    DMA2_Channel2_IRQHandler, Default_Handler
    .weak   DMA2_Channel3_IRQHandler
    .set    DMA2_Channel3_IRQHandler, Default_Handler
    .weak   DMA2_Channel4_IRQHandler
    .set    DMA2_Channel4_IRQHandler, Default_Handler
    .weak   DMA2_Channel5_IRQHandler
    .set    DMA2_Channel5_IRQHandler, Default_Handler
    .weak   ETH_IRQHandler
    .set    ETH_IRQHandler, Default_Handler
    .weak   ETH_WKUP_IRQHandler
    .set    ETH_WKUP_IRQHandler, Default_Handler
    .weak   CAN2_TX_IRQHandler
    .set    CAN2_TX_IRQHandler, Default_Handler
    .weak   CAN2_RX0_IRQHandler
    .set    CAN2_RX0_IRQHandler, Default_Handler
    .weak   CAN2_RX1_IRQHandler
    .set    CAN2_RX1_IRQHandler, Default_Handler
    .weak   CAN2_SCE_IRQHandler
    .set    CAN2_SCE_IRQHandler, Default_Handler
    .weak   USBFS_IRQHandler
    .set    USBFS_IRQHandler, Default_Handler
    .weak   USBHSWakeup_IRQHandler
    .set    USBHSWakeup_IRQHandler, Default_Handler
    .weak   USBHS_IRQHandler
    .set    USBHS_IRQHandler, Default_Handler
    .weak   DVP_IRQHandler
    .set    DVP_IRQHandler, Default_Handler
    .weak   UART6_IRQHandler
    .set    UART6_IRQHandler, Default_Handler
    .weak   UART7_IRQHandler
    .set    UART7_IRQHandler, Default_Handler
    .weak   UART8_IRQHandler
    .set    UART8_IRQHandler, Default_Handler
    .weak   TIM9_BRK_IRQHandler
    .set    TIM9_BRK_IRQHandler, Default_Handler
    .weak   TIM9_UP_IRQHandler
    .set    TIM9_UP_IRQHandler, Default_Handler
    .weak   TIM9_TRG_COM_IRQHandler
    .set    TIM9_TRG_COM_IRQHandler, Default_Handler
    .weak   TIM9_CC_IRQHandler
    .set    TIM9_CC_IRQHandler, Default_Handler
    .weak   TIM10_BRK_IRQHandler
    .set    TIM10_BRK_IRQHandler, Default_Handler
    .weak   TIM10_UP_IRQHandler
    .set    TIM10_UP_IRQHandler, Default_Handler
    .weak   TIM10_TRG_COM_IRQHandler
    .set    TIM10_TRG_COM_IRQHandler, Default_Handler
    .weak   TIM10_CC_IRQHandler
    .set    TIM10_CC_IRQHandler, Default_Handler
    .weak   DMA2_Channel6_IRQHandler
    .set    DMA2_Channel6_IRQHandler, Default_Handler
    .weak   DMA2_Channel7_IRQHandler
    .set    DMA2_Channel7_IRQHandler, Default_Handler
    .weak   DMA2_Channel8_IRQHandler
    .set    DMA2_Channel8_IRQHandler, Default_Handler
    .weak   DMA2_Channel9_IRQHandler
    .set    DMA2_Channel9_IRQHandler, Default_Handler
    .weak   DMA2_Channel10_IRQHandler
    .set    DMA2_Channel10_IRQHandler, Default_Handler
    .weak   DMA2_Channel11_IRQHandler
    .set    DMA2_Channel11_IRQHandler, Default_Handler

    .end
