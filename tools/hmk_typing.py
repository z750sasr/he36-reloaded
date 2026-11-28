"""Read the input reports this keyboard sends, so a typing test has evidence."""

from __future__ import annotations

import argparse
import ctypes
import sys
import time
from ctypes import wintypes as w

sys.path.insert(0, __file__.rsplit('\\', 1)[0])
import keycheck

kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)

# Without these declarations ctypes truncates the handle to 32 bits and every
# read fails with error 6 (invalid handle) - which is exactly what the first run
# of this tool did.
kernel32.CreateFileW.restype = w.HANDLE
kernel32.CreateFileW.argtypes = [w.LPCWSTR, w.DWORD, w.DWORD, ctypes.c_void_p,
                                  w.DWORD, w.DWORD, w.HANDLE]
kernel32.ReadFile.restype = w.BOOL
kernel32.ReadFile.argtypes = [w.HANDLE, ctypes.c_void_p, w.DWORD,
                              ctypes.POINTER(w.DWORD), ctypes.c_void_p]
kernel32.CreateEventW.restype = w.HANDLE
kernel32.CreateEventW.argtypes = [ctypes.c_void_p, w.BOOL, w.BOOL, w.LPCWSTR]
kernel32.WaitForSingleObject.restype = w.DWORD
kernel32.WaitForSingleObject.argtypes = [w.HANDLE, w.DWORD]
kernel32.ResetEvent.argtypes = [w.HANDLE]
kernel32.GetOverlappedResult.restype = w.BOOL
kernel32.GetOverlappedResult.argtypes = [w.HANDLE, ctypes.c_void_p,
                                         ctypes.POINTER(w.DWORD), w.BOOL]
kernel32.CloseHandle.argtypes = [w.HANDLE]
kernel32.CancelIo.argtypes = [w.HANDLE]

GENERIC_READ = 0x80000000
OPEN_EXISTING = 3
FILE_FLAG_OVERLAPPED = 0x40000000
WAIT_OBJECT_0 = 0
ERROR_IO_PENDING = 997


class OVERLAPPED(ctypes.Structure):
    _fields_ = [("Internal", ctypes.c_size_t), ("InternalHigh", ctypes.c_size_t),
                ("Offset", w.DWORD), ("OffsetHigh", w.DWORD), ("hEvent", w.HANDLE)]


def open_path(path: str):
    return kernel32.CreateFileW(path, GENERIC_READ, 1 | 2, None, OPEN_EXISTING,
                                FILE_FLAG_OVERLAPPED, None)


def watch(path: str, seconds: float) -> int:
    handle = open_path(path)
    if handle in (None, 0, -1):
        print("cannot open %s, error %u" % (path.split("#")[-1],
                                       ctypes.get_last_error()))
        return 0
    event = kernel32.CreateEventW(None, True, False, None)
    buf = (ctypes.c_ubyte * 64)()
    reports = 0
    deadline = time.time() + seconds
    try:
        while time.time() < deadline:
            ov = OVERLAPPED()
            ov.hEvent = event
            kernel32.ResetEvent(event)
            got = w.DWORD(0)
            ok = kernel32.ReadFile(handle, buf, 64, ctypes.byref(got),
                                   ctypes.byref(ov))
            if not ok:
                err = ctypes.get_last_error()
                if err != ERROR_IO_PENDING:
                    print("read failed, error %u" % err)
                    return reports
                wait = kernel32.WaitForSingleObject(event, 1000)
                if wait != WAIT_OBJECT_0:
                    kernel32.CancelIo(handle)
                    continue
                if not kernel32.GetOverlappedResult(handle, ctypes.byref(ov),
                                                   ctypes.byref(got), False):
                    continue
            length = got.value
            if length:
                reports += 1
                fields = ", ".join("%02x" % b for b in buf[:length])
                print("report %u of %u bytes: %s" % (reports, length, fields))
    finally:
        kernel32.CloseHandle(event)
        kernel32.CloseHandle(handle)
    return reports


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--seconds", type=float, default=40.0)
    args = ap.parse_args()

    paths = keycheck.describe_device_paths()
    print("%u HID interfaces for 1209:0001" % len(paths))
    for p in paths:
        print("  " + p)
    if not paths:
        print("no device - is the keyboard plugged in?")
        return 2

    # The keyboard collection is the one that hands out input reports; the
    # vendor and raw interfaces answer feature requests instead.
    keyboard = [p for p in paths if "&mi_00" in p.lower()]
    target = (keyboard or paths)[0]
    print("reading input reports from %s for %.0f s" %
          (target.split('#')[-1], args.seconds))
    print("type a few keys now")
    count = watch(target, args.seconds)
    print("%u reports seen" % count)
    return 0 if count else 1


if __name__ == "__main__":
    raise SystemExit(main())