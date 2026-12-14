/*
 * Minimal host-side test harness. No dependency, no build system, no framework.
 */
#ifndef HE36_TEST_FRAMEWORK_H
#define HE36_TEST_FRAMEWORK_H

#include <stdio.h>

extern int g_he36_checks;
extern int g_he36_failures;

#define HE36_CHECK(cond)                                                       \
    do {                                                                       \
        g_he36_checks++;                                                       \
        if (!(cond)) {                                                         \
            g_he36_failures++;                                                 \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
        }                                                                      \
    } while (0)

#define HE36_CHECK_EQ(actual, expected)                                        \
    do {                                                                       \
        long long _a = (long long)(actual);                                    \
        long long _e = (long long)(expected);                                  \
        g_he36_checks++;                                                       \
        if (_a != _e) {                                                        \
            g_he36_failures++;                                                 \
            printf("FAIL %s:%d: %s == %s (0x%llx != 0x%llx)\n", __FILE__,      \
                   __LINE__, #actual, #expected,                               \
                   (unsigned long long)_a, (unsigned long long)_e);            \
        }                                                                      \
    } while (0)

void test_clock_plan(void);
void test_adc_timing(void);
void test_adc_sequence(void);
void test_adc_transaction(void);
void test_led(void);
void test_led_config(void);
void test_crc32(void);
void test_mailbox(void);
void test_sensor_map(void);
void test_usb_watch(void);
void test_keydiag(void);
void test_keylogic(void);
void test_libhmk_ram_store(void);
void test_flash_blank(void);
void test_store_fake_flash(void);
void test_settings_journal(void);
void test_flash_controller(void);

#endif /* HE36_TEST_FRAMEWORK_H */