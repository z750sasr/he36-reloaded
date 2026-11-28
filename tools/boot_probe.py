#!/usr/bin/env python3
"""Retired historical debugger probe. No device operation is performed."""

import sys


def main() -> int:
    print(
        "BLOCKED: tools/boot_probe.py is retired and performs no debugger or "
        "device reads. See docs/RECOVERY.md for current restrictions.",
        file=sys.stderr,
    )
    return 3


if __name__ == "__main__":
    raise SystemExit(main())
