#!/usr/bin/env python3
"""Read the HE36 keyboard's diagnostic feature report from the host.

The keyboard exposes a 63-byte vendor-defined HID feature report (usage page
0xFF00) next to its boot keyboard report. A request is written with SET_REPORT
([0] command, [1] page) and the answer is read back with GET_REPORT. Nothing
here touches the debug probe, so the keyboard keeps scanning and typing while
it is being inspected - which matters because on this part even a plain
memory read through the probe halts the core (docs/DECISIONS.md, D-038).

Commands:
    status            identity, counters and flags (one request)
    keys              all 36 keys: raw, filtered, baseline, delta, state
    peaks             per-key largest deviation seen since boot
    hid               HID usage the firmware maps to each key
    dump              status + keys + peaks
    watch             print key transitions as keys are pressed

Run it while the keyboard is plugged in. No Python packages are required.
"""
from __future__ import annotations

import argparse
import ctypes
import json
import struct
import sys
import time
from ctypes import wintypes as w

VID = 0x1209
PID = 0x0001
REPORT_LEN = 63

CMD_ID = 0x00
CMD_KEYS = 0x01
CMD_PEAK = 0x02
CMD_STATE = 0x03
CMD_HID = 0x04

STATUS_NAMES = {0: "ok", 1: "unknown command", 2: "page out of range", 3: "no data"}

FLAG_SENSOR = 0x01
FLAG_WATCHDOG = 0x02
FLAG_MOUNTED = 0x04
FLAG_HOST = 0x08

KEYS_PER_PAGE = 10
WORDS_PER_PAGE = 30

# HID usage ids (page 0x07); 0xFFFF means the key has no HID code.
USAGE_NAMES = {
    0x04: "A", 0x05: "B", 0x06: "C", 0x07: "D", 0x08: "E", 0x09: "F",
    0x0A: "G", 0x0B: "H", 0x0C: "I", 0x0D: "J", 0x0E: "K", 0x0F: "L",
    0x10: "M", 0x11: "N", 0x12: "O", 0x13: "P", 0x14: "Q", 0x15: "R",
    0x16: "S", 0x17: "T", 0x18: "U", 0x19: "V", 0x1A: "W", 0x1B: "X",
    0x1C: "Y", 0x1D: "Z",
    0x1E: "1", 0x1F: "2", 0x20: "3", 0x21: "4", 0x22: "5", 0x23: "6",
    0x24: "7", 0x25: "8", 0x26: "9", 0x27: "0",
    0x28: "Enter", 0x29: "Esc", 0x2A: "Backspace", 0x2B: "Tab",
    0x2C: "Space", 0x2D: "-", 0x2E: "=", 0x2F: "[", 0x30: "]",
    0x31: chr(92), 0x32: "#", 0x33: ";", 0x34: "'", 0x35: "`",
    0x36: ",", 0x37: ".", 0x38: "/", 0x39: "CapsLock",
    0x3A: "F1", 0x3B: "F2", 0x3C: "F3", 0x3D: "F4", 0x3E: "F5", 0x3F: "F6",
    0x40: "F7", 0x41: "F8", 0x42: "F9", 0x43: "F10", 0x44: "F11", 0x45: "F12",
    0x46: "PrtSc", 0x47: "ScrollLock", 0x48: "Pause", 0x49: "Insert",
    0x4A: "Home", 0x4B: "PageUp", 0x4C: "Delete", 0x4D: "End",
    0x4E: "PageDown", 0x4F: "Right", 0x50: "Left", 0x51: "Down", 0x52: "Up",
    0xE0: "LCtrl", 0xE1: "LShift", 0xE2: "LAlt", 0xE3: "LGui",
    0xE4: "RCtrl", 0xE5: "RShift", 0xE6: "RAlt", 0xE7: "RGui",
}


def usage_name(usage: int) -> str:
    if usage == 0xFFFF:
        return "(internal)"
    return USAGE_NAMES.get(usage, f"0x{usage:02X}")


class GUID(ctypes.Structure):
    _fields_ = [("Data1", w.DWORD), ("Data2", w.WORD), ("Data3", w.WORD),
                ("Data4", ctypes.c_ubyte * 8)]


