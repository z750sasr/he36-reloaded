"""Host tests for HID descriptor checks in the linked firmware validator."""
from __future__ import annotations

import importlib.util
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location(
    "he36_validate_elf", ROOT / "tools" / "validate_elf.py")
assert SPEC is not None and SPEC.loader is not None
validator = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(validator)

# Minimal, well-formed descriptor fixtures matching libhmk's public report
# contract: 28-byte keyboard input + 1-byte LED output, 64-bit generic input,
# and 64-byte raw HID input/output. The validator inspects linked descriptors;
# these fixtures keep parser and failure-path tests independent of a cross-build.
KEYBOARD_DESC = bytes((
    0x05, 0x07,             # Usage Page (Keyboard)
    0x75, 0x08, 0x95, 0x1C, 0x81, 0x02,  # 28-byte input
    0x95, 0x01, 0x91, 0x02,             # 1-byte LED output
))
GENERIC_DESC = bytes((
    0x85, 0x01, 0x75, 0x08, 0x95, 0x01, 0x81, 0x02,
    0x85, 0x02, 0x75, 0x08, 0x95, 0x02, 0x81, 0x02,
    0x85, 0x03, 0x75, 0x08, 0x95, 0x05, 0x81, 0x02,
))
RAW_DESC = bytes((
    0x06, 0xAB, 0xFF,       # Usage Page (libhmk raw HID)
    0x75, 0x08, 0x95, 0x40, 0x81, 0x02,  # 64-byte input
    0x95, 0x40, 0x91, 0x02,             # 64-byte output
))


class FakeElf:
    def __init__(self, descriptors: dict[str, bytes]) -> None:
        self.symbols: dict[str, int] = {}
        self.symbol_sizes: dict[str, int] = {}
        self.image = bytearray()
        for name, descriptor in descriptors.items():
            while len(self.image) % 4:
                self.image.append(0)
            offset = len(self.image)
            self.symbols[name] = validator.FLASH_START + offset
            self.symbol_sizes[name] = len(descriptor)
            self.image.extend(descriptor)


def check_fake(descriptors: dict[str, bytes]) -> list[dict[str, object]]:
    elf = FakeElf(descriptors)
    checks = validator.Checker()
    validator.check_libhmk_report_descriptors(checks, elf, bytes(elf.image))
    return checks.results


class FlashprobeInertTests(unittest.TestCase):
    def test_inert_probe_has_no_flash_or_store_writer_symbols(self) -> None:
        elf = FakeElf({})
        elf.symbols = {"main": 0x08000000, "he36_flash_read": 0x08001000}
        checks = validator.Checker()
        validator.check_flashprobe_inert(checks, elf)
        self.assertTrue(all(check["ok"] for check in checks.results))

    def test_probe_writer_symbol_is_rejected(self) -> None:
        elf = FakeElf({})
        elf.symbols = {"he36_store_save": 0x08001000}
        checks = validator.Checker()
        validator.check_flashprobe_inert(checks, elf)
        self.assertFalse(checks.results[0]["ok"])
        self.assertIn("he36_store_save", checks.results[0]["detail"])


class RgbLayoutTests(unittest.TestCase):
    def make_elf(self):
        elf = FakeElf({})
        elf.symbols = {"he36_led_poll": 0x08003000, "he36_led_encode_pixel": 0x08004000,
                       "s_key_dma": 0x20001000, "s_bar_dma": 0x20001400}
        elf.symbol_sizes = {"he36_led_poll": 300, "he36_led_encode_pixel": 100,
                            "s_key_dma": 480, "s_bar_dma": 122}
        return elf

    def test_valid_rgb_layout(self):
        checks = validator.Checker()
        validator.check_rgb_layout(checks, self.make_elf())
        self.assertTrue(all(x["ok"] for x in checks.results))

    def test_rgb_rejects_flash_dma_and_slow_hot_code(self):
        elf = self.make_elf()
        elf.symbols["s_key_dma"] = 0x08001000
        elf.symbols["he36_led_encode_pixel"] = 0x08020000
        checks = validator.Checker()
        validator.check_rgb_layout(checks, elf)
        self.assertFalse(all(x["ok"] for x in checks.results))

    def test_non_rgb_image_needs_no_buffers(self):
        checks = validator.Checker()
        validator.check_rgb_layout(checks, FakeElf({}))
        self.assertEqual(checks.results, [])


