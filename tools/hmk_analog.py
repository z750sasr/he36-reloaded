#!/usr/bin/env python3
"""Read libhmk analog values over the raw-HID interface (no debugger).

Examples::

    python tools/hmk_analog.py snapshot
    python tools/hmk_analog.py snapshot --json
    python tools/hmk_analog.py watch --key 12 --seconds 30
    python tools/hmk_analog.py measure --key 12

Key indices are zero-based, in the same bank/slot order as the firmware. The
measure command samples a rest phase and a held-press phase, reporting filtered
ADC movement and normalized distance (0..255; the current default actuation
point is 89). This is a measurement aid, not an automatic calibration tool.
It sends only COMMAND_ANALOG_INFO reads and never writes settings.
"""
from __future__ import annotations

import argparse
import json
import statistics
import struct
import sys
import time
from dataclasses import asdict, dataclass
from typing import Iterable

VID = 0x1209
PID = 0x0001
RAW_INTERFACE = "&mi_02"
RAW_REPORT_LEN = 64
COMMAND_ANALOG_INFO = 5
KEY_COUNT = 36
KEYS_PER_BANK = 12
ANALOGS_PER_REPLY = 21
ACTUATION_POINT = 89


def analog_request(offset: int) -> bytes:
    """Build the documented 64-byte, read-only libhmk analog request."""
    if not 0 <= offset < KEY_COUNT:
        raise ValueError("analog offset must be in 0..35")
    packet = bytearray(RAW_REPORT_LEN)
    packet[0] = COMMAND_ANALOG_INFO
    packet[1] = offset
    return bytes(packet)


@dataclass(frozen=True)
class AnalogSample:
    key: int
    bank: int
    slot: int
    adc: int
    distance: int


def decode_analog_reply(reply: bytes, offset: int) -> list[AnalogSample]:
    """Decode one 64-byte command response (without the Windows report ID)."""
    if len(reply) < RAW_REPORT_LEN:
        raise ValueError("short analog response: %d bytes" % len(reply))
    if reply[0] != COMMAND_ANALOG_INFO:
        raise ValueError("firmware echoed command %d, expected %d" %
                         (reply[0], COMMAND_ANALOG_INFO))
    if not 0 <= offset < KEY_COUNT:
        raise ValueError("analog offset must be in 0..35")
    count = min(ANALOGS_PER_REPLY, KEY_COUNT - offset)
    result = []
    for local in range(count):
        adc, distance = struct.unpack_from("<HB", reply, 1 + local * 3)
        key = offset + local
        result.append(AnalogSample(key, key // KEYS_PER_BANK,
                                   key % KEYS_PER_BANK, adc, distance))
    return result


def summarize(rest: Iterable[AnalogSample], pressed: Iterable[AnalogSample]) -> dict:
    """Summarize one-key captures without claiming actuation was triggered."""
    rest, pressed = list(rest), list(pressed)
    if not rest or not pressed:
        raise ValueError("both rest and press captures need at least one sample")
    if any(s.key != rest[0].key for s in rest + pressed):
        raise ValueError("capture samples must be from one key")
    baseline = statistics.median(s.adc for s in rest)
    press_median = statistics.median(s.adc for s in pressed)
    peak_distance = max(s.distance for s in pressed)
    return {
        "key": rest[0].key,
        "bank": rest[0].bank,
        "slot": rest[0].slot,
        "rest_adc_median": baseline,
        "press_adc_median": press_median,
        "adc_movement": press_median - baseline,
        "press_adc_min": min(s.adc for s in pressed),
        "press_adc_max": max(s.adc for s in pressed),
        "rest_distance_median": statistics.median(s.distance for s in rest),
        "press_distance_max": peak_distance,
        "default_actuation_point": ACTUATION_POINT,
        "distance_reached_default_point": peak_distance >= ACTUATION_POINT,
        "rest_samples": len(rest),
        "press_samples": len(pressed),
    }


def summarize_cycles(rest: Iterable[AnalogSample],
                     cycles: Iterable[Iterable[AnalogSample]]) -> dict:
    """Report per-press movement and the observed spread across repeats."""
    rest = list(rest)
    cycles = [list(cycle) for cycle in cycles]
    if not cycles or any(not cycle for cycle in cycles):
        raise ValueError("at least one non-empty press cycle is required")
    results = [summarize(rest, cycle) for cycle in cycles]
    movements = [result["adc_movement"] for result in results]
    distances = [result["press_distance_max"] for result in results]
    return {
        "key": results[0]["key"],
        "repetitions": len(results),
        "rest_adc_median": results[0]["rest_adc_median"],
        "adc_movement_median": statistics.median(movements),
        "adc_movement_min": min(movements),
        "adc_movement_max": max(movements),
        "adc_movement_spread": max(movements) - min(movements),
        "press_distance_max": max(distances),
        "all_reached_default_actuation_point": all(
            result["distance_reached_default_point"] for result in results),
        "default_actuation_point": ACTUATION_POINT,
        "cycles": results,
    }