class SP_DEVICE_INTERFACE_DATA(ctypes.Structure):
    _fields_ = [("cbSize", w.DWORD), ("InterfaceClassGuid", GUID),
                ("Flags", w.DWORD), ("Reserved", ctypes.c_void_p)]


class SP_DEVICE_INTERFACE_DETAIL_DATA_W(ctypes.Structure):
    _fields_ = [("cbSize", w.DWORD), ("DevicePath", ctypes.c_wchar * 1)]


hid = ctypes.WinDLL("hid.dll")
setupapi = ctypes.WinDLL("setupapi.dll")
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)

hid.HidD_GetHidGuid.argtypes = [ctypes.POINTER(GUID)]
setupapi.SetupDiGetClassDevsW.argtypes = [ctypes.POINTER(GUID), w.LPCWSTR,
                                          w.HWND, w.DWORD]
setupapi.SetupDiGetClassDevsW.restype = w.HANDLE
setupapi.SetupDiEnumDeviceInterfaces.argtypes = [
    w.HANDLE, ctypes.c_void_p, ctypes.POINTER(GUID), w.DWORD,
    ctypes.POINTER(SP_DEVICE_INTERFACE_DATA)]
setupapi.SetupDiGetDeviceInterfaceDetailW.argtypes = [
    w.HANDLE, ctypes.POINTER(SP_DEVICE_INTERFACE_DATA),
    ctypes.POINTER(SP_DEVICE_INTERFACE_DETAIL_DATA_W), w.DWORD,
    ctypes.POINTER(w.DWORD), ctypes.c_void_p]
setupapi.SetupDiDestroyDeviceInfoList.argtypes = [w.HANDLE]
kernel32.CreateFileW.argtypes = [w.LPCWSTR, w.DWORD, w.DWORD, ctypes.c_void_p,
                                 w.DWORD, w.DWORD, w.HANDLE]
kernel32.CreateFileW.restype = w.HANDLE
kernel32.CloseHandle.argtypes = [w.HANDLE]
hid.HidD_SetFeature.argtypes = [w.HANDLE, ctypes.c_void_p, w.DWORD]
hid.HidD_GetFeature.argtypes = [w.HANDLE, ctypes.c_void_p, w.DWORD]

DIGCF_PRESENT = 0x02
DIGCF_DEVICEINTERFACE = 0x10
GENERIC_READ = 0x80000000
GENERIC_WRITE = 0x40000000
FILE_SHARE_READ_WRITE = 0x03
OPEN_EXISTING = 3
INVALID_HANDLE_VALUE = ctypes.c_void_p(-1).value


def describe_device_paths() -> list:
    """Every present HID interface path that belongs to this keyboard."""
    guid = GUID()
    hid.HidD_GetHidGuid(ctypes.byref(guid))
    info = setupapi.SetupDiGetClassDevsW(ctypes.byref(guid), None, None,
                                         DIGCF_PRESENT | DIGCF_DEVICEINTERFACE)
    if info is None or info == INVALID_HANDLE_VALUE:
        raise OSError(ctypes.get_last_error(), "SetupDiGetClassDevs failed")

    match = f"vid_{VID:04x}&pid_{PID:04x}"
    paths = []
    try:
        index = 0
        while True:
            did = SP_DEVICE_INTERFACE_DATA()
            did.cbSize = ctypes.sizeof(did)
            if not setupapi.SetupDiEnumDeviceInterfaces(
                    info, None, ctypes.byref(guid), index, ctypes.byref(did)):
                break
            index += 1
            needed = w.DWORD(0)
            setupapi.SetupDiGetDeviceInterfaceDetailW(
                info, ctypes.byref(did), None, 0, ctypes.byref(needed), None)
            if needed.value == 0:
                continue
            # The detail structure ends in a variable-length path: the caller
            # supplies a buffer of `needed` bytes and writes cbSize into the
            # first field. Handing Windows only sizeof(struct) bytes makes it
            # write the whole path past the end of the allocation.
            raw = ctypes.create_string_buffer(needed.value)
            detail = ctypes.cast(raw,
                                 ctypes.POINTER(SP_DEVICE_INTERFACE_DETAIL_DATA_W))
            detail.contents.cbSize = ctypes.sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W)
            if not setupapi.SetupDiGetDeviceInterfaceDetailW(
                    info, ctypes.byref(did), detail, needed.value,
                    ctypes.byref(needed), None):
                continue
            # DevicePath is declared as a one-character array because its real
            # length is only known at run time; read it as a wide string from
            # the offset ctypes reports for the field.
            path = ctypes.wstring_at(
                ctypes.addressof(raw)
                + SP_DEVICE_INTERFACE_DETAIL_DATA_W.DevicePath.offset)
            if match in path.lower():
                paths.append(path)
    finally:
        setupapi.SetupDiDestroyDeviceInfoList(info)
    return paths


