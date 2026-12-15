/*
 * HE36 Reloaded - platform services shared by the firmware modules.
 */
#ifndef HE36_PLATFORM_H
#define HE36_PLATFORM_H

#include <stdint.h>
#include <stddef.h>

#ifndef HE36_SYSCLK_HZ
#define HE36_SYSCLK_HZ 144000000u
#endif

#if defined(__GNUC__)
#define HE36_NORETURN __attribute__((noreturn))
#define HE36_WEAK __attribute__((weak))
#define HE36_USED __attribute__((used))
#else
#define HE36_NORETURN
#define HE36_WEAK
#define HE36_USED
#endif

/* ---- clock ---------------------------------------------------------- */
typedef struct {
    uint32_t sysclk_hz;
    uint32_t pll_ref_hz;
    uint32_t pll_mult_x10;
    uint8_t  source;     /* HE36_CLOCK_SRC_* */
    uint8_t  degraded;      /* 1 when the PLL did not lock and HSI is running */
    uint8_t  hse_present;   /* 1 when HSE reached HSERDY (crystal running) */
    uint8_t  reserved[1];
    uint32_t ctlr;      /* RCC_CTLR read back at the end of bring-up */
    uint32_t cfgr0;     /* RCC_CFGR0 read back at the end of bring-up */
} he36_clock_info_t;

extern uint32_t SystemCoreClock;

void SystemInit(void);
int  he36_clock_boot(uint32_t target_hz);
const he36_clock_info_t *he36_clock_info(void);
uint32_t he36_clock_hz(void);

/* ---- tick ----------------------------------------------------------- */
void     he36_tick_init(void);
uint64_t he36_ticks(void);
uint64_t he36_micros(void);
uint32_t he36_micros32(void);
uint32_t he36_millis(void);
uint32_t he36_tick_hz(void);
void     he36_delay_us(uint32_t us);
void     he36_delay_ms(uint32_t ms);

/* ---- long-wait pump --------------------------------------------------- */
/*
 * Blocking waits must not starve the polled USBHS device controller. At high
 * speed an unanswered control transfer is a host timeout, which Windows shows
 * as "Unknown USB Device (Device Descriptor Request Failed)"; the symptom is
 * that enumeration sometimes completes and sometimes does not, depending on
 * where the multi-millisecond LED transfer landed.
 *
 * Drivers therefore call he36_pump() inside their wait loops and the
 * application installs the device poll here once TinyUSB owns the controller.
 * Before that the pointer is null and the call is a no-op.
 */
typedef void (*he36_pump_fn)(void);
void he36_pump_set(he36_pump_fn fn);
void he36_pump(void);

/* Record a bounded diagnostic and park on a board initialization failure. */
HE36_NORETURN void he36_board_error_handler(const char *message);

/* ---- diagnostics ---------------------------------------------------- */
void he36_diag_init(void);
int  he36_diag_putc(char c);
void he36_diag_puts(const char *s);
void he36_diag_printf(const char *fmt, ...);

/* ---- fault handling -------------------------------------------------- */
HE36_NORETURN void he36_fault_record(uint32_t mcause, uint32_t mepc, uint32_t mtval,
                                     uint32_t ra, uint32_t sp);

/* ---- self test ------------------------------------------------------- */
#define HE36_SELFTEST_RAM       (1u << 0)
#define HE36_SELFTEST_CRC       (1u << 1)
#define HE36_SELFTEST_FPU       (1u << 2)
#define HE36_SELFTEST_TICK      (1u << 3)
#define HE36_SELFTEST_CLOCK     (1u << 4)
#define HE36_SELFTEST_LAYOUT    (1u << 5)
#define HE36_SELFTEST_VECTOR    (1u << 6)
#define HE36_SELFTEST_ALL_OK    (0x7Fu)

uint32_t he36_selftest_run(uint32_t detail[4]);

/* ---- CRC32 ----------------------------------------------------------- */
uint32_t he36_crc32(const void *data, size_t len);
uint32_t he36_crc32_update(uint32_t crc, const void *data, size_t len);

#endif /* HE36_PLATFORM_H */
