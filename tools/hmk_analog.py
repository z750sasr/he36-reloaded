#!/usr/bin/env python3
"""Read libhmk analog values over the raw-HID interface (no debugger).

Examples::

    python tools/hmk_analog.py config
    python tools/hmk_analog.py snapshot
    python tools/hmk_analog.py snapshot --json
    python tools/hmk_analog.py raw-noise --samples 384
    python tools/hmk_analog.py watch --key 12 --seconds 30
    python tools/hmk_analog.py measure --key 12

Key indices are zero-based, in the same bank/slot order as the firmware. The
measure command samples a rest phase and a held-press phase, reporting filtered
ADC movement and normalized distance (0..255; the current default actuation
point is 89). The config command queries saved 0x9E tuning and active 0x9F
scanner configuration. All commands are read-only; this tool never writes settings.
"""
from __future__ import annotations

import argparse
import json
import statistics
import random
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
COMMAND_SCAN_STATS = 0x96
COMMAND_ADC_TUNING = 0x9E
COMMAND_SCAN_DIAGNOSTICS = 0x9F
COMMAND_SCAN_TELEMETRY = 0xA0
COMMAND_USB_STATUS = 0xA8
USB_PERF_PHASES = (
    "matched_physical_edge_to_commit", "commit_to_arm",
    "arm_to_controller_observation", "controller_observation_to_callback",
    "callback_to_next_arm_with_queue", "controller_observation_to_next_arm_with_queue",
)
USB_PERF_CONTROLLER = (
    "tick_hz", "irq_entries", "poll_calls", "irq_passes_with_flags",
    "poll_passes_with_flags", "keyboard_in_observations", "max_poll_gap_ticks",
    "max_local_irq_mask_ticks", "controller_speed_type", "irq_priority",
    "pfic_state_bits", "rcc_ctlr", "rcc_cfgr2", "frame_number",
)
SCAN_TELEMETRY_CONFIG = (
    "backend", "nominal_trigger_hz", "tim4_clock_hz", "tim4_psc",
    "tim4_atrlr", "tim4_ch4cvr", "tim4_ctlr1", "tim4_chctlr2", "tim4_ccer",
    "adc_ctlr1", "adc_ctlr2", "sensor_scan_errors", "adc_driver_errors",
    "tick_clock_hz", "bank_target_overruns",
)
SCAN_TELEMETRY_COUNTERS = (
    "tick", "valid_banks", "acquired_matrices", "published_banks",
    "processed_banks", "processed_matrices", "dma_errors", "sync_errors",
    "unexpected_triggers", "timeouts", "irq_entries", "queue_overflows",
    "dropped_banks", "queue_high_water", "restarts",
)
SCAN_TELEMETRY_EVIDENCE = (
    "first_failure_reason", "first_failure_completed_banks", "first_failure_dma_flags",
    "first_failure_dma_remaining", "first_failure_dma_config", "first_failure_tim4_flags",
    "dma_flags", "dma_remaining", "dma_config", "dma_irq_enabled", "dma_irq_pending",
    "dma_irq_active", "dma_irq_priority", "usbhs_irq_active", "usbhs_irq_priority",
)
SCAN_TELEMETRY_PHASES = (
    "bank_interval", "service_interval", "select_to_arm", "snapshot_validation",
    "copying", "arm_to_observation", "rearm", "bank_switch",
    "foreground_processing", "isr_body", "settings_pause",
)
KEY_COUNT = 36
SCAN_COUNTER_NAMES = (
    "polls", "dma_boundaries", "both_dma_flags", "rejected_unsettled",
    "rejected_snapshot", "accepted_banks", "bank_1_pass", "bank_2_pass",
    "bank_3_pass", "bank_4_plus_pass", "max_poll_gap_ticks", "max_bank_ticks",
)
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


def tuning_request() -> bytes:
    """Build the read-only 0x9E request (operation 0)."""
    packet = bytearray(RAW_REPORT_LEN)
    packet[0] = COMMAND_ADC_TUNING
    packet[1] = 0
    return bytes(packet)


def decode_tuning_reply(reply: bytes) -> dict:
    if len(reply) < RAW_REPORT_LEN:
        raise ValueError("short ADC tuning response: %d bytes" % len(reply))
    if reply[0] != COMMAND_ADC_TUNING or reply[1] != 0:
        raise ValueError("ADC tuning query failed (command=%d status=%d)" %
                         (reply[0], reply[1]))
    if reply[2] != 0:
        raise ValueError("ADC tuning response was not a read operation")
    return {"saved_sample_code": reply[3],
            "saved_settle_us": struct.unpack_from("<H", reply, 4)[0]}