class Device:
    def __init__(self, path: str) -> None:
        self.path = path
        self.handle = kernel32.CreateFileW(
            path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ_WRITE,
            None, OPEN_EXISTING, 0, None)
        if self.handle is None or self.handle == INVALID_HANDLE_VALUE:
            raise OSError(ctypes.get_last_error(), "cannot open " + path)

    def close(self) -> None:
        if self.handle is not None:
            kernel32.CloseHandle(self.handle)
            self.handle = None

    def ask(self, command: int, page: int = 0) -> bytes:
        buf = (ctypes.c_ubyte * (REPORT_LEN + 1))()
        buf[0] = 0  # no report id
        buf[1] = command & 0xFF
        buf[2] = page & 0xFF
        if not hid.HidD_SetFeature(self.handle, buf, REPORT_LEN + 1):
            raise OSError(ctypes.get_last_error(),
                          "HidD_SetFeature failed - the keyboard may be gone")
        ctypes.memset(buf, 0, REPORT_LEN + 1)
        if not hid.HidD_GetFeature(self.handle, buf, REPORT_LEN + 1):
            raise OSError(ctypes.get_last_error(),
                          "HidD_GetFeature failed - is the device still attached?")
        return bytes(buf[1:])


def u16(data: bytes, off: int) -> int:
    return struct.unpack_from("<H", data, off)[0]


def i16(data: bytes, off: int) -> int:
    return struct.unpack_from("<h", data, off)[0]


def u32(data: bytes, off: int) -> int:
    return struct.unpack_from("<I", data, off)[0]


def check_status(reply: bytes, command: int) -> None:
    if len(reply) < 3:
        raise RuntimeError("short reply to command 0x%02x" % command)
    if reply[0] != command:
        raise RuntimeError("reply to 0x%02x echoes 0x%02x" % (command, reply[0]))
    if reply[2] != 0:
        raise RuntimeError("command 0x%02x failed: %s"
                           % (command, STATUS_NAMES.get(reply[2], reply[2])))


def read_status(dev: Device) -> dict:
    reply = dev.ask(CMD_ID)
    check_status(reply, CMD_ID)
    if u32(reply, 3) != 0x44363348:
        raise RuntimeError("the device does not report the HE36 diagnostic magic")
    flags = reply[11]
    return {
        "version": u16(reply, 7),
        "keys": reply[9],
        "banks": reply[10],
        "flags": flags,
        "sensor": bool(flags & FLAG_SENSOR),
        "watchdog": bool(flags & FLAG_WATCHDOG),
        "mounted": bool(flags & FLAG_MOUNTED),
        "host": bool(flags & FLAG_HOST),
        "uptime_ms": u32(reply, 12),
        "presses": u32(reply, 16),
        "scan_seq": u32(reply, 20),
        "adc_errors": u32(reply, 24),
        "max_delta": u16(reply, 28),
        "rest_delta": u16(reply, 30),
        "last_key": reply[32],
        "last_delta": i16(reply, 33),
        "sets": u32(reply, 35),
        "gets": u32(reply, 39),
    }


