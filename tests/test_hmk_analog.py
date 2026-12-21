from __future__ import annotations

from contextlib import redirect_stdout
import io
import json
import os
import pathlib
import struct
import sys
from types import SimpleNamespace
import unittest
from unittest.mock import patch

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import hmk_analog as analog


class AnalogProtocolTests(unittest.TestCase):
    def test_usb_status_versions_keep_the_legacy_wire_format(self):
        payload = struct.pack("<14I", *range(14))
        for version, page, pages in ((1, 2, 3), (2, 7, 8)):
            response = bytes([0xA8, 0, version, page, pages, 0, 0, 0]) + payload
            self.assertEqual(analog.decode_usb_status(response, page, version), tuple(range(14)))
            with self.assertRaises(ValueError):
                analog.decode_usb_status(response, page - 1, version)
            with self.assertRaises(ValueError):
                analog.decode_usb_status(response[:-1], page, version)

    def test_usb_timing_deltas_handle_counter_wrap(self):
        first = (0xffffffff, 0xfffffff0, 0, 0xffffffff, 5, 0, 2)
        last = (1, 984, 720, 0, 6, 0, 2)
        result = analog.usb_timing_delta(first, last, 18_000_000)
        self.assertEqual(result["samples"], 2)
        self.assertAlmostEqual(result["mean_us"], 1000 / 36)
        self.assertEqual(result["max_us_since_boot"], 40)
        self.assertEqual(list(result["bins"].values()), [1, 1, 0, 0])
        self.assertIsNone(analog.usb_timing_delta(last, last, 18_000_000)["mean_us"])

    def test_fixed_tuning_and_sensor_rejection_diagnostic_are_wired(self):
        source = (ROOT / "port/libhmk/analog.c").read_text(encoding="utf-8")
        self.assertIn("he36_adc_tuning_fixed_diagnostic()", source)
        self.assertIn("he36_sensor_tuning_valid(tuning.sample_code, tuning.settle_us)", source)
        self.assertIn(
            'he36_board_error_handler("analog: invalid ADC tuning; range 0-7/1-500us")',
            source,
        )
        self.assertIn('he36_sensor_init(tuning.sample_code, tuning.settle_us)', source)
        self.assertIn('"analog: sensor init failed"', source)
        self.assertIn('"analog: ADC acquisition failed"', source)

    def test_scan_diagnostics_command_is_available_without_counters(self):
        source = (ROOT / "port/libhmk/analog.c").read_text(encoding="utf-8")
        header = (ROOT / "port/libhmk/include/he36_analog.h").read_text(encoding="utf-8")
        commands = (pathlib.Path(os.environ.get("HE36_TEST_LIBHMK", ROOT.parent / "libhmk")) / "src/commands.c").read_text(encoding="utf-8")

        self.assertIn("#ifdef HE36_FOUNDATION_APP\n#ifdef HE36_SCAN_DIAGNOSTICS", source)
        self.assertIn("response[0] = HE36_COMMAND_SCAN_DIAGNOSTICS;", source)
        self.assertIn("response[1] = 1u;", source)
        for expression in (
            "response[2] = he36_sensor_active_sample_code();",
            "memcpy(response + 3u, &settle_us, sizeof(settle_us));",
            "memcpy(response + 5u, &adc_hz, sizeof(adc_hz));",
            "memcpy(response + 9u, &tick_hz, sizeof(tick_hz));",
            "memcpy(response + 13u, &g_he36_scan_perf, sizeof(g_he36_scan_perf));",
            "response[61] = he36_sensor_processing_available() ? 0u : 1u;",
            "response[62] = 1u;",
            "response[63] = 1u;",
        ):
            self.assertIn(expression, source)
        self.assertIn("#ifdef HE36_FOUNDATION_APP\n  case HE36_COMMAND_SCAN_DIAGNOSTICS:", commands)
        self.assertIn('#ifdef HE36_FOUNDATION_APP\n#include "he36_analog.h"', commands)
        self.assertIn("#if defined(HE36_RGB_EFFECTS) && defined(HE36_PERSISTENT_SETTINGS)\n  case HE36_COMMAND_ADC_TUNING:", commands)
        self.assertIn("byte 62 is fast-scan", header)
        self.assertIn("byte 63 is counters-enabled", header)

    def test_tuning_request_and_decode_are_read_only_and_little_endian(self):
        packet = analog.tuning_request()
        self.assertEqual(len(packet), 64)
        self.assertEqual(packet[:3], bytes([0x9E, 0, 0]))
        self.assertEqual(packet[3:], bytes(61))

        reply = bytearray(64)
        reply[:6] = bytes([0x9E, 0, 0, 1, 12, 0])
        self.assertEqual(analog.decode_tuning_reply(bytes(reply)), {
            "saved_sample_code": 1, "saved_settle_us": 12,
        })
        reply[1] = 1
        with self.assertRaisesRegex(ValueError, "query failed"):
            analog.decode_tuning_reply(bytes(reply))

    def test_scan_stats_reply_reports_rate_and_errors(self):
        reply = bytearray(64)
        reply[0] = 0x96
        struct.pack_into("<II", reply, 1, 5701, 2)
        reply[9] = 1
        self.assertEqual(analog.decode_scan_stats_reply(bytes(reply)), {
            "reported_full_scan_hz": 5701,
            "sensor_scan_errors": 2,
            "saved_fifth_profile_active": True,
        })

    def test_scan_diagnostics_decode_version_fields_and_counters(self):
        reply = bytearray(64)
        reply[:13] = bytes([0x9F, 1, 1, 12, 0]) + struct.pack("<II", 12_000_000, 18_000_000)
        struct.pack_into("<12I", reply, 13, *range(100, 112))
        reply[61:64] = bytes([0, 1, 1])
        decoded = analog.decode_scan_diagnostics_reply(bytes(reply))
        self.assertEqual(decoded["active_sample_code"], 1)
        self.assertEqual(decoded["active_settle_us"], 12)
        self.assertEqual(decoded["adc_clock_hz"], 12_000_000)
        self.assertEqual(decoded["tick_clock_hz"], 18_000_000)
        self.assertEqual(decoded["counters"]["polls"], 100)
        self.assertEqual(decoded["counters"]["max_bank_ticks"], 111)
        self.assertFalse(decoded["raw_only"])
        self.assertTrue(decoded["fast_scan"])
        self.assertTrue(decoded["scan_counters_enabled"])
        self.assertTrue(decoded["scan_poll_profiling_available"])

        reply[63] = 3
        disabled = analog.decode_scan_diagnostics_reply(bytes(reply))
        self.assertTrue(disabled["scan_counters_enabled"])
        self.assertFalse(disabled["scan_poll_profiling_available"])
        self.assertIsNone(disabled["counters"]["polls"])
        self.assertIsNone(disabled["counters"]["max_poll_gap_ticks"])
        self.assertEqual(disabled["counters"]["accepted_banks"], 105)

        reply[1] = 2
        with self.assertRaisesRegex(ValueError, "unsupported scan diagnostics version"):
            analog.decode_scan_diagnostics_reply(bytes(reply))

    def test_telemetry_page_and_wrapping_counters(self):
        reply = bytes((0xA0, 1, 1, 0)) + struct.pack("<15I", *range(15))
        self.assertEqual(analog.decode_telemetry_reply(reply, 1), tuple(range(15)))
        with self.assertRaisesRegex(ValueError, "telemetry response"):
            analog.decode_telemetry_reply(reply, 2)
        self.assertEqual(analog.scan_counter_delta(0xFFFFFFFE, 3), 5)

    def test_scan_telemetry_without_detailed_samples_preserves_status(self):
        class CountersOnlyDevice:
            tick = 0

            def ask_command(self, request):
                command, page = request[:2]
                reply = bytearray(64)
                reply[0] = command
                if command == analog.COMMAND_SCAN_STATS:
                    return reply
                if command == analog.COMMAND_SCAN_DIAGNOSTICS:
                    reply[1:5] = bytes([1, 1, 12, 0])
                    struct.pack_into("<II", reply, 5, 12_000_000, 18_000_000)
                    reply[63] = 1
                    return reply
                if command != analog.COMMAND_SCAN_TELEMETRY:
                    raise AssertionError(f"unexpected command {command:#x}")
                reply[1:3] = bytes([1, page])
                words = [0] * 15
                if page == 0:
                    words[13:15] = [18_000_000, 4]
                elif page == 1:
                    words[:6] = [self.tick, self.tick // 750, self.tick // 2250,
                                 self.tick // 750, self.tick // 750, self.tick // 2250]
                    words[13] = 3
                    self.tick += 18_000_000
                elif page == 4:
                    words[3:6] = [2, 0x88, 1]
                struct.pack_into("<15I", reply, 4, *words)
                return reply

        output = io.StringIO()
        with redirect_stdout(output), patch.object(analog.time, "sleep"), patch.object(
            analog.time, "monotonic", side_effect=[0, 0, 1, 1]
        ):
            analog.command_scan_telemetry(
                CountersOnlyDevice(), SimpleNamespace(legacy=False, seconds=1, evidence=False)
            )
        result = json.loads(output.getvalue())
        self.assertEqual(result["rates_per_second"]["processed_matrices"], 8_000)
        self.assertEqual(result["counters"]["queue_high_water"], 3)
        self.assertEqual(result["configuration"]["bank_target_overruns"], 4)
        self.assertEqual(result["settings_pauses"], 2)
        self.assertEqual(result["qingke_interrupt_control"], 0x88)
        self.assertTrue(result["dma1_ch1_irq_enabled"])
        for timing in result["timings"].values():
            self.assertEqual(timing["window_count"], 0)
            self.assertIsNone(timing["window_mean_ticks"])
            self.assertIsNone(timing["boot_max_ticks"])

    def test_usb_perf_falls_back_to_status_v1(self):
        class StatusV1Device:
            tick = 0

            def ask_command(self, request):
                if request[0] == analog.COMMAND_USB_STATUS:
                    page, version = request[2:4]
                    if version == 2:
                        if page != 3:
                            raise AssertionError("unexpected extended status page")
                        return bytes([request[0], 1, 1, page, 3]) + bytes(59)
                    words = [0] * 14
                    if page == 1:
                        words[3] = self.tick // 18_000_000
                    return bytes([request[0], 0, 1, page, 3, 0, 0, 0]) + struct.pack("<14I", *words)
                if request[0] != analog.COMMAND_SCAN_TELEMETRY:
                    raise AssertionError("unexpected scan command")
                page = request[1]
                words = [0] * 15
                if page == 0:
                    words[13] = 18_000_000
                else:
                    words[0] = self.tick
                    words[2] = words[5] = self.tick // 2250
                    self.tick += 18_000_000
                return bytes([request[0], 1, page, 0]) + struct.pack("<15I", *words)

        output = io.StringIO()
        with redirect_stdout(output), patch.object(analog.time, "sleep"):
            analog.command_usb_perf(StatusV1Device(), SimpleNamespace(baseline=False, seconds=1))
        result = json.loads(output.getvalue())
        self.assertFalse(result["usb_performance_timing_available"])
        self.assertEqual(result["processed_matrix_hz"], 8_000)
        self.assertEqual(result["keyboard_completed"], 1)

    def test_raw_noise_reads_only_unfiltered_key_samples(self):
        def reply(request):
            self.assertEqual(request[:3], bytes([0xA5, 1, 2]))
            self.assertEqual(request[8:], bytes(56))
            key = request[7]
            return bytearray(struct.pack("<4B4sIBHHH45x", 0xA5, 1, 2, 0, request[3:7],
                                         22, key, 2048 + key, 2047 - key, 1234))

        dev = SimpleNamespace(ask_command=reply)
        self.assertEqual(analog.capture_raw_noise(dev, 2),
                         [[2048 + i] * 2 for i in range(36)])
        for index in (0, 1, 2, 3, 4, 12, 13, 15):
            def bad(request):
                data = reply(request)
                data[index] ^= 1
                return data
            with self.subTest(index=index), self.assertRaises(ValueError):
                analog.capture_raw_noise(SimpleNamespace(ask_command=bad), 2)

        def changing(request):
            data = reply(request)
            data[8] ^= request[3] & 1
            return data
        with self.assertRaises(ValueError):
            analog.capture_raw_noise(SimpleNamespace(ask_command=changing), 2)

    def test_request_is_read_only_analog_command(self):
        packet = analog.analog_request(21)
        self.assertEqual(len(packet), 64)
        self.assertEqual(packet[0:2], bytes([analog.COMMAND_ANALOG_INFO, 21]))
        self.assertEqual(packet[2:], bytes(62))

    def test_request_rejects_out_of_range_offset(self):
        for offset in (-1, 36):
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                analog.analog_request(offset)

    def test_decode_first_bank_page(self):
        reply = bytearray(64)
        reply[0] = analog.COMMAND_ANALOG_INFO
        for i in range(21):
            struct.pack_into("<HB", reply, 1 + i * 3, 1000 + i, 10 + i)
        samples = analog.decode_analog_reply(bytes(reply), 0)
        self.assertEqual(len(samples), 21)
        self.assertEqual(samples[0], analog.AnalogSample(0, 0, 0, 1000, 10))
        self.assertEqual(samples[-1], analog.AnalogSample(20, 1, 8, 1020, 30))

    def test_decode_second_page_stops_after_key_35(self):
        reply = bytearray(64)
        reply[0] = analog.COMMAND_ANALOG_INFO
        for i in range(21):
            struct.pack_into("<HB", reply, 1 + i * 3, 2000 + i, 80 + i)
        samples = analog.decode_analog_reply(bytes(reply), 21)
        self.assertEqual(len(samples), 15)
        self.assertEqual(samples[0].key, 21)
        self.assertEqual(samples[0].bank, 1)
        self.assertEqual(samples[0].slot, 9)
        self.assertEqual(samples[-1], analog.AnalogSample(35, 2, 11, 2014, 94))

    def test_decode_rejects_short_or_wrong_command_reply(self):
        with self.assertRaisesRegex(ValueError, "short analog response"):
            analog.decode_analog_reply(bytes(63), 0)
        reply = bytearray(64)
        reply[0] = 255
        with self.assertRaisesRegex(ValueError, "echoed command"):
            analog.decode_analog_reply(bytes(reply), 0)

    def test_summary_reports_polarity_distance_and_actuation_reach(self):
        rest = [analog.AnalogSample(4, 0, 4, adc, 0) for adc in (3000, 2998, 3002)]
        pressed = [analog.AnalogSample(4, 0, 4, adc, distance)
                   for adc, distance in ((2000, 80), (1900, 89), (1800, 110))]
        result = analog.summarize(rest, pressed)
        self.assertEqual(result["rest_adc_median"], 3000)
        self.assertEqual(result["press_adc_median"], 1900)
        self.assertEqual(result["adc_movement"], -1100)
        self.assertEqual(result["press_distance_max"], 110)
        self.assertTrue(result["distance_reached_default_point"])
        self.assertEqual(result["default_actuation_point"], 89)

    def test_summary_does_not_call_below_threshold_an_actuation(self):
        rest = [analog.AnalogSample(8, 0, 8, 3000, 0)]
        pressed = [analog.AnalogSample(8, 0, 8, 2800, 88)]
        result = analog.summarize(rest, pressed)
        self.assertFalse(result["distance_reached_default_point"])

    def test_summary_rejects_mixed_key_captures(self):
        rest = [analog.AnalogSample(1, 0, 1, 3000, 0)]
        pressed = [analog.AnalogSample(2, 0, 2, 2000, 100)]
        with self.assertRaisesRegex(ValueError, "one key"):
            analog.summarize(rest, pressed)

    def test_repeated_capture_reports_movement_spread(self):
        rest = [analog.AnalogSample(3, 0, 3, 3000, 0)]
        cycles = [
            [analog.AnalogSample(3, 0, 3, 2000, 90)],
            [analog.AnalogSample(3, 0, 3, 1900, 100)],
            [analog.AnalogSample(3, 0, 3, 1800, 110)],
        ]
        result = analog.summarize_cycles(rest, cycles)
        self.assertEqual(result["repetitions"], 3)
        self.assertEqual(result["adc_movement_min"], -1200)
        self.assertEqual(result["adc_movement_max"], -1000)
        self.assertEqual(result["adc_movement_spread"], 200)
        self.assertTrue(result["all_reached_default_actuation_point"])

    def test_repeated_capture_rejects_empty_cycles(self):
        rest = [analog.AnalogSample(3, 0, 3, 3000, 0)]
        with self.assertRaisesRegex(ValueError, "press cycle"):
            analog.summarize_cycles(rest, [[]])


if __name__ == "__main__":
    unittest.main()
