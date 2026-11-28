"""Build a separate LinkE tool with a single HE36 recovery-range exception."""

import os
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]
TOOLS = ROOT / "build-persistent" / "tools"
SOURCE = TOOLS / "ch32rv-source"
BUILD = ROOT / "build-foundation" / "linke"

OLD = (
    "    if flash_size > 0\n"
    "        && let Err(e) = image.check_within_flash(CODE_FLASH_START, flash_size)\n"
)
NEW = '''    // HE36 foundation commissioning sends the slow recovery BIN by itself.
    // Reject sparse images, mass erase and all other extended addresses.
    let he36_recovery = family == 0x06
        && flash_size == 0x20000
        && cli.chip.as_deref() == Some("CH32V305RBT6")
        && matches!(args.format, ch32rv_contract::policy::ImageFormat::Bin)
        && matches!(args.erase, EraseMode::Sector)
        && matches!(args.verify, VerifyMode::Readback)
        && matches!(args.reset, ResetPolicy::None)
        && !args.repeat
        && !args.restore_unwritten
        && image.segments.len() == 1
        && image.segments[0].addr == 0x0802_0000
        && image.segments[0].data.len() <= 0x10000;
    let checked_size = if he36_recovery { 0x30000 } else { flash_size };
    if checked_size > 0
        && let Err(e) = image.check_within_flash(CODE_FLASH_START, checked_size)
'''


def main():
    protection = (SOURCE / "crates/wchlink/src/probe.rs").read_text(encoding="utf-8")
    if "HE36 commissioning refuses to program at read-protect status" not in protection:
        raise SystemExit("Expected the reviewed fail-closed HE36 protection check")

    checkout = BUILD / "source"
    shutil.copytree(SOURCE, checkout, dirs_exist_ok=True,
                    ignore=lambda path, _: {"target", ".git"} if Path(path) == SOURCE else set())
    commands = checkout / "cli/src/cmd_flash.rs"
    text = commands.read_text(encoding="utf-8")
    region = text.index("// The probe reports flash size;")
    start = text.index(OLD, region)
    commands.write_text(text[:start] + NEW + text[start + len(OLD):], encoding="utf-8")
    env = os.environ.copy()
    env["CARGO_HOME"] = str(TOOLS / "cargo")
    env["RUSTUP_HOME"] = str(TOOLS / "rustup")
    cargo = TOOLS / "cargo" / "bin" / "cargo.exe"
    env["PATH"] = str(cargo.parent) + os.pathsep + env["PATH"]
    subprocess.run([str(cargo), "build", "--offline", "--locked", "--release",
                    "--target-dir", str(BUILD / "target"), "-p", "ch32rv"],
                   cwd=checkout, env=env, check=True)
    binary = BUILD / "target" / "release" / "ch32rv.exe"
    subprocess.run([str(binary), "--version"], check=True)


if __name__ == "__main__":
    main()
