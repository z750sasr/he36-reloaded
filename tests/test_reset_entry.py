"""Reset-alias regression tests; no probe or hardware access."""
import pathlib
import struct
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "tools"))
from validate_elf import reset_target


def execute_entry(code, pc):
    """Independent RV32 execution of the tiny entry sequence, until its jump."""
    regs = [0] * 32
    for word in struct.unpack("<" + "I" * (len(code) // 4), code):
        op, rd, rs = word & 127, (word >> 7) & 31, (word >> 15) & 31
        imm = word >> 20
        imm -= 4096 if imm & 2048 else 0
        if op == 0x37:
            regs[rd] = word & 0xFFFFF000
        elif op == 0x13 and ((word >> 12) & 7) == 0:
            regs[rd] = (regs[rs] + imm) & 0xFFFFFFFF
        elif op == 0x67:
            return (regs[rs] + imm) & 0xFFFFFFFE
        elif op == 0x6F:
            delta = (((word >> 31) << 20) | (((word >> 12) & 255) << 12)
                     | (((word >> 20) & 1) << 11) | (((word >> 21) & 1023) << 1))
            delta -= 1 << 21 if delta & (1 << 20) else 0
            return (pc + delta) & 0xFFFFFFFF
        else:
            raise AssertionError("unsupported entry instruction")
        regs[0] = 0
        pc += 4
    raise AssertionError("entry never jumped")


class ResetEntryTests(unittest.TestCase):
    def test_previous_image_only_worked_at_canonical_pc(self):
        old = struct.pack("<I", 0x56F0106F)  # handoff's actual reset word
        self.assertEqual(execute_entry(old, 0), 0x1D6E)
        self.assertEqual(execute_entry(old, 0x08000000), 0x08001D6E)
        self.assertIsNone(reset_target(old, 0))

    def test_absolute_entry_including_signed_low_immediate(self):
        for target in (0x08000100, 0x08001D6E, 0x0801DFFE):
            high = (target + 0x800) & 0xFFFFF000
            low = target & 0xFFF
            code = struct.pack("<III", high | 0x2B7, (low << 20) | 0x28293, 0x28067)
            for pc in (0, 0x08000000):
                self.assertEqual(execute_entry(code, pc), target)
                self.assertEqual(reset_target(code, pc), target)

    def test_reject_pc_relative_or_truncated_entry(self):
        self.assertIsNone(reset_target(b"", 0))
        self.assertIsNone(reset_target(struct.pack("<III", 0x297, 0x28293, 0x28067), 0))


if __name__ == "__main__":
    unittest.main()
