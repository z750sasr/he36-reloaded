"""Regression guards for libhmk's polled-USB HID sender."""
from __future__ import annotations

import os
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LIBHMK = Path(os.environ.get("HE36_TEST_LIBHMK", ROOT.parent / "libhmk")) / "src"


def function_body(source: str, signature: str) -> str:
    match = re.search(signature, source)
    if match is None:
        raise AssertionError(f"function not found: {signature}")
    start = source.find("{", match.end())
    if start < 0:
        raise AssertionError(f"function body not found: {signature}")
    depth = 0
    for index in range(start, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[start + 1:index]
    raise AssertionError(f"unterminated function: {signature}")


class HidNonblockingTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.hid = (LIBHMK / "hid.c").read_text(encoding="utf-8")
        cls.layout = (LIBHMK / "layout.c").read_text(encoding="utf-8")
        cls.analog = (ROOT / "port" / "libhmk" / "analog.c").read_text(
            encoding="utf-8")
        cls.board = (ROOT / "port" / "libhmk" / "board.c").read_text(
            encoding="utf-8")

    def test_hid_sender_never_waits_for_controller_completion(self) -> None:
        body = function_body(self.hid, r"void\s+hid_send_reports\s*\(")
        self.assertNotRegex(body, r"\bwhile\s*\(")
        self.assertNotIn("tud_task()", body)
        self.assertIn("hid_send_keyboard_report();", body)
        self.assertIn("hid_send_hid_report(REPORT_ID_SYSTEM_CONTROL);", body)

    def test_keyboard_snapshot_advances_only_after_report_is_accepted(self) -> None:
        body = function_body(
            self.hid, r"static\s+void\s+hid_send_keyboard_report\s*\(")
        self.assertIn("if (!tud_hid_n_ready(USB_ITF_KEYBOARD))", body)
        self.assertRegex(
            body,
            r"if\s*\(tud_hid_n_report\(USB_ITF_KEYBOARD,\s*0,.*?\)\)\s*\{\s*"
            r"prev_kb_report\s*=\s*\*out;",
        )

    def test_layout_retries_reports_each_main_loop_pass(self) -> None:
        body = function_body(self.layout, r"void\s+layout_task\s*\(")
        self.assertIn("hid_send_reports();", body)
        self.assertNotIn("should_send_reports", self.layout)

    def test_libhmk_loop_services_watchdog(self) -> None:
        body = function_body(self.analog, r"void\s+analog_task\s*\(")
        self.assertIn("he36_iwdg_feed();", body)
        self.assertIn("he36_iwdg_start(8000u)", self.board)


if __name__ == "__main__":
    unittest.main()
