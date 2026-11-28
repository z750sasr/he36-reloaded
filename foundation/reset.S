    #include "he36_recovery.h"
    .section .init,"ax",@progbits
    .global _start
    .option norvc
_start:
    lui t0, %hi(HE36_RECOVERY_START)
    jalr zero, %lo(HE36_RECOVERY_START)(t0)
