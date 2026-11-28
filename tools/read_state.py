#!/usr/bin/env python3
"""Retired historical debugger reader. No device operation is performed."""

import sys


def main() -> int:
    print(
        "BLOCKED: tools/read_state.py is retired and performs no device reads. "
        "Historical parser checks are not a live-reader workflow. See "
        "docs/RECOVERY.md for current restrictions.",
        file=sys.stderr,
    )
    return 3


if __name__ == "__main__":
    raise SystemExit(main())
