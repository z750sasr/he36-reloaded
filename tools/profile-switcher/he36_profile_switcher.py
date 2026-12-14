#!/usr/bin/env python3
"""Lightweight Windows process-to-profile switcher for HE36 Reloaded."""

from __future__ import annotations

import argparse
import ctypes
import json
import logging
import os
import subprocess
import sys
import threading
import time
from logging.handlers import RotatingFileHandler
from pathlib import Path
from typing import Any, Iterable

POLL_SECONDS = 5
PROFILE_COUNT = 5  # HE36 RGB-effects firmware supports user profiles 1–5.
COMMAND_TIMEOUT_MS = 1200
REPORT_BYTES = 64
GET_PROFILE = 0x08
SET_ACTIVE_PROFILE = 0x9D
APP_NAME = "HE36ProfileSwitcher"
CONFIG_PATH = Path(os.environ.get("APPDATA", Path.home())) / APP_NAME / "config.json"
LOG_PATH = Path(os.environ.get("LOCALAPPDATA", Path.home())) / APP_NAME / "profile-switcher.log"

DEFAULT_CONFIG: dict[str, Any] = {
    "device": {
        "vendor_id": "0x1209",
        "product_id": "0x0001",
        "usage_page": "0xFFAB",
        "usage": "0x00AB",
    },
    "default_profile": 1,
    "rules": [],
}


class ConfigurationError(ValueError):
    """Invalid profile switcher configuration."""


def _usb_id(value: Any, field: str) -> int:
    try:
        number = int(value, 0) if isinstance(value, str) else int(value)
    except (TypeError, ValueError) as exc:
        raise ConfigurationError(f"{field} must be an integer or 0x-prefixed value") from exc
    if not 0 <= number <= 0xFFFF:
        raise ConfigurationError(f"{field} must be between 0 and 65535")
    return number


def _profile_index(value: Any, field: str) -> int:
    """Convert the UI/config's 1-based profile number to the firmware index."""
    if isinstance(value, bool) or not isinstance(value, int) or not 1 <= value <= PROFILE_COUNT:
        raise ConfigurationError(f"{field} must be a profile number from 1 to {PROFILE_COUNT}")
    return value - 1


def validate_config(source: Any) -> dict[str, Any]:
    if not isinstance(source, dict):
        raise ConfigurationError("Configuration root must be an object")
    device = source.get("device", {})
    rules = source.get("rules", [])
    if not isinstance(device, dict) or not isinstance(rules, list):
        raise ConfigurationError("device must be an object and rules must be an array")

    normalized_rules: list[dict[str, Any]] = []
    seen: set[str] = set()
    for index, rule in enumerate(rules):
        if not isinstance(rule, dict):
            raise ConfigurationError(f"rules[{index}] must be an object")
        process = rule.get("process")
        if not isinstance(process, str) or not process.strip() or "/" in process or chr(92) in process:
            raise ConfigurationError(f"rules[{index}].process must be an executable name, such as game.exe")
        process = process.strip().casefold()
        if process in seen:
            raise ConfigurationError(f"Duplicate process rule: {process}")
        seen.add(process)
        normalized_rules.append(
            {"process": process, "profile": _profile_index(rule.get("profile"), f"rules[{index}].profile")}
        )

    default_profile = _profile_index(source.get("default_profile", 1), "default_profile")

    return {
        "device": {
            key: _usb_id(device.get(key, default), f"device.{key}")
            for key, default in DEFAULT_CONFIG["device"].items()
        },
        "default_profile": default_profile,
        "rules": normalized_rules,
    }


def load_config(path: Path = CONFIG_PATH) -> dict[str, Any]:
    if not path.exists():
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps(DEFAULT_CONFIG, indent=2) + "\n", encoding="utf-8")
    try:
        return validate_config(json.loads(path.read_text(encoding="utf-8")))
    except (OSError, json.JSONDecodeError) as exc:
        raise ConfigurationError(f"Cannot read {path}: {exc}") from exc


def desired_profile(rules: Iterable[dict[str, Any]], running: set[str], default: int) -> int:
    """First configured matching process wins; otherwise select the default."""
    for rule in rules:
        if rule["process"] in running:
            return rule["profile"]
    return default


def make_report(command: int, payload: Iterable[int] = ()) -> bytes:
    packet = bytes((command, *payload))
    if len(packet) > REPORT_BYTES:
        raise ValueError("Command exceeds the 64-byte HE36 HID report")
    return packet.ljust(REPORT_BYTES, b"\0")