def read_state(dev: Device) -> dict:
    reply = dev.ask(CMD_STATE)
    check_status(reply, CMD_STATE)
    low = u32(reply, 3)
    high = u32(reply, 7)
    ever_low = u32(reply, 11)
    ever_high = u32(reply, 15)
    pressed = [bool((low >> bit) & 1) for bit in range(32)]
    pressed += [bool((high >> bit) & 1) for bit in range(4)]
    ever = [bool((ever_low >> bit) & 1) for bit in range(32)]
    ever += [bool((ever_high >> bit) & 1) for bit in range(4)]
    return {
        "pressed": pressed,
        "ever": ever,
        "presses": u32(reply, 19),
        "uptime_ms": u32(reply, 23),
        "scan_seq": u32(reply, 27),
        "adc_errors": u32(reply, 31),
        "max_delta": u16(reply, 35),
        "rest_delta": u16(reply, 37),
        "last_key": reply[39],
        "last_delta": i16(reply, 40),
        "flags": reply[42],
    }


def read_words(dev: Device, command: int, count: int) -> list:
    values = []
    pages = (count + WORDS_PER_PAGE - 1) // WORDS_PER_PAGE
    for page in range(pages):
        reply = dev.ask(command, page)
        check_status(reply, command)
        for i in range(WORDS_PER_PAGE):
            if len(values) >= count:
                break
            values.append(u16(reply, 3 + 2 * i))
    return values


def read_keys(dev: Device, count: int) -> list:
    keys = []
    pages = (count + KEYS_PER_PAGE - 1) // KEYS_PER_PAGE
    for page in range(pages):
        reply = dev.ask(CMD_KEYS, page)
        check_status(reply, CMD_KEYS)
        for i in range(KEYS_PER_PAGE):
            if len(keys) >= count:
                break
            off = 3 + 6 * i
            keys.append({
                "raw": u16(reply, off),
                "filtered": u16(reply, off + 2),
                "delta": i16(reply, off + 4),
            })
    return keys


def open_device(path_hint) -> Device:
    """Open the interface that answers the diagnostic report.

    A HID device with several top-level collections appears as several device
    interfaces (&col01, &col02, ...). The keyboard one is owned by the system
    keyboard driver and refuses to open for reading; the vendor one is not, so
    every candidate is tried and the one that answers is kept. That also makes
    the tool immune to the collection order changing later.
    """
    paths = describe_device_paths()
    if not paths:
        raise SystemExit(
            "no HID device %04x:%04x found - is the keyboard plugged in?\n"
            "If it enumerated before this firmware was flashed it keeps the old "
            "descriptor until it is replugged." % (VID, PID))
    if path_hint is not None:
        paths = [p for p in paths if path_hint.lower() in p.lower()]
        if not paths:
            raise SystemExit("no device path matches " + path_hint)
    problems = []
    for path in paths:
        try:
            dev = Device(path)
        except OSError as exc:
            problems.append((path, exc))
            continue
        try:
            read_status(dev)
            return dev
        except (OSError, RuntimeError) as exc:
            problems.append((path, exc))
            dev.close()
    lines = ["the HE36 HID device was found but no interface answered the "
             "diagnostic report:"]
    lines += ["  %s\n    %s" % (path, exc) for path, exc in problems]
    lines.append("A keyboard running older firmware has no vendor interface; "
                 "flash the image in docs/FLASHING.md.")
    raise SystemExit("\n".join(lines))


def last_press_name(dev: Device, status: dict, state: dict) -> str:
    if state["last_key"] >= status["keys"]:
        return "-"
    usages = read_words(dev, CMD_HID, status["keys"])
    return usage_name(usages[state["last_key"]])


def cmd_status(dev: Device, args) -> int:
    status = read_status(dev)
    state = read_state(dev)
    name = last_press_name(dev, status, state)
    if args.json:
        print(json.dumps({"status": status, "state": state}, indent=2))
        return 0
    version = status["version"]
    print("device        %04x:%04x  protocol %d.%d"
          % (VID, PID, version >> 8, version & 0xFF))
    print("keys / banks  %d / %d" % (status["keys"], status["banks"]))
    print("uptime        %.1f s" % (status["uptime_ms"] / 1000.0))
    print("scans         %d  (adc errors %d)"
          % (status["scan_seq"], status["adc_errors"]))
    print("press events  %d" % state["presses"])
    print("max |delta|   %d  rest bound %d"
          % (status["max_delta"], status["rest_delta"]))
    print("last press    key %d (%s), delta %d"
          % (state["last_key"], name, state["last_delta"]))
    print("reports       %d requests, %d answers"
          % (status["sets"], status["gets"]))
    on = [label for label, flag in (
        ("sensor", status["sensor"]), ("watchdog", status["watchdog"]),
        ("usb mounted", status["mounted"]), ("host frames", status["host"])) if flag]
    print("flags         " + (", ".join(on) if on else "none"))
    return 0


