"""Numbered release and Foundation publishing gates, with no hardware access."""
from __future__ import annotations

import hashlib
import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import release

START = 0x08000100
CAPACITY = 0x0801DF00 - START
APP = "he36_hmk.bin"


class ReleaseVersionTests(unittest.TestCase):
    def test_bumps_reset_only_less_significant_components(self):
        self.assertEqual(release.next_version("1.2.9"), "1.2.10")
        self.assertEqual(release.next_version("1.2.254", "iteration"), "1.2.255")
        self.assertEqual(release.next_version("1.2.255", "version"), "1.3.0")
        self.assertEqual(release.next_version("1.255.255", "number"), "2.0.0")
        self.assertEqual(release.next_version("0.0.0"), "0.0.1")

    def test_malformed_and_overflowing_versions_are_refused(self):
        for current in ("", "1", "1.2", "v1.2.3", "1.2.3.4", "01.2.3", "1.02.3",
                        "1.2.03", "1.-2.3", "1.2.+3", "1.2.3\n", " 1.2.3",
                        "256.0.0", "0.256.0", "0.0.256", "1.2.3/../4"):
            with self.subTest(current=current), self.assertRaises(ValueError):
                release.next_version(current)
        for bump in ("number", "version", "iteration", "invalid"):
            with self.subTest(bump=bump), self.assertRaises(ValueError):
                release.next_version("255.255.255", bump)
        with self.assertRaises(ValueError):
            release.next_version("1.2.3", "invalid")


class ReleaseStageTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.artifacts = Path(tmp.name) / "artifacts"
        self.firmware = Path(tmp.name) / "firmware"
        self.artifacts.mkdir()
        self.firmware.mkdir()
        shipped = ROOT / "web/static/firmware"
        manifest = json.loads((shipped / "latest.json").read_text(encoding="utf-8"))
        self.assertEqual(manifest["filename"], f"he36-{manifest['version']}.bin")
        self.assertEqual([p.name for p in shipped.glob("*.bin")], [manifest["filename"]])
        self.data = (shipped / manifest["filename"]).read_bytes()
        self.assertEqual(manifest["sha256"], hashlib.sha256(self.data).hexdigest())
        self.assertEqual(manifest["size"], len(self.data))
        # Use a known version in the sandbox even as the repository advances.
        manifest.update(version="1.0.9", filename="he36-1.0.9.bin")
        (self.firmware / manifest["filename"]).write_bytes(self.data)
        (self.firmware / "latest.json").write_text(json.dumps(manifest), encoding="utf-8")

    def prepare(self, data, *, report=None, record=None):
        digest = hashlib.sha256(data).hexdigest()
        (self.artifacts / APP).write_bytes(data)
        validation = dict(ok=True, checks=[{"check": "elf.type", "ok": True}],
                          sha256=digest, image_size=len(data), entry=START,
                          flash_start=START, image_end=START + len(data))
        validation.update(report or {})
        foundation = dict(file=APP, start=hex(START), size=len(data), sha256=digest)
        foundation.update(record or {})
        (self.artifacts / "he36_hmk.json").write_text(json.dumps(validation), encoding="utf-8")
        (self.artifacts / "he36_foundation.json").write_text(
            json.dumps([foundation]), encoding="utf-8")

    def assert_rejected(self, version="1.0.10"):
        def snapshot():
            return {p.name: p.read_bytes() for p in self.firmware.iterdir()}
        before = snapshot()
        with self.assertRaises(ValueError):
            release.stage(self.artifacts, self.firmware, version)
        self.assertEqual(snapshot(), before)

    def test_publish_exact_image_and_retire_previous_binary(self):
        self.prepare(self.data)
        release.stage(self.artifacts, self.firmware, "1.0.10")
        name = "he36-1.0.10.bin"
        self.assertEqual([p.name for p in self.firmware.glob("*.bin")], [name])
        self.assertEqual((self.firmware / name).read_bytes(), self.data)
        latest = json.loads((self.firmware / "latest.json").read_text(encoding="utf-8"))
        self.assertEqual(latest, dict(version="1.0.10", filename=name, size=len(self.data),
                                      sha256=hashlib.sha256(self.data).hexdigest()))
        self.assert_rejected("1.0.9")  # Numeric ordering across the 9 -> 10 transition.

    def test_refuse_reuse_downgrade_and_unsafe_names(self):
        self.prepare(self.data)
        for version in ("1.0.9", "1.0.8", "0.255.255", "1.0.010", "1.0.256", "../2.0.0"):
            with self.subTest(version=version):
                self.assert_rejected(version)

    def test_refuse_tampered_or_ambiguous_current_release(self):
        self.prepare(self.data)
        extra = self.firmware / "other.bin"
        extra.write_bytes(self.data)
        self.assert_rejected()
        extra.unlink()
        (self.firmware / "he36-1.0.9.bin").write_bytes(self.data[:-1] + bytes([self.data[-1] ^ 1]))
        self.assert_rejected()

    def test_interrupted_manifest_swap_keeps_last_working_release(self):
        self.prepare(self.data)
        manifest = self.firmware / "latest.json"
        previous = manifest.read_bytes()
        with mock.patch("release.os.replace", side_effect=OSError("swap failed")):
            with self.assertRaises(OSError):
                release.stage(self.artifacts, self.firmware, "1.0.10")
        self.assertEqual(manifest.read_bytes(), previous)
        self.assertEqual((self.firmware / "he36-1.0.9.bin").read_bytes(), self.data)
        self.assertFalse((self.firmware / "he36-1.0.10.bin").exists())

    def test_experimental_label_only_applies_to_selected_build(self):
        self.prepare(self.data)
        release.stage(self.artifacts, self.firmware, "1.0.10", early_bank_8us=True)
        path = self.firmware / "latest.json"
        self.assertEqual(release.read(path)["experimental"], "early-bank-8us")
        release.stage(self.artifacts, self.firmware, "1.0.11")
        self.assertNotIn("experimental", release.read(path))

    def test_locked_previous_binary_rolls_back_manifest(self):
        self.prepare(self.data)
        before = {p.name: p.read_bytes() for p in self.firmware.iterdir()}
        unlink = Path.unlink

        def locked(path, *args, **kwargs):
            if path.name == "he36-1.0.9.bin":
                raise PermissionError("file in use")
            return unlink(path, *args, **kwargs)

        with mock.patch.object(Path, "unlink", locked), self.assertRaises(PermissionError):
            release.stage(self.artifacts, self.firmware, "1.0.10")
        self.assertEqual({p.name: p.read_bytes() for p in self.firmware.iterdir()}, before)

    def test_refuse_failed_or_mismatched_reports(self):
        for field, value in (("ok", False), ("checks", []), ("checks", [None]), ("checks", [{"ok": True}, {"ok": False}]),
                             ("sha256", "0" * 64), ("image_size", len(self.data) + 4),
                             ("entry", START + 4), ("flash_start", START - 256),
                             ("image_end", START + len(self.data) + 4)):
            with self.subTest(report=field, value=value):
                self.prepare(self.data, report={field: value})
                self.assert_rejected()
        for field, value in (("file", "he36_recovery.bin"), ("start", hex(START - 256)),
                             ("size", len(self.data) - 4), ("sha256", "f" * 64)):
            with self.subTest(record=field):
                self.prepare(self.data, record={field: value})
                self.assert_rejected()

    def test_refuse_invalid_vectors_even_when_hashes_match(self):
        for offset in (0, 4, 8, 12, 16, 64):
            with self.subTest(offset=offset):
                damaged = bytearray(self.data)
                struct.pack_into("<I", damaged, offset, 0)
                self.prepare(damaged)
                self.assert_rejected()
        # A syntactically correct LUI/ADDI sequence can target the vector
        # table, an odd address, or memory beyond the uploaded image.
        for target in (START, START + 0x1E1, START + len(self.data)):
            with self.subTest(handler=target):
                damaged = bytearray(self.data)
                upper = (target + 0x800) & ~0xFFF
                struct.pack_into("<II", damaged, 0, upper | 0x2B7,
                                 ((target & 0xFFF) << 20) | 0x28293)
                self.prepare(damaged)
                self.assert_rejected()
        for size in (508, len(self.data) - 1, CAPACITY + 4):
            with self.subTest(size=size):
                self.prepare(self.data[:size].ljust(size, b"\0"))
                self.assert_rejected()


if __name__ == "__main__":
    unittest.main()