def unpack_response(response: Iterable[int], command: int) -> bytes:
    packet = bytes(response)
    # hidapi reads include the report ID; this firmware uses report ID zero.
    if len(packet) == REPORT_BYTES + 1:
        if packet[0] != 0:
            raise RuntimeError(f"Unexpected HID report ID {packet[0]}")
        packet = packet[1:]
    if len(packet) != REPORT_BYTES:
        raise RuntimeError(f"Short HE36 response ({len(packet)} bytes)")
    if packet[0] != command:
        raise RuntimeError(f"Unexpected HE36 response command 0x{packet[0]:02X}")
    return packet


def choose_device(devices: Iterable[dict[str, Any]], expected: dict[str, int]) -> dict[str, Any] | None:
    matches = [
        item for item in devices
        if all(item.get(key) == expected[key] for key in ("vendor_id", "product_id", "usage_page", "usage"))
    ]
    if len(matches) > 1:
        raise RuntimeError("Multiple matching HE36 vendor interfaces found; refusing to guess")
    return matches[0] if matches else None


def running_process_names() -> set[str]:
    import psutil

    result: set[str] = set()
    for process in psutil.process_iter(attrs=["name"]):
        try:
            name = process.info.get("name")
        except (psutil.NoSuchProcess, psutil.AccessDenied, psutil.ZombieProcess):
            continue
        if name:
            result.add(str(name).casefold())
    return result


class ProfileSwitcher:
    def __init__(self, config: dict[str, Any], logger: logging.Logger, dry_run: bool = False):
        self.config = config
        self.logger = logger
        self.dry_run = dry_run
        self.handle = None
        self._last_message: str | None = None

    def close(self) -> None:
        if self.handle is not None:
            try:
                self.handle.close()
            except Exception:
                pass
            self.handle = None

    def _log_once(self, message: str, *, error: bool = False) -> None:
        if message == self._last_message:
            return
        self._last_message = message
        (self.logger.error if error else self.logger.info)(message)

    def _connect(self) -> bool:
        if self.handle is not None:
            return True
        import hid

        match = choose_device(hid.enumerate(), self.config["device"])
        if match is None:
            self._log_once("HE36 vendor HID interface not found; waiting")
            return False
        handle = hid.device()
        handle.open_path(match["path"])
        handle.set_nonblocking(0)
        self.handle = handle
        return True

    def _exchange(self, command: int, payload: Iterable[int] = ()) -> bytes:
        if self.handle is None:
            raise RuntimeError("HE36 is not connected")
        # The raw HID interface accepts OUT reports and returns matching IN reports.
        # Read asynchronously to match the configurator and tolerate zero-ID padding.
        written = self.handle.write(b"\0" + make_report(command, payload))
        if written <= 0:
            raise RuntimeError("Could not send command to HE36")
        deadline = time.monotonic() + COMMAND_TIMEOUT_MS / 1000
        while time.monotonic() < deadline:
            response = self.handle.read(REPORT_BYTES + 1, 100)
            if response:
                packet = unpack_response(response, command)
                if packet[0] == command:
                    return packet
        raise TimeoutError(f"HE36 did not reply to command 0x{command:02X}")

    def switch_to(self, profile: int) -> None:
        if self.dry_run:
            self.logger.info("Dry run: would select Profile %d", profile + 1)
            return
        if not self._connect():
            return
        current = self._exchange(GET_PROFILE)[1]
        self._last_message = None
        if current == profile:
            return
        response = self._exchange(SET_ACTIVE_PROFILE, [profile])
        status, selected = response[1], response[2]
        if status != 0 or selected != profile:
            if status == 1:
                raise RuntimeError("Firmware rejected profile switching command 0x9D; update firmware first")
            raise RuntimeError(f"Profile switch was not confirmed (status={status}, selected={selected})")
        self._last_message = None
        self.logger.info("Switched to Profile %d", profile + 1)

    def check_once(self) -> None:
        target = desired_profile(self.config["rules"], running_process_names(), self.config["default_profile"])
        try:
            self.switch_to(target)
        except Exception as exc:
            self._log_once(f"Profile check failed: {exc}", error=True)
        finally:
            # Release the exclusive Windows HID handle between polls so the configurator can connect.
            self.close()


