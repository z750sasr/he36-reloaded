/*
 * HE36 Reloaded - phase 2 bring-up image: keyboard core plus hall sensors.
 *
 * Purpose: prove that this MCU boots, runs at the intended clock, keeps time,
 * scans all 36 Hall sensors through the three one-hot banks, and reports its
 * state without assuming anything that has not been measured. The only board
 * nets it drives are the three bank enables and (optionally) the diagnostic
 * UART; see docs/SENSORS.md for the evidence behind every pin.
 */
#include "he36_platform.h"
#include "he36_clock_plan.h"
#include "he36_mailbox.h"
#include "he36_build.h"
#include "he36_board.h"
#include "he36_adc.h"
#include "he36_sensor.h"
#include "he36_sensor_map.h"

static void print_selftest(uint32_t status, const uint32_t detail[4])
{
    he36_diag_printf("selftest: %s (0x%x)\n",
                     status == HE36_SELFTEST_ALL_OK ? "pass" : "FAIL", status);
    he36_diag_printf("  ram    %s words=%u errors=%u\n",
                     (status & HE36_SELFTEST_RAM) ? "ok  " : "FAIL",
                     detail[0], detail[1]);
    he36_diag_printf("  crc    %s\n", (status & HE36_SELFTEST_CRC) ? "ok  " : "FAIL");
    he36_diag_printf("  fpu    %s\n", (status & HE36_SELFTEST_FPU) ? "ok  " : "FAIL");
    he36_diag_printf("  tick   %s delta=%u\n", (status & HE36_SELFTEST_TICK) ? "ok  " : "FAIL",
                     detail[2]);
    he36_diag_printf("  clock  %s\n", (status & HE36_SELFTEST_CLOCK) ? "ok  " : "FAIL");
    he36_diag_printf("  layout %s headroom=%u\n", (status & HE36_SELFTEST_LAYOUT) ? "ok  " : "FAIL",
                     detail[3]);
    he36_diag_printf("  vector %s\n", (status & HE36_SELFTEST_VECTOR) ? "ok  " : "FAIL");
}

static void run_selftest(void)
{
    uint32_t detail[4];

    uint32_t status = he36_selftest_run(detail);
    g_he36_mailbox.selftest_status = status;
    for (unsigned i = 0; i < 4u; i++) {
        g_he36_mailbox.selftest_detail[i] = detail[i];
    }
    g_he36_mailbox.seq++;
    print_selftest(status, detail);
}

static void print_scan(const char *tag)
{
    he36_diag_printf("%s", tag);
    for (unsigned bank = 0; bank < HE36_BANK_COUNT; bank++) {
        for (unsigned slot = 0; slot < HE36_COLUMN_COUNT; slot++) {
            unsigned key = bank * HE36_COLUMN_COUNT + slot;

            if ((key % 6u) == 0u) {
                he36_diag_printf("\n  ");
            }
            he36_diag_printf("%-6s %4u/%4u ", he36_key_name[key], g_he36_scan.raw[key],
                             g_he36_scan.baseline[key]);
        }
    }
    he36_diag_printf("\n");
}

int main(void)
{
    he36_mailbox_init();
    he36_tick_init();
    board_init();

    const he36_clock_info_t *ci = he36_clock_info();
    he36_diag_printf("\nHE36 Reloaded %s (%s%s)\n", HE36_VERSION_STRING, HE36_BUILD_GIT,
                     HE36_BUILD_DIRTY ? "-dirty" : "");
    he36_diag_printf("build %s, boot #%u\n", HE36_BUILD_TIME, g_he36_mailbox.boot_count);
    he36_diag_printf("clock %u Hz from %s%s, pll x%u/10\n", ci->sysclk_hz,
                     ci->source == HE36_CLOCK_SRC_HSE ? "HSE" : "HSI",
                     ci->degraded ? " (degraded)" : "", ci->pll_mult_x10);
    he36_diag_printf("mailbox at 0x%08x, scan at 0x%08x, %u pins inventoried\n",
                     HE36_MAILBOX_ADDR, HE36_SCAN_ADDR, he36_pin_count);

    run_selftest();

    if (he36_sensor_init(HE36_SENSOR_ADC_SAMPLE_CODE, HE36_SENSOR_SETTLE_US) != 0) {
        he36_diag_printf("sensor: init FAILED\n");
        he36_mailbox_log(&g_he36_mailbox, "sensor init failed");
        he36_mailbox_update();
        for (;;) {
            he36_delay_ms(1000u);
        }
    }
    he36_diag_printf("adc: %u Hz input clock, calibration 0x%03x, errors %u, settle %u us\n",
                     he36_adc_clock_hz(), he36_adc_calibration(), he36_adc_errors(),
                     HE36_SENSOR_SETTLE_US);

    /*
     * One full scan, three bank selections, so the rest values are real. The
     * loop is bounded: a converter or DMA that never completes must leave a
     * running firmware with a stated failure, not a silent hang.
     */
    for (unsigned tries = 0; tries < 200000u && g_he36_scan.seq == 0u; tries++) {
        (void)he36_sensor_poll();
    }
    if (g_he36_scan.seq == 0u) {
        he36_diag_printf("sensor: no scan completed (stage %u, %u adc errors)\n",
                         g_he36_scan.stage, g_he36_scan.errors);
        he36_mailbox_log(&g_he36_mailbox, "sensor scan failed");
    } else {
        print_scan("scan (raw/baseline):");
    }
    he36_mailbox_update();

    uint32_t heartbeat = 0u;
    uint32_t next_update = he36_millis() + 100u;

    for (;;) {
        (void)he36_sensor_poll();

        uint32_t cmd = he36_mailbox_take_command(&g_he36_mailbox);

        if (cmd == HE36_CMD_RUN_SELFTEST) {
            run_selftest();
            g_he36_mailbox.command_result = g_he36_mailbox.selftest_status;
        } else if (cmd == HE36_CMD_CLEAR_LOG) {
            g_he36_mailbox.log[0] = '\0';
            g_he36_mailbox.command_result = 1u;
        } else if (cmd == HE36_CMD_SCAN_ZERO) {
            /* Let the filter settle for one full scan before capturing. */
            uint32_t start = he36_millis();

            while (he36_millis() - start < 5u) {
                (void)he36_sensor_poll();
            }
            he36_sensor_rezero();
            g_he36_mailbox.command_result = 2u;
        } else if (cmd != HE36_CMD_NONE) {
            g_he36_mailbox.command_result = 0xFFFFFFFFu;
        }

        uint32_t now = he36_millis();

        if (now >= next_update) {
            next_update = now + 100u;
            g_he36_mailbox.heartbeat = ++heartbeat;
            he36_mailbox_update();
        }
    }
}
