#include "test_framework.h"

int g_he36_checks = 0;
int g_he36_failures = 0;

void test_libc_min(void);

int main(void)
{
    test_clock_plan();
    test_libc_min();
    test_adc_timing();
    test_adc_sequence();
    test_adc_transaction();
    test_led();
    test_led_config();
    test_crc32();
    test_mailbox();
    test_sensor_map();
    test_usb_watch();
    test_keydiag();
    test_keylogic();
    test_libhmk_ram_store();
    test_flash_blank();
    test_store_fake_flash();
    test_settings_journal();

    printf("%d checks, %d failure(s)\n", g_he36_checks, g_he36_failures);
    return g_he36_failures == 0 ? 0 : 1;
}