def create_tray_image():
    from PIL import Image, ImageDraw

    image = Image.new("RGBA", (64, 64), (19, 30, 52, 255))
    draw = ImageDraw.Draw(image)
    draw.rounded_rectangle((3, 3, 61, 61), radius=14, fill=(26, 111, 203, 255))
    for y in (18, 31, 44):
        for x in (16, 27, 38, 49):
            draw.rounded_rectangle((x - 3, y - 3, x + 3, y + 3), radius=2, fill=(245, 248, 255, 255))
    draw.rounded_rectangle((29, 50, 35, 56), radius=2, fill=(40, 230, 173, 255))
    return image


def create_tray_icon():
    import pystray

    menu = pystray.Menu(
        pystray.MenuItem("Configure profiles...", open_configuration_from_tray, default=True),
        pystray.Menu.SEPARATOR,
        pystray.MenuItem("Exit", stop_from_tray),
    )
    return pystray.Icon(APP_NAME, create_tray_image(), APP_NAME, menu=menu)


def open_configuration_from_tray(icon, _item) -> None:
    if getattr(sys, "frozen", False):
        command = [sys.executable, "--configure"]
    else:
        command = [sys.executable, str(Path(__file__).resolve()), "--configure"]
    subprocess.Popen(command, close_fds=True, creationflags=getattr(subprocess, "DETACHED_PROCESS", 0))


def stop_from_tray(icon, _item) -> None:
    icon.stop()


def create_logger() -> logging.Logger:
    logger = logging.getLogger(APP_NAME)
    logger.setLevel(logging.INFO)
    if not logger.handlers:
        LOG_PATH.parent.mkdir(parents=True, exist_ok=True)
        logger.addHandler(RotatingFileHandler(LOG_PATH, maxBytes=512 * 1024, backupCount=2, encoding="utf-8"))
        if sys.stdout is not None:
            logger.addHandler(logging.StreamHandler(sys.stdout))
    return logger


def run_configurator() -> int:
    import tkinter as tk
    from tkinter import messagebox, ttk

    try:
        config = load_config()
    except ConfigurationError as exc:
        messagebox.showerror(APP_NAME, str(exc))
        return 2

    root = tk.Tk()
    root.title("HE36 Profile Switcher")
    root.resizable(False, False)
    root.geometry("540x400")
    default_box = ttk.Combobox(root, state="readonly", values=[f"Profile {n}" for n in range(1, PROFILE_COUNT + 1)], width=18)
    ttk.Label(root, text="Profile to use when no mapped application is running:").pack(anchor="w", padx=12, pady=(12, 4))
    default_box.current(config["default_profile"])
    default_box.pack(anchor="w", padx=12, pady=(0, 12))
    ttk.Label(root, text="Application rules — first matching running process wins:").pack(anchor="w", padx=12, pady=(0, 4))
    rules_box = tk.Listbox(root, height=9, width=68, exportselection=False)
    rules_box.pack(fill="x", padx=12)
    rules = [dict(rule) for rule in config["rules"]]

    def refresh() -> None:
        rules_box.delete(0, tk.END)
        for rule in rules:
            rules_box.insert(tk.END, f"{rule['process']}  →  Profile {rule['profile'] + 1}")

    refresh()
    entry_row = ttk.Frame(root)
    entry_row.pack(fill="x", padx=12, pady=10)
    process_entry = ttk.Entry(entry_row)
    process_entry.insert(0, "game.exe")
    process_entry.pack(side="left", fill="x", expand=True)
    profile_box = ttk.Combobox(entry_row, state="readonly", values=[f"Profile {n}" for n in range(1, PROFILE_COUNT + 1)], width=12)
    profile_box.current(1 if PROFILE_COUNT > 1 else 0)
    profile_box.pack(side="left", padx=8)

    def add_rule() -> None:
        name = process_entry.get().strip()
        if not name or "/" in name or chr(92) in name:
            messagebox.showerror(APP_NAME, "Enter an executable name, such as game.exe.", parent=root)
            return
        if any(rule["process"] == name.casefold() for rule in rules):
            messagebox.showerror(APP_NAME, "That executable already has a rule.", parent=root)
            return
        rules.append({"process": name.casefold(), "profile": profile_box.current()})
        refresh()

    def remove_rule() -> None:
        selection = rules_box.curselection()
        if selection:
            del rules[selection[0]]
            refresh()

    ttk.Button(entry_row, text="Add", command=add_rule).pack(side="left")
    order_row = ttk.Frame(root)
    order_row.pack(fill="x", padx=12, pady=(0, 10))

    def move_rule(delta: int) -> None:
        selection = rules_box.curselection()
        if selection and 0 <= selection[0] + delta < len(rules):
            index = selection[0] + delta
            rules.insert(index, rules.pop(selection[0]))
            refresh()
            rules_box.selection_set(index)

    ttk.Button(order_row, text="Remove selected", command=remove_rule).pack(side="left")
    ttk.Button(order_row, text="Move up (higher priority)", command=lambda: move_rule(-1)).pack(side="left", padx=8)
    ttk.Button(order_row, text="Move down", command=lambda: move_rule(1)).pack(side="left")

    def save() -> None:
        saved = {
            "device": {key: f"0x{value:04X}" for key, value in config["device"].items()},
            "default_profile": default_box.current() + 1,
            "rules": [{"process": item["process"], "profile": item["profile"] + 1} for item in rules],
        }
        try:
            validate_config(saved)
            CONFIG_PATH.parent.mkdir(parents=True, exist_ok=True)
            CONFIG_PATH.write_text(json.dumps(saved, indent=2) + "\n", encoding="utf-8")
        except (OSError, ConfigurationError) as exc:
            messagebox.showerror(APP_NAME, str(exc), parent=root)
            return
        messagebox.showinfo(APP_NAME, f"Saved {CONFIG_PATH}.", parent=root)

    footer = ttk.Frame(root)
    footer.pack(fill="x", padx=12, pady=(0, 12))
    ttk.Label(footer, text="Profile numbers match the configurator. Rules match process names.").pack(side="left")
    ttk.Button(footer, text="Save", command=save).pack(side="right")
    root.mainloop()
    return 0