class HidDescriptorTests(unittest.TestCase):
    def test_parser_rejects_truncated_item(self) -> None:
        with self.assertRaises(ValueError):
            validator.hid_report_layout(bytes((0x06, 0x00)))

    def test_parser_rejects_long_item(self) -> None:
        with self.assertRaises(ValueError):
            validator.hid_report_layout(bytes((0xFE, 0x00, 0x00)))

    def test_libhmk_descriptor_contract_passes(self) -> None:
        checks = check_fake({
            "desc_keyboard_report": KEYBOARD_DESC,
            "desc_hid_report": GENERIC_DESC,
            "desc_raw_hid_report": RAW_DESC,
        })
        failures = [check for check in checks if not check["ok"]]
        self.assertEqual(failures, [])
        names = {check["check"] for check in checks}
        self.assertIn("usb.libhmk.keyboard_input", names)
        self.assertIn("usb.libhmk.generic_report_ids", names)
        self.assertIn("usb.libhmk.generic_report_layout", names)
        self.assertIn("usb.libhmk.raw_output", names)

    def test_wrong_keyboard_report_size_fails(self) -> None:
        short_keyboard = bytes((
            0x05, 0x07, 0x75, 0x08, 0x95, 0x06, 0x81, 0x02,
            0x95, 0x01, 0x91, 0x02,
        ))
        checks = check_fake({
            "desc_keyboard_report": short_keyboard,
            "desc_hid_report": GENERIC_DESC,
            "desc_raw_hid_report": RAW_DESC,
        })
        keyboard_check = next(c for c in checks
                              if c["check"] == "usb.libhmk.keyboard_input")
        self.assertFalse(keyboard_check["ok"])

    def test_wrong_generic_report_id_fails(self) -> None:
        wrong_id = bytearray(GENERIC_DESC)
        wrong_id[1] = 9
        checks = check_fake({
            "desc_keyboard_report": KEYBOARD_DESC,
            "desc_hid_report": bytes(wrong_id),
            "desc_raw_hid_report": RAW_DESC,
        })
        layout_check = next(c for c in checks
                            if c["check"] == "usb.libhmk.generic_report_layout")
        self.assertFalse(layout_check["ok"])

    def test_wrong_raw_usage_page_fails(self) -> None:
        wrong_page = bytearray(RAW_DESC)
        wrong_page[2] = 0xFE
        checks = check_fake({
            "desc_keyboard_report": KEYBOARD_DESC,
            "desc_hid_report": GENERIC_DESC,
            "desc_raw_hid_report": bytes(wrong_page),
        })
        usage_check = next(c for c in checks
                           if c["check"] == "usb.libhmk.raw_usage_page")
        self.assertFalse(usage_check["ok"])

    def test_missing_descriptor_fails_closed(self) -> None:
        checks = check_fake({
            "desc_keyboard_report": KEYBOARD_DESC,
            "desc_hid_report": GENERIC_DESC,
        })
        raw_check = next(c for c in checks
                         if c["check"] == "usb.desc_raw_hid_report")
        self.assertFalse(raw_check["ok"])

    def test_malformed_descriptor_fails_build_check(self) -> None:
        checks = check_fake({
            "desc_keyboard_report": KEYBOARD_DESC,
            "desc_hid_report": GENERIC_DESC,
            "desc_raw_hid_report": bytes((0xFE, 0x00, 0x00)),
        })
        raw_parse = next(c for c in checks
                         if c["check"] == "usb.libhmk.raw.parse")
        self.assertFalse(raw_parse["ok"])


if __name__ == "__main__":
    unittest.main()