class WindowsRawHid:
    """Minimal overlapped I/O for the libhmk raw-HID interrupt endpoints."""

    def __init__(self, path: str, timeout_ms: int = 1500):
        import ctypes
        from ctypes import wintypes as w

        self.ctypes = ctypes
        self.w = w
        self.timeout_ms = timeout_ms

        class OVERLAPPED(ctypes.Structure):
            _fields_ = [("Internal", ctypes.c_size_t),
                        ("InternalHigh", ctypes.c_size_t),
                        ("Offset", w.DWORD), ("OffsetHigh", w.DWORD),
                        ("hEvent", w.HANDLE)]
        self.OVERLAPPED = OVERLAPPED

        self.kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        k = self.kernel32
        k.CreateFileW.argtypes = [w.LPCWSTR, w.DWORD, w.DWORD, ctypes.c_void_p,
                                  w.DWORD, w.DWORD, w.HANDLE]
        k.CreateFileW.restype = w.HANDLE
        k.CreateEventW.argtypes = [ctypes.c_void_p, w.BOOL, w.BOOL, w.LPCWSTR]
        k.CreateEventW.restype = w.HANDLE
        k.WriteFile.argtypes = [w.HANDLE, ctypes.c_void_p, w.DWORD,
                                ctypes.POINTER(w.DWORD), ctypes.c_void_p]
        k.WriteFile.restype = w.BOOL
        k.ReadFile.argtypes = [w.HANDLE, ctypes.c_void_p, w.DWORD,
                               ctypes.POINTER(w.DWORD), ctypes.c_void_p]
        k.ReadFile.restype = w.BOOL
        k.WaitForSingleObject.argtypes = [w.HANDLE, w.DWORD]
        k.WaitForSingleObject.restype = w.DWORD
        k.GetOverlappedResult.argtypes = [w.HANDLE, ctypes.c_void_p,
                                          ctypes.POINTER(w.DWORD), w.BOOL]
        k.GetOverlappedResult.restype = w.BOOL
        k.CancelIoEx.argtypes = [w.HANDLE, ctypes.c_void_p]
        k.CancelIoEx.restype = w.BOOL
        k.CloseHandle.argtypes = [w.HANDLE]

        self.handle = k.CreateFileW(path, 0xC0000000, 0x03, None, 3,
                                    0x40000000, None)  # read/write, overlapped
        if self.handle in (None, 0, ctypes.c_void_p(-1).value):
            raise OSError(ctypes.get_last_error(), "cannot open " + path)
        self.path = path

    def close(self) -> None:
        if self.handle:
            self.kernel32.CloseHandle(self.handle)
            self.handle = None

    def _transfer(self, writing: bool, data: bytes | None = None) -> bytes | int:
        ctypes, w, k = self.ctypes, self.w, self.kernel32
        length = RAW_REPORT_LEN + 1  # Windows HID buffers include report ID 0.
        if writing:
            buf = (ctypes.c_ubyte * length)()
            buf[1:] = data
            operation = k.WriteFile
        else:
            buf = (ctypes.c_ubyte * length)()
            operation = k.ReadFile

        event = k.CreateEventW(None, True, False, None)
        if not event:
            raise OSError(ctypes.get_last_error(), "CreateEventW failed")
        ov = self.OVERLAPPED()
        ov.hEvent = event
        transferred = w.DWORD(0)
        try:
            ok = operation(self.handle, buf, length,
                           ctypes.byref(transferred), ctypes.byref(ov))
            if not ok:
                error = ctypes.get_last_error()
                if error != 997:  # ERROR_IO_PENDING
                    raise OSError(error, "HID %s failed" %
                                  ("write" if writing else "read"))
                result = k.WaitForSingleObject(event, self.timeout_ms)
                if result != 0:
                    k.CancelIoEx(self.handle, ctypes.byref(ov))
                    # Do not free OVERLAPPED/event memory until cancellation is
                    # complete; Windows may still write through that pointer.
                    k.GetOverlappedResult(self.handle, ctypes.byref(ov),
                                          ctypes.byref(transferred), True)
                    raise TimeoutError("HID %s timed out after %d ms" %
                                       ("write" if writing else "read",
                                        self.timeout_ms))
                if not k.GetOverlappedResult(self.handle, ctypes.byref(ov),
                                             ctypes.byref(transferred), False):
                    raise OSError(ctypes.get_last_error(),
                                  "HID transfer completion failed")
            if transferred.value != length:
                raise OSError("short HID transfer: %d of %d bytes" %
                              (transferred.value, length))
            return transferred.value if writing else bytes(buf[1:])
        finally:
            k.CloseHandle(event)

    def _begin_read(self):
        """Queue the interrupt-IN read before the command's OUT report."""
        ctypes, w, k = self.ctypes, self.w, self.kernel32
        length = RAW_REPORT_LEN + 1
        buf = (ctypes.c_ubyte * length)()
        event = k.CreateEventW(None, True, False, None)
        if not event:
            raise OSError(ctypes.get_last_error(), "CreateEventW failed")
        ov = self.OVERLAPPED()
        ov.hEvent = event
        transferred = w.DWORD(0)
        ok = k.ReadFile(self.handle, buf, length,
                        ctypes.byref(transferred), ctypes.byref(ov))
        pending = False
        if not ok:
            error = ctypes.get_last_error()
            if error != 997:  # ERROR_IO_PENDING is the normal overlapped case.
                k.CloseHandle(event)
                raise OSError(error, "HID read failed")
            pending = True
        return buf, event, ov, transferred, pending

    def _finish_read(self, read_state) -> bytes:
        buf, event, ov, transferred, pending = read_state
        k = self.kernel32
        try:
            if pending:
                result = k.WaitForSingleObject(event, self.timeout_ms)
                if result != 0:
                    k.CancelIoEx(self.handle, self.ctypes.byref(ov))
                    k.GetOverlappedResult(self.handle, self.ctypes.byref(ov),
                                          self.ctypes.byref(transferred), True)
                    raise TimeoutError("HID read timed out after %d ms" %
                                       self.timeout_ms)
                if not k.GetOverlappedResult(self.handle, self.ctypes.byref(ov),
                                             self.ctypes.byref(transferred), False):
                    raise OSError(self.ctypes.get_last_error(),
                                  "HID read completion failed")
            if transferred.value != RAW_REPORT_LEN + 1:
                raise OSError("short HID read: %d of %d bytes" %
                              (transferred.value, RAW_REPORT_LEN + 1))
            return bytes(buf[1:])
        finally:
            k.CloseHandle(event)

    def _cancel_read(self, read_state) -> None:
        _, event, ov, transferred, pending = read_state
        k = self.kernel32
        try:
            if pending:
                k.CancelIoEx(self.handle, self.ctypes.byref(ov))
                k.GetOverlappedResult(self.handle, self.ctypes.byref(ov),
                                      self.ctypes.byref(transferred), True)
        except OSError:
            pass
        finally:
            k.CloseHandle(event)

    def ask_analog(self, offset: int) -> list[AnalogSample]:
        request = analog_request(offset)
        read_state = self._begin_read()
        try:
            self._transfer(True, request)
        except BaseException:
            self._cancel_read(read_state)
            raise
        reply = self._finish_read(read_state)
        return decode_analog_reply(reply, offset)


