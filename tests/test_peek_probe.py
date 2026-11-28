"""Host-only regression checks for Phase 7 persistence quarantine."""
from __future__ import annotations

import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class PersistenceQuarantineTests(unittest.TestCase):
    def test_probe_source_contains_no_flash_or_store_write_path(self) -> None:
        source = (ROOT / "src" / "app" / "main_flashprobe.c").read_text(
            encoding="utf-8")
        self.assertIn("intentionally inert", source)
        self.assertNotIn("he36_flash_erase_sector", source)
        self.assertNotIn("he36_flash_program", source)
        self.assertNotIn("he36_store_save", source)
        self.assertNotIn("HE36_ENABLE_UNSAFE_FLASH_PROBE", source)

    def test_common_flash_tool_requires_digest_and_uses_immutable_bytes(self) -> None:
        source = (ROOT / "tools" / "flash.ps1").read_text(encoding="utf-8")
        self.assertIn("[string]$ExpectedSha256", source)
        self.assertIn("$ExpectedSha256 -notmatch '^[0-9A-Fa-f]{64}$'", source)
        self.assertIn("$sha -ne $ExpectedSha256.ToUpperInvariant()", source)
        self.assertIn("WriteAllBytes($tmpImage, $bytes)", source)
        self.assertIn("$tmpImage.Replace", source)
        self.assertIn("Remove-Item $tmpImage", source)
        self.assertIn("$probeName -match 'flashprobe'", source)
        self.assertIn("$legacyProbeSha256", source)

    def _run_flash_tool(self, image: Path, temp_dir: str,
                        expected_sha256: str | None = None) -> subprocess.CompletedProcess[str]:
        import hashlib

        digest = expected_sha256 or hashlib.sha256(image.read_bytes()).hexdigest()
        return subprocess.run(
            ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass",
             "-File", str(ROOT / "tools" / "flash.ps1"), "-Image", str(image),
             "-ExpectedSha256", digest,
             "-OpenOcd", str(Path(temp_dir) / "missing-openocd.exe")],
            cwd=ROOT, capture_output=True, text=True, check=False)

    def test_flash_tool_rejects_probe_named_file_without_openocd(self) -> None:
        import tempfile

        with tempfile.TemporaryDirectory() as temp_dir:
            image = Path(temp_dir) / "he36_flashprobe.bin"
            image.write_bytes(b"not firmware")
            result = self._run_flash_tool(image, temp_dir)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("refusing quarantined persistence probe image",
                      result.stdout + result.stderr)

    def test_flash_tool_rejects_wrong_expected_digest_before_openocd(self) -> None:
        import tempfile

        with tempfile.TemporaryDirectory() as temp_dir:
            image = Path(temp_dir) / "approved-name.bin"
            image.write_bytes(b"a host-only fixture")
            result = self._run_flash_tool(image, temp_dir, "0" * 64)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("does not match -ExpectedSha256",
                      result.stdout + result.stderr)

    def test_flash_tool_rejects_renamed_legacy_probe_digest(self) -> None:
        import hashlib
        import shutil
        import tempfile

        legacy_hashes = {
            "b65aebcc74307849486eb22faf11fa7895c51ab9d02d4a564ac8c089ecd18d0d",
            "7a2bed4bffdf5ca74366097903466082b97e98c75ff9cb5a530af4e39e2f295d",
        }
        source = next((p for p in ROOT.glob("build*/artifacts/he36_flashprobe.bin")
                       if hashlib.sha256(p.read_bytes()).hexdigest() in legacy_hashes),
                      None)
        if source is None:
            self.skipTest("no archived legacy probe binary is present")

        with tempfile.TemporaryDirectory() as temp_dir:
            renamed = Path(temp_dir) / "image.bin"
            shutil.copyfile(source, renamed)
            result = self._run_flash_tool(renamed, temp_dir)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("refusing quarantined persistence probe image",
                      result.stdout + result.stderr)

    def test_legacy_peek_refuses_before_any_live_read(self) -> None:
        source = (ROOT / "tools" / "peek.py").read_text(encoding="utf-8")
        self.assertNotIn("read_words", source)
        self.assertNotIn("subprocess", source)
        result = subprocess.run(
            [sys.executable, "-B", str(ROOT / "tools" / "peek.py")],
            cwd=ROOT, capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 3)
        self.assertIn("No device read was attempted", result.stderr)

    def test_legacy_device_read_and_recovery_tools_are_disabled_stubs(self) -> None:
        read_source = (ROOT / "tools" / "read_state.py").read_text(encoding="utf-8")
        self.assertNotIn("subprocess", read_source)
        self.assertNotIn("openocd", read_source.lower())
        read_result = subprocess.run(
            [sys.executable, "-B", str(ROOT / "tools" / "read_state.py")],
            cwd=ROOT, capture_output=True, text=True, check=False)
        self.assertEqual(read_result.returncode, 3)
        self.assertIn("performs no device reads", read_result.stderr)

        for name in ("status.ps1", "revive.ps1", "replug_check.ps1"):
            source = (ROOT / "tools" / name).read_text(encoding="utf-8")
            self.assertNotIn("openocd -s", source.lower())
            self.assertNotIn("reset halt", source.lower())
            self.assertNotIn("reg pc", source.lower())
            self.assertNotIn("resume}", source.lower())
            self.assertNotIn("flash.ps1)", source.lower())
            result = subprocess.run(
                ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass",
                 "-File", str(ROOT / "tools" / name)],
                cwd=ROOT, capture_output=True, text=True, check=False)
            self.assertEqual(result.returncode, 3)
            self.assertIn("is retired", result.stdout + result.stderr)

        boot_source = (ROOT / "tools" / "boot_probe.py").read_text(encoding="utf-8")
        self.assertNotIn("subprocess", boot_source)
        boot_result = subprocess.run(
            [sys.executable, "-B", str(ROOT / "tools" / "boot_probe.py")],
            cwd=ROOT, capture_output=True, text=True, check=False)
        self.assertEqual(boot_result.returncode, 3)
        self.assertIn("performs no debugger", boot_result.stderr)

    def test_restore_wrapper_is_disabled_without_reading_or_flashing(self) -> None:
        script = ROOT / "tools" / "restore_kbd.ps1"
        source = script.read_text(encoding="utf-8")
        self.assertNotIn("Get-FileHash", source)
        self.assertNotIn("ReadAllBytes", source)
        self.assertNotIn("flash.ps1", source)
        result = subprocess.run(
            ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass",
             "-File", str(script)],
            cwd=ROOT, capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 3)
        self.assertIn("is disabled", result.stdout + result.stderr)

    def test_persistence_wrapper_dry_run_and_normal_mode_are_fail_closed(self) -> None:
        script = ROOT / "tools" / "persist_check.ps1"
        dry = subprocess.run(
            ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass",
             "-File", str(script), "-DryRun"],
            cwd=ROOT, capture_output=True, text=True, check=False)
        self.assertEqual(dry.returncode, 0)
        self.assertIn("quarantined", dry.stdout)
        blocked = subprocess.run(
            ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass",
             "-File", str(script)],
            cwd=ROOT, capture_output=True, text=True, check=False)
        self.assertEqual(blocked.returncode, 3)
        self.assertIn("no device operation was attempted", blocked.stdout)


if __name__ == "__main__":
    unittest.main()
