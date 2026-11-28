#!/usr/bin/env python3
"""Quarantined legacy Phase 7 probe reader.

The legacy probe has been removed and must not be flashed or run. Its result
block lacks a fresh run identity and its old verdict cannot establish cold
retention. This entry point intentionally performs no OpenOCD invocation or
memory read. See docs/VALIDATION_REPORT.md for the replacement plan and gates.
"""

import argparse
import sys


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.parse_args()
    print("BLOCKED: legacy Phase 7 probe captures are not accepted as evidence.",
          file=sys.stderr)
    print("No device read was attempted; see docs/VALIDATION_REPORT.md.",
          file=sys.stderr)
    return 3


if __name__ == "__main__":
    raise SystemExit(main())