def open_keyboard():
    if sys.platform != "win32":
        raise RuntimeError("the live raw-HID reader currently requires Windows")
    import keycheck  # Uses the project's tested HID interface enumerator.

    paths = keycheck.describe_device_paths()
    if not paths:
        raise RuntimeError("no HID keyboard 1209:0001 is enumerated by Windows")
    # The libhmk interface order is defined in usb_descriptors.h: keyboard
    # interface 0, generic HID 1, raw-HID diagnostics 2. Never probe other
    # interfaces with an output report: the keyboard interface has LED output.
    candidates = [p for p in paths if RAW_INTERFACE in p.lower()]
    if not candidates:
        raise RuntimeError("the enumerated device has no raw-HID interface "
                           "(expected MI_02; this may be the custom HE36 image)")
    failures = []
    for path in candidates:
        dev = None
        try:
            dev = WindowsRawHid(path)
            dev.ask_analog(0)  # identify the libhmk raw-HID endpoint safely
            return dev
        except (OSError, RuntimeError, TimeoutError, ValueError) as exc:
            failures.append("%s: %s" % (path.split("#")[-1], exc))
            if dev:
                dev.close()
    raise RuntimeError("no libhmk raw-HID interface answered COMMAND_ANALOG_INFO:\n  "
                       + "\n  ".join(failures))


def read_all(dev: WindowsRawHid) -> list[AnalogSample]:
    return dev.ask_analog(0) + dev.ask_analog(21)


