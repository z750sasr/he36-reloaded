import importlib.util
import tempfile
import unittest
from pathlib import Path

APP = Path(__file__).resolve().parents[1] / "tools" / "profile-switcher" / "he36_profile_switcher.py"
SPEC = importlib.util.spec_from_file_location("he36_profile_switcher", APP)
assert SPEC and SPEC.loader
switcher = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(switcher)


class ConfigurationTests(unittest.TestCase):
    def test_tray_icon_image_has_expected_size(self):
        image = switcher.create_tray_image()
        self.assertEqual(image.size, (64, 64))
        self.assertEqual(image.mode, "RGBA")

    def test_first_matching_rule_wins_case_insensitively(self):
        config = switcher.validate_config(
            {
                "default_profile": 1,
                "rules": [
                    {"process": "game.exe", "profile": 2},
                    {"process": "editor.exe", "profile": 3},
                ],
            }
        )
        self.assertEqual(
            switcher.desired_profile(config["rules"], {"editor.exe", "game.exe"}, config["default_profile"]),
            1,
        )

    def test_default_is_used_when_no_application_matches(self):
        config = switcher.validate_config({"default_profile": 4, "rules": []})
        self.assertEqual(switcher.desired_profile(config["rules"], {"notepad.exe"}, 3), 3)

    def test_default_may_also_be_selected_by_an_application_rule(self):
        config = switcher.validate_config(
            {"default_profile": 1, "rules": [{"process": "launcher.exe", "profile": 1}]}
        )
        self.assertEqual(config["rules"][0]["profile"], 0)

    def test_profile_numbers_are_one_based_and_profile_five_is_supported(self):
        self.assertEqual(switcher.validate_config({"default_profile": 1})["default_profile"], 0)
        config = switcher.validate_config(
            {"default_profile": 5, "rules": [{"process": "game.exe", "profile": 5}]}
        )
        self.assertEqual(config["default_profile"], 4)
        self.assertEqual(config["rules"][0]["profile"], 4)
        self.assertEqual(switcher.desired_profile(config["rules"], {"game.exe"}, 0), 4)

    def test_set_active_profile_five_encodes_firmware_index_four(self):
        packet = switcher.make_report(switcher.SET_ACTIVE_PROFILE, [4])
        self.assertEqual(packet[:3], bytes([0x9D, 4, 0]))

    def test_all_seven_profile_numbers_round_trip_to_wire_indices(self):
        for number in range(1, 8):
            config = switcher.validate_config({"default_profile": number})
            packet = switcher.make_report(switcher.SET_ACTIVE_PROFILE, [config["default_profile"]])
            self.assertEqual(packet[:3], bytes([0x9D, number - 1, 0]))

    def test_invalid_paths_profiles_and_duplicate_process_names_are_rejected(self):
        invalid = [
            {"rules": [{"process": "C:/Games/game.exe", "profile": 1}]},
            {"rules": [{"process": "game.exe", "profile": 8}]},
            {"rules": [{"process": "game.exe", "profile": 1}, {"process": "GAME.EXE", "profile": 2}]},
        ]
        for config in invalid:
            with self.subTest(config=config), self.assertRaises(switcher.ConfigurationError):
                switcher.validate_config(config)

    def test_load_config_creates_config_at_requested_path(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "config.json"
            config = switcher.load_config(path)
            self.assertEqual(config["default_profile"], 0)
            self.assertEqual(config["rules"], [])
            self.assertTrue(path.is_file())


class FakeHidHandle:
    def __init__(self, responses):
        self.responses = list(responses)
        self.writes = []

    def write(self, packet):
        self.writes.append(bytes(packet))
        return len(packet)

    def read(self, size, timeout):
        self.asserted_size = size
        self.timeout = timeout
        return list(self.responses.pop(0))

    def close(self):
        pass


class HidProtocolTests(unittest.TestCase):
    def test_command_report_is_64_bytes_and_zero_padded(self):
        packet = switcher.make_report(switcher.SET_ACTIVE_PROFILE, [3])
        self.assertEqual(len(packet), 64)
        self.assertEqual(packet[:3], bytes([0x9D, 3, 0]))
        self.assertEqual(packet[-1], 0)

    def test_response_accepts_zero_report_id_and_raw_report(self):
        raw = bytes([switcher.GET_PROFILE, 2]) + bytes(62)
        self.assertEqual(switcher.unpack_response(raw, switcher.GET_PROFILE), raw)
        self.assertEqual(switcher.unpack_response(bytes([0]) + raw, switcher.GET_PROFILE), raw)

    def test_response_rejects_wrong_command_and_short_report(self):
        with self.assertRaises(RuntimeError):
            switcher.unpack_response(bytes(64), switcher.GET_PROFILE)
        with self.assertRaises(RuntimeError):
            switcher.unpack_response(bytes([switcher.GET_PROFILE]), switcher.GET_PROFILE)

    def test_device_match_checks_vid_pid_and_vendor_usage(self):
        config = {"vendor_id": 0x1209, "product_id": 1, "usage_page": 0xFFAB, "usage": 0xAB}
        device = {**config, "path": b"fake"}
        self.assertEqual(switcher.choose_device([device], config), device)
        self.assertIsNone(switcher.choose_device([{**device, "usage": 0}], config))

    def test_multiple_keyboards_are_not_guessed(self):
        config = {"vendor_id": 0x1209, "product_id": 1, "usage_page": 0xFFAB, "usage": 0xAB}
        device = {**config, "path": b"fake"}
        with self.assertRaises(RuntimeError):
            switcher.choose_device([device, {**device, "path": b"other"}], config)

    def test_switch_reads_profile_then_sends_only_runtime_activation(self):
        import logging

        current = bytes([switcher.GET_PROFILE, 0]) + bytes(62)
        selected = bytes([switcher.SET_ACTIVE_PROFILE, 0, 2]) + bytes(61)
        app = switcher.ProfileSwitcher({}, logging.getLogger("test"))
        handle = FakeHidHandle([current, selected])
        app.handle = handle
        app.switch_to(2)
        self.assertEqual(len(handle.writes), 2)
        self.assertEqual(handle.writes[0][1], switcher.GET_PROFILE)
        self.assertEqual(handle.writes[1][1:3], bytes([switcher.SET_ACTIVE_PROFILE, 2]))
        self.assertNotIn(bytes([0, 0x94]), [write[:2] for write in handle.writes])

    def test_target_activation_failure_is_reported(self):
        import logging

        current = bytes([switcher.GET_PROFILE, 0]) + bytes(62)
        rejected = bytes([switcher.SET_ACTIVE_PROFILE, 1, 0]) + bytes(61)
        app = switcher.ProfileSwitcher({}, logging.getLogger("test"))
        app.handle = FakeHidHandle([current, rejected])
        with self.assertRaisesRegex(RuntimeError, "rejected"):
            app.switch_to(2)

    def test_no_write_when_target_profile_is_already_active(self):
        import logging

        current = bytes([switcher.GET_PROFILE, 3]) + bytes(62)
        app = switcher.ProfileSwitcher({}, logging.getLogger("test"))
        handle = FakeHidHandle([current])
        app.handle = handle
        app.switch_to(3)
        self.assertEqual(len(handle.writes), 1)


if __name__ == "__main__":
    unittest.main()