def cmd_keys(dev: Device, args) -> int:
    status = read_status(dev)
    state = read_state(dev)
    keys = read_keys(dev, status["keys"])
    usages = read_words(dev, CMD_HID, status["keys"])
    rows = []
    for index, key in enumerate(keys):
        rows.append({
            "key": index,
            "bank": index // 12,
            "slot": index % 12,
            "usage": usages[index],
            "name": usage_name(usages[index]),
            "raw": key["raw"],
            "filtered": key["filtered"],
            "delta": key["delta"],
            "pressed": state["pressed"][index],
            "ever": state["ever"][index],
        })
    if args.json:
        print(json.dumps(rows, indent=2))
        return 0
    print("key bank slot  hid name         raw  filt  delta  state")
    for row in rows:
        state_text = "DOWN" if row["pressed"] else ("seen" if row["ever"] else "-")
        print("%3d %4d %4d 0x%02X %-11s %4d %5d %6d  %s"
              % (row["key"], row["bank"], row["slot"], row["usage"],
                 row["name"], row["raw"], row["filtered"], row["delta"],
                 state_text))
    return 0


def cmd_peaks(dev: Device, args) -> int:
    status = read_status(dev)
    usages = read_words(dev, CMD_HID, status["keys"])
    peaks = read_words(dev, CMD_PEAK, status["keys"])
    rows = [{"key": i, "name": usage_name(usages[i]), "peak": p}
            for i, p in enumerate(peaks)]
    if args.json:
        print(json.dumps(rows, indent=2))
        return 0
    for row in rows:
        print("%3d %-11s peak %5d" % (row["key"], row["name"], row["peak"]))
    return 0


def cmd_hid(dev: Device, args) -> int:
    status = read_status(dev)
    usages = read_words(dev, CMD_HID, status["keys"])
    if args.json:
        print(json.dumps(usages))
        return 0
    for index, usage in enumerate(usages):
        print("%3d 0x%04X %s" % (index, usage, usage_name(usage)))
    return 0