def capture_key(dev: WindowsRawHid, key: int, duration: float,
                interval: float) -> list[AnalogSample]:
    samples = []
    deadline = time.monotonic() + duration
    offset = 0 if key < ANALOGS_PER_REPLY else ANALOGS_PER_REPLY
    while time.monotonic() < deadline:
        started = time.monotonic()
        samples.append(dev.ask_analog(offset)[key - offset])
        time.sleep(max(0.0, interval - (time.monotonic() - started)))
    return samples


def print_snapshot(samples: list[AnalogSample], as_json: bool) -> None:
    if as_json:
        print(json.dumps([asdict(s) for s in samples], indent=2))
        return
    print("key bank slot   filtered_adc  distance")
    for s in samples:
        print("%3d %4d %4d %13d %9d" %
              (s.key, s.bank, s.slot, s.adc, s.distance))


def command_snapshot(dev, args) -> int:
    print_snapshot(read_all(dev), args.json)
    return 0


def command_watch(dev, args) -> int:
    print("watching key %d (bank %d, slot %d); Ctrl+C to stop" %
          (args.key, args.key // KEYS_PER_BANK, args.key % KEYS_PER_BANK),
          flush=True)
    deadline = time.monotonic() + args.seconds if args.seconds else None
    try:
        while deadline is None or time.monotonic() < deadline:
            sample = dev.ask_analog(0 if args.key < ANALOGS_PER_REPLY
                                    else ANALOGS_PER_REPLY)[
                                        args.key % ANALOGS_PER_REPLY]
            print("%s key=%02d adc=%4d distance=%3d" %
                  (time.strftime("%H:%M:%S"), sample.key,
                   sample.adc, sample.distance), flush=True)
            time.sleep(args.interval)
    except KeyboardInterrupt:
        print("stopped")
    return 0


def command_measure(dev, args) -> int:
    key = args.key
    label = ("key %d (bank %d, slot %d)" %
             (key, key // KEYS_PER_BANK, key % KEYS_PER_BANK))
    print("Measurement for %s. The tool sends read-only analog requests." % label)
    try:
        input("Leave the key untouched, then press Enter to capture rest samples... ")
        rest = capture_key(dev, key, args.phase_seconds, args.interval)
        print("Captured %d rest samples." % len(rest))
        cycles = []
        for cycle in range(args.repetitions):
            input("Fully press and hold the key, then press Enter for press %d/%d... " %
                  (cycle + 1, args.repetitions))
            cycles.append(capture_key(dev, key, args.phase_seconds, args.interval))
            print("Captured %d samples; release the key." % len(cycles[-1]))
    except EOFError:
        print("No interactive input is available; no measurement was captured.",
              file=sys.stderr)
        return 2
    result = summarize_cycles(rest, cycles)
    if args.json:
        print(json.dumps(result, indent=2))
    else:
        print(json.dumps(result, indent=2))
        print("Note: this measures ADC/distance only; it does not prove the host "
              "registered an actuation. Compare movement spread across presses, "
              "the default distance point, and host input separately.")
    return 0


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    snapshot = sub.add_parser("snapshot", help="read all 36 keys once")
    snapshot.add_argument("--json", action="store_true")
    watch = sub.add_parser("watch", help="continuously read one key")
    watch.add_argument("--key", type=int, required=True, choices=range(KEY_COUNT))
    watch.add_argument("--interval", type=float, default=0.1)
    watch.add_argument("--seconds", type=float, default=30.0,
                       help="0 runs until Ctrl+C")
    measure = sub.add_parser("measure", help="compare rest and held-press samples")
    measure.add_argument("--key", type=int, required=True, choices=range(KEY_COUNT))
    measure.add_argument("--interval", type=float, default=0.05)
    measure.add_argument("--phase-seconds", type=float, default=2.0)
    measure.add_argument("--repetitions", type=int, default=3,
                         help="separate press captures for repeatability (default 3)")
    measure.add_argument("--json", action="store_true",
                         help="emit machine-readable measurement results")
    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    if ((hasattr(args, "interval") and args.interval <= 0) or
            (hasattr(args, "seconds") and args.seconds < 0) or
            (hasattr(args, "phase_seconds") and args.phase_seconds <= 0) or
            (hasattr(args, "repetitions") and args.repetitions < 1)):
        parser.error("interval/durations must be positive and repetitions at least one")
    try:
        dev = open_keyboard()
    except (OSError, RuntimeError) as exc:
        print("cannot connect to libhmk: %s" % exc, file=sys.stderr)
        return 2
    try:
        return {"snapshot": command_snapshot,
                "watch": command_watch,
                "measure": command_measure}[args.command](dev, args)
    except (OSError, RuntimeError, TimeoutError, ValueError) as exc:
        print("analog read failed: %s" % exc, file=sys.stderr)
        return 1
    finally:
        dev.close()


if __name__ == "__main__":
    raise SystemExit(main())
