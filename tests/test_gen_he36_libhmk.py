"""Regression tests for the generated libhmk keymap and metadata."""
from __future__ import annotations

import gzip
import importlib.util
import json
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
GENERATOR_PATH = ROOT / "tools" / "gen_he36_libhmk.py"
SPEC = importlib.util.spec_from_file_location("gen_he36_libhmk", GENERATOR_PATH)
assert SPEC is not None and SPEC.loader is not None
generator = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(generator)


class LibhmkGeneratorTests(unittest.TestCase):
    def test_sensor_table_names_match_their_hid_usages(self) -> None:
        table = generator.parse_table()
        self.assertEqual(len(table), 36)
        for name, usage in table:
            self.assertTrue(generator.keycode(name, usage))

    def test_mismatched_legend_and_usage_fails(self) -> None:
        source = generator.MAP_C.read_text(encoding="utf-8")
        original = (
            "0x29u, 0x1Eu, 0x1Fu, 0x20u, 0x21u, 0x22u, 0x23u, "
            "0x2Bu, 0x14u, 0x1Au")
        changed = original.replace("0x14u", "0x28u")
        self.assertIn(original, source)
        with tempfile.TemporaryDirectory() as temp:
            map_path = Path(temp) / "sensor_map.c"
            map_path.write_text(source.replace(original, changed, 1),
                                encoding="utf-8")
            with mock.patch.object(generator, "MAP_C", map_path):
                with self.assertRaisesRegex(SystemExit, "legend 'Q' maps to HID"):
                    generator.parse_table()

    def test_duplicate_hid_usage_fails(self) -> None:
        source = generator.MAP_C.read_text(encoding="utf-8")
        original = (
            "0x29u, 0x1Eu, 0x1Fu, 0x20u, 0x21u, 0x22u, 0x23u, "
            "0x2Bu, 0x14u, 0x1Au")
        changed = original.replace("0x14u", "0x29u")
        self.assertIn(original, source)
        with tempfile.TemporaryDirectory() as temp:
            map_path = Path(temp) / "sensor_map.c"
            map_path.write_text(source.replace(original, changed, 1),
                                encoding="utf-8")
            with mock.patch.object(generator, "MAP_C", map_path):
                with self.assertRaisesRegex(SystemExit, "HID usages must be unique"):
                    generator.parse_table()

    def test_two_independent_hold_layers_are_bound_in_every_profile(self) -> None:
        table = generator.parse_table()
        profile = generator.default_keymaps(table)
        self.assertEqual(profile[0][25:27], ["MO(2)", "MO(1)"])
        self.assertEqual(profile[1][25:27], ["MO(2)", "MO(1)"])
        self.assertEqual(profile[2][25:27], ["MO(2)", "MO(1)"])
        self.assertIn("KC_F1", profile[1])
        self.assertIn("KC_AUDIO_MUTE", profile[2])
        self.assertEqual(len(profile), 4)
        self.assertEqual([len(layer) for layer in profile], [36] * 4)

    def test_metadata_describes_all_profiles_and_default_keymaps(self) -> None:
        table = generator.parse_table()
        text, raw_size, compressed_size = generator.render_metadata(table)
        payload = text.split("#define KEYBOARD_METADATA \\\n", 1)[1].split(
            "\n\n#endif", 1)[0]
        compressed = bytes(int(value, 16)
                           for value in re.findall(r"0x([0-9A-F]{2})", payload))
        metadata = json.loads(gzip.decompress(compressed))
        expected_profile = generator.default_keymaps(table)[:3]

        self.assertEqual(len(compressed), compressed_size)
        self.assertEqual(len(json.dumps(metadata).encode("utf-8")), raw_size)
        self.assertEqual((metadata["numProfiles"], metadata["numLayers"],
                          metadata["numKeys"], metadata["numAdvancedKeys"]),
                         (4, 3, 36, 32))
        self.assertEqual(metadata["defaultKeymaps"], [
            expected_profile for _ in range(4)
        ])
        self.assertEqual(metadata["defaultKeymaps"][0][0][25:27],
                         ["MO(2)", "MO(1)"])
        self.assertEqual(metadata["layout"], {"keymap": []})
        self.assertTrue(metadata["he36LedConfig"])
        self.assertTrue(metadata["he36LayerRgb"])
        self.assertTrue(metadata["he36MouseMotion"])
        self.assertTrue(metadata["he36ScanStats"])

    def test_rgb_metadata_matches_seven_profile_storage(self) -> None:
        table = generator.parse_table()
        text, _, _ = generator.render_metadata(
            table, persistent=True, foundation=True, rgb_effects=True,
            transport_diagnostics=True, usb_status_pages=True, lighting_policy=True)
        payload = text.split("#define KEYBOARD_METADATA", 1)[1]
        data = bytes(int(x, 16) for x in re.findall(r"0x([0-9A-F]{2})", payload))
        meta = json.loads(gzip.decompress(data))
        self.assertEqual(meta["numProfiles"], 7)
        self.assertEqual(meta["defaultKeymaps"], [generator.default_keymaps(table)[:3]] * 7)
        for capability in ("he36ProfileNames", "he36AdcTuning", "he36UsbStatusPages",
                           "he36TransportDiagnostics", "he36LightingPolicy",
                           "he36Foundation", "he36PersistentSettings"):
            self.assertTrue(meta[capability])

    def test_committed_generated_headers_are_current(self) -> None:
        result = subprocess.run(
            [sys.executable, str(GENERATOR_PATH), "--check"],
            cwd=ROOT, text=True, capture_output=True, check=False)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("generated headers are up to date", result.stdout)

    def test_check_rejects_stale_headers_without_rewriting(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            output = Path(temp)
            keymap = output / "he36_keymap.h"
            metadata = output / "metadata.h"
            keymap.write_text("stale keymap\n", encoding="utf-8")
            metadata.write_text("stale metadata\n", encoding="utf-8")
            with (
                mock.patch.object(generator, "OUT", output),
                mock.patch.object(sys, "argv", [str(GENERATOR_PATH), "--check"]),
            ):
                with self.assertRaisesRegex(SystemExit, "generated headers are stale"):
                    generator.main()
            self.assertEqual(keymap.read_text(encoding="utf-8"), "stale keymap\n")
            self.assertEqual(metadata.read_text(encoding="utf-8"), "stale metadata\n")


if __name__ == "__main__":
    unittest.main()