def cmd_tour(dev: Device, args) -> int:
    """Live map of which keys have been pressed, one line per new key.

    The peak of each key is the measurement that decides the actuation
    threshold, so the tour prints it as soon as a key is satisfied and shows
    the whole keyboard at the end. A key whose peak stays near the rest bound
    was never pressed, and a key that lights up while the operator is holding
    a different one is crosstalk.
    """
    status = read_status(dev)
    usages = read_words(dev, CMD_HID, status["keys"])
    count = status["keys"]
    floor = args.floor
    # One slot is a spare input with no switch behind it (usage 0xFFFF); the
    # tour must not wait for a key nobody can press.
    pressable = [i for i in range(count) if (usages[i] & 0xFFFF) != 0xFFFF]
    done = [False] * count
    peaks = [0] * count
    deadline = time.monotonic() + args.timeout
    width = 12

    def show() -> None:
        for row in range(0, count, width):
            stop = min(row + width, count)
            print("  " + " ".join("%-7s" % usage_name(usages[i])[:7]
                                  for i in range(row, stop)))
            cells = []
            for i in range(row, stop):
                if done[i]:
                    cells.append("%-7d" % peaks[i])
                else:
                    cells.append("%-7s" % "..")
            print("  " + " ".join(cells))

    print("tour: press every key once, firmly, and let it go")
    print("floor %d counts, %.0f s to go, %d pressable keys"
          % (floor, args.timeout, len(pressable)), flush=True)
    seen = 0
    try:
        while seen < len(pressable) and time.monotonic() < deadline:
            state = read_state(dev)
            peaks = read_words(dev, CMD_PEAK, count)
            now = {i for i, down in enumerate(state['pressed']) if down}
            fresh = [i for i in pressable if not done[i] and peaks[i] >= floor]
            for index in fresh:
                done[index] = True
                seen += 1
                print("  %2d/%d  %-11s peak %5d%s"
                      % (seen, len(pressable), usage_name(usages[index]), peaks[index],
                         "  (held)" if index in now else ""), flush=True)
            if fresh:
                show()
            time.sleep(args.interval)
    except KeyboardInterrupt:
        print("stopped")
    print()
    show()
    missing = [i for i in pressable if not done[i]]
    if not missing:
        print("tour: all %d keys moved at least %d counts" % (len(pressable), floor))
        low = min(peaks)
        print("travel: %d .. %d counts (median %d)"
              % (low, max(peaks), sorted(peaks)[count // 2]))
        return 0
    print("tour: %d of %d keys never moved: %s"
          % (len(missing), count,
             ", ".join("%s (%d)" % (usage_name(usages[i]), i) for i in missing)))
    return 1


def cmd_dump(dev: Device, args) -> int:
    cmd_status(dev, args)
    print()
    cmd_keys(dev, args)
    print()
    cmd_peaks(dev, args)
    return 0


def cmd_watch(dev: Device, args) -> int:
    status = read_status(dev)
    usages = read_words(dev, CMD_HID, status["keys"])
    previous = set()
    events = 0
    started = time.monotonic()
    print("watching: press keys one at a time (Ctrl+C to stop)")
    try:
        while args.count is None or events < args.count:
            state = read_state(dev)
            pressed = {i for i, down in enumerate(state["pressed"]) if down}
            if pressed != previous:
                stamp = time.monotonic() - started
                parts = []
                for index in sorted(pressed - previous):
                    note = ""
                    if state["last_key"] == index:
                        note = ", delta %d" % state["last_delta"]
                    parts.append("down %s (key %d%s)"
                                 % (usage_name(usages[index]), index, note))
                for index in sorted(previous - pressed):
                    parts.append("up %s (key %d)"
                                 % (usage_name(usages[index]), index))
                print("%7.2fs  %s" % (stamp, ";  ".join(parts)))
                previous = pressed
                events += 1
            time.sleep(args.interval)
    except KeyboardInterrupt:
        print("stopped")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--json", action="store_true", help="machine-readable output")
    parser.add_argument("--path", default=None, help="substring of the device path")
    sub = parser.add_subparsers(dest="command")
    for name in ("status", "keys", "peaks", "hid", "dump"):
        sub.add_parser(name)
    watch = sub.add_parser("watch")
    watch.add_argument("--count", type=int, default=None,
                       help="stop after N transitions")
    tour = sub.add_parser("tour")
    tour.add_argument("--floor", type=int, default=200,
                      help="counts a key must move to count as pressed (default 200)")
    tour.add_argument("--timeout", type=float, default=420.0,
                      help="seconds to wait for the tour (default 420)")
    tour.add_argument("--interval", type=float, default=0.1,
                      help="seconds between polls (default 0.1)")
    watch.add_argument("--interval", type=float, default=0.004,
                       help="seconds between polls (default 0.004)")
    args = parser.parse_args()
    if args.command is None:
        parser.print_help()
        return 2
    if not hasattr(args, "count"):
        args.count = None
    if not hasattr(args, "interval"):
        args.interval = 0.004
    if not hasattr(args, "floor"):
        args.floor = 200
    if not hasattr(args, "timeout"):
        args.timeout = 420.0

    handlers = {"status": cmd_status, "keys": cmd_keys, "peaks": cmd_peaks,
                "hid": cmd_hid, "dump": cmd_dump, "watch": cmd_watch,
                "tour": cmd_tour}
    try:
        dev = open_device(args.path)
    except OSError as exc:
        print("cannot open the keyboard: %s" % exc, file=sys.stderr)
        return 1
    try:
        return handlers[args.command](dev, args)
    except (OSError, RuntimeError) as exc:
        print("device error: %s" % exc, file=sys.stderr)
        return 1
    finally:
        dev.close()


if __name__ == "__main__":
    sys.exit(main())