def decode_scan_stats_reply(reply: bytes) -> dict:
    if len(reply) < RAW_REPORT_LEN:
        raise ValueError("short scan stats response: %d bytes" % len(reply))
    if reply[0] != COMMAND_SCAN_STATS:
        raise ValueError("firmware echoed command %d, expected %d" %
                         (reply[0], COMMAND_SCAN_STATS))
    return {
        "reported_full_scan_hz": struct.unpack_from("<I", reply, 1)[0],
        "sensor_scan_errors": struct.unpack_from("<I", reply, 5)[0],
        "saved_fifth_profile_active": bool(reply[9]),
    }


def decode_scan_diagnostics_reply(reply: bytes) -> dict:
    if len(reply) < RAW_REPORT_LEN:
        raise ValueError("short scan diagnostics response: %d bytes" % len(reply))
    if reply[0] != COMMAND_SCAN_DIAGNOSTICS:
        raise ValueError("firmware echoed command %d, expected %d" %
                         (reply[0], COMMAND_SCAN_DIAGNOSTICS))
    if reply[1] != 1:
        raise ValueError("unsupported scan diagnostics version %d" % reply[1])
    active = {
        "active_sample_code": reply[2],
        "active_settle_us": struct.unpack_from("<H", reply, 3)[0],
        "adc_clock_hz": struct.unpack_from("<I", reply, 5)[0],
        "tick_clock_hz": struct.unpack_from("<I", reply, 9)[0],
    }
    values = struct.unpack_from("<12I", reply, 13)
    active["counters"] = dict(zip(SCAN_COUNTER_NAMES, values))
    active["raw_only"] = bool(reply[61])
    active["fast_scan"] = bool(reply[62])
    active["scan_counters_enabled"] = bool(reply[63] & 1)
    active["scan_poll_profiling_available"] = (reply[63] & 3) == 1
    if not active["scan_poll_profiling_available"]:
        active["counters"]["polls"] = None
        active["counters"]["max_poll_gap_ticks"] = None
    return active


def decode_telemetry_reply(reply: bytes, page: int) -> tuple[int, ...]:
    if len(reply) != RAW_REPORT_LEN or reply[:4] != bytes(
            [COMMAND_SCAN_TELEMETRY, 1, page, 0]):
        raise ValueError("unsupported scan telemetry response for page %d" % page)
    return struct.unpack_from("<15I", reply, 4)


