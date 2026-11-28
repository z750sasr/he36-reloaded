/*
 * HE36 Reloaded - board definitions that libhmk's common.h expects to find.
 *
 * Only what the hardware layer needs; the values come from he36_platform.h so
 * the core clock is defined in exactly one place.
 */
#ifndef HE36_LIBHMK_BOARD_DEF_H
#define HE36_LIBHMK_BOARD_DEF_H

#include "he36_platform.h"

#define F_CPU HE36_SYSCLK_HZ
#define BOARD_HSE_VALUE 8000000u

#endif /* HE36_LIBHMK_BOARD_DEF_H */
