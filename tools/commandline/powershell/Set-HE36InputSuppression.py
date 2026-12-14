#!/usr/bin/env python3
"""Set the HE36 runtime input-suppression flag over its vendor Raw HID interface.

This changes only the volatile suppression flag. It does not save settings or
write flash. The keyboard must be connected to the computer over USB data.
"""
from __future__ import annotations

import sys
import time
from typing import Any

VID = 0x1209
PID = 0x0001
USAGE_PAGE = 0xFFAB
USAGE = 0x00AB
REPORT_BYTES = 64
COMMAND_INPUT_SUPPRESSION = 0x9C
COMMAND_TIMEOUT_SECONDS = 4.0


def make_enable_report() -> bytes:
    """Build command 0x9C, operation=write, enabled=1, zero-padded to 64 bytes."""
    return bytes((COMMAND_INPUT_SUPPRESSION, 1, 1)).ljust(REPORT_BYTES, b"\0")


def matching_devices(devices: list[dict[str, Any]]) -> list[dict[str, Any]]:
    return [
        item for item in devices
        if item.get("vendor_id") == VID
        and item.get("product_id") == PID
        and item.get("usage_page") == USAGE_PAGE
        and item.get("usage") == USAGE
    ]


def confirmed_enabled(report: list[int] | bytes) -> bool:
    """Validate a hidapi report (including Windows report ID) from firmware."""
    packet = bytes(report)
    if len(packet) == REPORT_BYTES + 1 and packet[0] == 0:
        packet = packet[1:]
    return (
        len(packet) == REPORT_BYTES
        and packet[0] == COMMAND_INPUT_SUPPRESSION
        and packet[1] == 0  # firmware status: OK
        and packet[2] == 1  # suppression enabled
    )


def attempt_once() -> int:
    """Return 0 on confirmed enable, 2 if not connected; raise on real errors."""
    try:
        import hid
    except ImportError as exc:
        raise RuntimeError(
            "Python package 'hidapi' is required (install with: py -m pip install hidapi)."
        ) from exc

    matches = matching_devices(hid.enumerate(VID, PID))
    if not matches:
        return 2
    if len(matches) != 1:
        raise RuntimeError(
            f"Found {len(matches)} matching HE36 vendor interfaces; refusing to guess."
        )

    device = hid.device()
    try:
        device.open_path(matches[0]["path"])
        device.set_nonblocking(0)
        written = device.write(b"\0" + make_enable_report())
        if written <= 0:
            raise RuntimeError("HE36 Raw HID command write failed.")

        deadline = time.monotonic() + COMMAND_TIMEOUT_SECONDS
        while time.monotonic() < deadline:
            response = device.read(REPORT_BYTES + 1, 100)
            if not response:
                continue
            packet = bytes(response)
            if len(packet) == REPORT_BYTES + 1 and packet[0] == 0:
                packet = packet[1:]
            if len(packet) != REPORT_BYTES:
                continue
            if packet[0] != COMMAND_INPUT_SUPPRESSION:
                continue
            if packet[1] != 0:
                raise RuntimeError(
                    f"HE36 rejected input suppression (status {packet[1]})."
                )
            if packet[2] != 1:
                raise RuntimeError("HE36 response did not confirm suppression enabled.")
            return 0
        raise TimeoutError("HE36 did not confirm input suppression within 4 seconds.")
    finally:
        device.close()


def main() -> int:
    try:
        return attempt_once()
    except Exception as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
