from __future__ import annotations

import pathlib
import struct
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import hmk_analog as analog


class AnalogProtocolTests(unittest.TestCase):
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