def release_single_instance(handle: int | None | bool) -> None:
    if not handle:
        return
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.ReleaseMutex.argtypes = [ctypes.c_void_p]
    kernel32.CloseHandle.argtypes = [ctypes.c_void_p]
    kernel32.ReleaseMutex(ctypes.c_void_p(handle))
    kernel32.CloseHandle(ctypes.c_void_p(handle))


def acquire_single_instance() -> int | None | bool:
    if os.name != "nt":
        return None
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.CreateMutexW.argtypes = [ctypes.c_void_p, ctypes.c_bool, ctypes.c_wchar_p]
    kernel32.CreateMutexW.restype = ctypes.c_void_p
    kernel32.CloseHandle.argtypes = [ctypes.c_void_p]
    kernel32.ReleaseMutex.argtypes = [ctypes.c_void_p]
    ctypes.set_last_error(0)
    handle = kernel32.CreateMutexW(None, True, "Local\\HE36ProfileSwitcher")
    if not handle:
        raise OSError(ctypes.get_last_error(), "Could not create the single-instance mutex")
    if ctypes.get_last_error() == 183:
        kernel32.CloseHandle(handle)
        return False
    return int(handle)


def main() -> int:
    parser = argparse.ArgumentParser(description="Switch HE36 profiles based on running applications")
    parser.add_argument("--once", action="store_true", help="check one time and exit")
    parser.add_argument("--dry-run", action="store_true", help="log the selected profile without opening USB")
    parser.add_argument("--configure", action="store_true", help="open the configuration window")
    args = parser.parse_args()
    if args.configure:
        return run_configurator()

    logger = create_logger()
    try:
        config = load_config()
    except ConfigurationError as exc:
        logger.error("Configuration error: %s", exc)
        return 2

    mutex = acquire_single_instance()
    if mutex is False:
        logger.info("Another instance is already running")
        return 0
    switcher = ProfileSwitcher(config, logger, dry_run=args.dry_run)
    stop_event = threading.Event()

    def monitor() -> None:
        deadline = time.monotonic()
        while not stop_event.is_set():
            try:
                switcher.config = load_config()
            except ConfigurationError as exc:
                switcher._log_once(f"Invalid config; keeping previous rules: {exc}", error=True)
            switcher.check_once()
            if args.once:
                return
            deadline += POLL_SECONDS
            wait = deadline - time.monotonic()
            if wait <= 0:
                deadline = time.monotonic()
            else:
                stop_event.wait(wait)

    worker = None
    try:
        if args.once:
            monitor()
            return 0
        worker = threading.Thread(target=monitor, name="HE36ProfileMonitor", daemon=True)
        worker.start()
        create_tray_icon().run()
        return 0
    except KeyboardInterrupt:
        return 0
    except Exception:
        logger.exception("Profile switcher stopped unexpectedly")
        return 1
    finally:
        stop_event.set()
        switcher.close()
        if worker is not None:
            worker.join(timeout=2)
        release_single_instance(mutex)


if __name__ == "__main__":
    raise SystemExit(main())