def scan_counter_delta(first: int, second: int) -> int:
    return (second - first) & 0xffffffff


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

    def __init__(self, path: str, timeout_ms: int = 1500, *, exclusive: bool = False):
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

        # Simultaneous clients receive each other's input reports. Measurements
        # that require paired requests can opt out of shared access.
        self.handle = k.CreateFileW(path, 0xC0000000, 0 if exclusive else 0x03, None, 3,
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

    def ask_command(self, request: bytes) -> bytes:
        if len(request) != RAW_REPORT_LEN:
            raise ValueError("raw-HID request must be 64 bytes")
        read_state = self._begin_read()
        try:
            self._transfer(True, request)
        except BaseException:
            self._cancel_read(read_state)
            raise
        return self._finish_read(read_state)

    def ask_analog(self, offset: int) -> list[AnalogSample]:
        return decode_analog_reply(self.ask_command(analog_request(offset)), offset)


def open_keyboard(*, exclusive=False):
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
    if exclusive and len(candidates) != 1:
        raise RuntimeError("raw-noise requires a single keyboard")
    failures = []
    for path in candidates:
        dev = None
        try:
            dev = WindowsRawHid(path, exclusive=exclusive)
            dev.ask_analog(0)  # identify the libhmk raw-HID endpoint safely
            return dev
        except (OSError, RuntimeError, TimeoutError, ValueError) as exc:
            failures.append("%s: %s" % (path.split("#")[-1], exc))
            if dev:
                dev.close()
    raise RuntimeError("no libhmk raw-HID interface answered COMMAND_ANALOG_INFO:\n  "
                       + "\n  ".join(failures))


def capture_raw_noise(dev, samples: int) -> list[list[int]]:
    """Read asynchronous raw snapshots, not the filtered analog-info values."""
    if not 2 <= samples <= 4096:
        raise ValueError("expected 2 to 4096 samples per key")
    values = [[] for _ in range(KEY_COUNT)]
    order = list(range(KEY_COUNT))
    rng = random.Random(3607)  # identical order across trials, varying USB phase
    request_id = 700000
    generation = None
    for _ in range(samples):
        rng.shuffle(order)
        for key in order:
            request_id += 1
            request = struct.pack("<BBBIB56x", 0xA5, 1, 2, request_id, key)
            reply = dev.ask_command(request)
            if (len(reply) != RAW_REPORT_LEN or reply[:4] != bytes([0xA5, 1, 2, 0])
                    or reply[4:8] != request[3:7] or reply[12] != key):
                raise ValueError("mismatched calibration key reply")
            if generation is None:
                generation = reply[8:12]
            raw, logical = struct.unpack_from("<HH", reply, 13)
            if raw + logical != 4095 or reply[8:12] != generation:
                raise ValueError("inconsistent raw sample or calibration changed")
            values[key].append(raw)
    return values


def command_raw_noise(dev, args) -> int:
    data = capture_raw_noise(dev, args.samples)
    print(json.dumps([dict(key=i, mean=statistics.mean(v), sd=statistics.pstdev(v),
                           peak_to_peak=max(v) - min(v), raw=v)
                      for i, v in enumerate(data)]))
    return 0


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


def decode_usb_status(reply: bytes, page: int, version: int) -> tuple[int, ...]:
    page_count = {1: 3, 2: 8}[version]
    if len(reply) != RAW_REPORT_LEN or reply[:5] != bytes(
            [COMMAND_USB_STATUS, 0, version, page, page_count]):
        raise ValueError(f"USB status page {page}, version {version} unavailable")
    return struct.unpack_from("<14I", reply, 8)


def usb_timing_delta(first: tuple[int, ...], last: tuple[int, ...], tick_hz: int) -> dict:
    count, total = (scan_counter_delta(first[i], last[i]) for i in range(2))
    return {
        "samples": count,
        "mean_us": (1e6 * total / tick_hz / count) if count else None,
        "max_us_since_boot": last[2] * 1e6 / tick_hz,
        "bins": dict(zip(("<25us", "25..<125us", "125..<250us", ">=250us"),
                         (scan_counter_delta(first[i], last[i]) for i in range(3, 7)))),
    }


def command_usb_perf(dev, args) -> int:
    def usb(page: int, version: int = 1):
        request = bytes([COMMAND_USB_STATUS, 0, page, version]) + bytes(60)
        return decode_usb_status(dev.ask_command(request), page, version)

    def scan(page: int):
        request = bytes([COMMAND_SCAN_TELEMETRY, page]) + bytes(62)
        return decode_telemetry_reply(dev.ask_command(request), page)

    def snapshot():
        timing = {page: usb(page, 2) for page in range(3, 8)} if available else {}
        return usb(1), usb(2), timing, scan(1)

    available = False
    if not args.baseline:
        request = bytes([COMMAND_USB_STATUS, 0, 3, 2]) + bytes(60)
        reply = dev.ask_command(request)
        # Status v1 identifies the firmware's explicit rejection of a v2 page.
        if len(reply) != RAW_REPORT_LEN or reply[:5] != bytes([COMMAND_USB_STATUS, 1, 1, 3, 3]):
            decode_usb_status(reply, 3, 2)
            available = True
    config = usb(0)
    scan_clock = scan(0)[13]
    print("Sampling. Use the keyboard workload for this trial now.", file=sys.stderr)
    io_first, queue_first, timing_first, scan_first = snapshot()
    time.sleep(args.seconds)
    io_last, queue_last, timing_last, scan_last = snapshot()
    seconds = scan_counter_delta(scan_first[0], scan_last[0]) / scan_clock
    if seconds <= 0:
        raise ValueError("scanner timestamp did not advance")
    acquired = scan_counter_delta(scan_first[2], scan_last[2])
    processed = scan_counter_delta(scan_first[5], scan_last[5])
    result = {
        "usb_performance_timing_available": available,
        "scan_window_seconds": seconds,
        "usb_configuration": dict(zip((
            "stack_speed", "requested_interval", "boot_interval", "descriptor_interval",
            "mounted", "suspended", "hid_protocol", "report_bytes", "idle_ms"), config)),
        "keyboard_completed": scan_counter_delta(io_first[3], io_last[3]),
        "keyboard_failed": scan_counter_delta(io_first[4], io_last[4]),
        "keyboard_queue_overflows": scan_counter_delta(queue_first[3], queue_last[3]),
        "keyboard_queue_high_water_since_boot": queue_last[1],
        "acquired_matrix_hz": acquired / seconds,
        "processed_matrix_hz": processed / seconds,
        "scan_counts": {
            SCAN_TELEMETRY_COUNTERS[i]: scan_counter_delta(scan_first[i], scan_last[i])
            for i in (1, 3, 4, 6, 7, 8, 9, 11, 12, 14)
        },
        "scan_queue_high_water_since_boot": scan_last[13],
    }
    if timing_last:
        controller = dict(zip(USB_PERF_CONTROLLER, timing_last[3]))
        for i in range(1, 6):
            controller[USB_PERF_CONTROLLER[i]] = scan_counter_delta(timing_first[3][i],
                                                                    timing_last[3][i])
        tick_hz = controller["tick_hz"]
        if not tick_hz:
            raise ValueError("USB diagnostics returned an invalid tick frequency")
        result["controller"] = controller
        result["physical_press_edges"], result["physical_release_edges"], result["unpaired_completions"] = (
            scan_counter_delta(timing_first[7][i], timing_last[7][i]) for i in range(3)
        )
        result["timing"] = {}
        for i, phase in enumerate(USB_PERF_PHASES):
            page, offset = 4 + i // 2, 7 * (i % 2)
            result["timing"][phase] = usb_timing_delta(
                timing_first[page][offset:offset + 7], timing_last[page][offset:offset + 7], tick_hz)
    print(json.dumps(result, indent=2))
    return 0


def command_snapshot(dev, args) -> int:
    print_snapshot(read_all(dev), args.json)
    return 0


def command_config(dev, args) -> int:
    result = decode_tuning_reply(dev.ask_command(tuning_request()))
    try:
        active = decode_scan_diagnostics_reply(
            dev.ask_command(bytes([COMMAND_SCAN_DIAGNOSTICS]) + bytes(RAW_REPORT_LEN - 1)))
    except (OSError, RuntimeError, TimeoutError, ValueError) as exc:
        result["active_diagnostics_supported"] = False
        result["active_diagnostics_error"] = str(exc)
        try:
            result.update(decode_scan_stats_reply(dev.ask_command(
                bytes([COMMAND_SCAN_STATS]) + bytes(RAW_REPORT_LEN - 1))))
        except (OSError, RuntimeError, TimeoutError, ValueError) as stats_exc:
            result["scan_stats_error"] = str(stats_exc)
    else:
        result.update(active)
        result["active_diagnostics_supported"] = True
    print(json.dumps(result, indent=2))
    return 0


def command_scan_telemetry(dev, args) -> int:
    def ask(command, page=0):
        return dev.ask_command(bytes([command, page]) + bytes(RAW_REPORT_LEN - 2))

    def legacy_sample():
        before = time.monotonic()
        sample = decode_scan_diagnostics_reply(ask(COMMAND_SCAN_DIAGNOSTICS))
        return (before + time.monotonic()) / 2, sample

    def telemetry_page(page):
        return decode_telemetry_reply(ask(COMMAND_SCAN_TELEMETRY, page), page)

    start, first = legacy_sample()
    detail_first = None if args.legacy else telemetry_page(1)
    phases_first = () if args.legacy else telemetry_page(2) + telemetry_page(3) + telemetry_page(4)
    time.sleep(args.seconds)
    end, second = legacy_sample()
    elapsed = end - start
    stats = decode_scan_stats_reply(ask(COMMAND_SCAN_STATS))
    result = {
        "active": second,
        "scan_stats": stats,
        "legacy_window_seconds": elapsed,
        "legacy_rates_per_second": {
            name: (scan_counter_delta(first["counters"][name], second["counters"][name]) / elapsed
                   if first["counters"][name] is not None and second["counters"][name] is not None
                   else None)
            for name in ("polls", "dma_boundaries", "accepted_banks")
        },
    }
    if detail_first is not None:
        detail_second = telemetry_page(1)
        config = dict(zip(SCAN_TELEMETRY_CONFIG, telemetry_page(0)))
        tick_hz = config["tick_clock_hz"]
        if not tick_hz:
            raise ValueError("firmware reported a zero SysTick clock")
        window = scan_counter_delta(detail_first[0], detail_second[0]) / tick_hz
        if not 0 < window <= args.seconds + 5:
            raise ValueError("device timing window is invalid, possibly after a restart")
        counters = dict(zip(SCAN_TELEMETRY_COUNTERS, detail_second))
        rates = {}
        for i, name in enumerate(SCAN_TELEMETRY_COUNTERS[1:], 1):
            if name != "queue_high_water":
                rates[name] = scan_counter_delta(detail_first[i], detail_second[i]) / window
        rates["valid_adc_samples"] = KEYS_PER_BANK * rates["valid_banks"]
        phases = {}
        phase_words = telemetry_page(2) + telemetry_page(3) + telemetry_page(4)
        for i, name in enumerate(SCAN_TELEMETRY_PHASES):
            offset = 3 * i
            count, total_ticks, max_ticks = phase_words[offset:offset + 3]
            observations = scan_counter_delta(phases_first[offset], count)
            interval_ticks = scan_counter_delta(phases_first[offset + 1], total_ticks)
            phases[name] = {
                "window_count": observations,
                "window_total_ticks": interval_ticks,
                "window_mean_ticks": interval_ticks / observations if observations else None,
                "boot_max_ticks": max_ticks if count else None,
            }
        timer_hz = config["tim4_clock_hz"]
        if timer_hz:
            config["programmed_compare_us"] = (
                config["tim4_ch4cvr"] * (config["tim4_psc"] + 1) * 1e6 / timer_hz
            )
        code, adc_hz = second["active_sample_code"], second["adc_clock_hz"]
        if code < 8 and adc_hz:
            rank_cycles = (14, 20, 26, 41, 54, 68, 84, 252)
            config["nominal_adc_sequence_us"] = KEYS_PER_BANK * rank_cycles[code] * 1e6 / adc_hz
        result.update(configuration=config, counter_window_seconds=window,
                      counters=counters, rates_per_second=rates,
                      timings=phases, settings_pauses=phase_words[33],
                      qingke_interrupt_control=phase_words[34],
                      dma1_ch1_irq_enabled=bool(phase_words[35]))
    if args.evidence:
        result["interrupt_evidence"] = dict(zip(SCAN_TELEMETRY_EVIDENCE, telemetry_page(5)))
    print(json.dumps(result, indent=2))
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
    noise = sub.add_parser("raw-noise", help="sample unfiltered ADC values with keys at rest")
    noise.add_argument("--samples", type=int, default=384, help="samples per key (2-4096)")
    snapshot = sub.add_parser("snapshot", help="read all 36 keys once")
    snapshot.add_argument("--json", action="store_true")
    sub.add_parser("config", help="read saved ADC tuning and active scan configuration")
    telemetry = sub.add_parser("scan-telemetry", help="measure scan counters over an interval")
    telemetry.add_argument("--seconds", type=float, default=2.0)
    telemetry_modes = telemetry.add_mutually_exclusive_group()
    telemetry_modes.add_argument("--legacy", action="store_true", help="query the existing 0x9F and 0x96 commands only")
    telemetry_modes.add_argument("--evidence", action="store_true", help="include first-failure and PFIC status from page 5")
    usb_perf = sub.add_parser("usb-perf", help="capture USB report timing and ADC counters")
    usb_perf.add_argument("--seconds", type=float, default=10.0)
    usb_perf.add_argument("--baseline", action="store_true", help="use only existing status and scanner counters")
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
            (hasattr(args, "repetitions") and args.repetitions < 1) or
            (args.command in ("scan-telemetry", "usb-perf") and not 0 < args.seconds <= 120)):
        parser.error("interval/durations must be positive and repetitions at least one")
    try:
        dev = open_keyboard(exclusive=args.command == "raw-noise")
    except (OSError, RuntimeError) as exc:
        print("cannot connect to libhmk: %s" % exc, file=sys.stderr)
        return 2
    try:
        return {"snapshot": command_snapshot,
                "raw-noise": command_raw_noise,
                "config": command_config,
                "scan-telemetry": command_scan_telemetry,
                "usb-perf": command_usb_perf,
                "watch": command_watch,
                "measure": command_measure}[args.command](dev, args)
    except (OSError, RuntimeError, TimeoutError, ValueError) as exc:
        print("analog read failed: %s" % exc, file=sys.stderr)
        return 1
    finally:
        dev.close()


if __name__ == "__main__":
    raise SystemExit(main())
