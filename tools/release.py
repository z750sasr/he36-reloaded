"""Build the standard HE36 application, validate it and refresh the web driver."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
WEB = ROOT / "web/static/firmware"
BUILD = ROOT / "build/releases"
PRESET = """
-Foundation -OptimizeForSpeed -PersistentSettings -FastScan -AdcTimerTriggered
-AdcDmaIrqScan -PerKeyCalibration -CalibrationFlashWrites -KeyboardPriority
-KeyboardFastRearm -KeyboardEarlyDispatch -ReliableKeyboard -KeyboardTransitionQueue
-RgbEffects -RgbSmooth30Fps -RgbLightbar60Fps -RgbTransportRecovery
-RgbBrightnessExperiment -UsbRemoteWakeup -TransportDiagnostics -UsbStatusPages
-CompatibilityStage 5 -RawOnlyScan -InterleavedAdcPolling -ScanDiagnostics
-BuildScanBenchmark -ScanBenchSampleCode 1 -ScanBenchSettleUs 5
-EnableLto -DisableDetailedPerfTiming -DisableScanPollProfiling
""".split()


def numbers(version):
    if not isinstance(version, str) or not re.fullmatch(r"[0-9]{1,3}(\.[0-9]{1,3}){2}", version):
        raise ValueError("Expected number.version.iteration")
    parts = list(map(int, version.split(".")))
    if max(parts) > 255 or ".".join(map(str, parts)) != version:
        raise ValueError("Use decimal components 0 to 255 without leading zeroes")
    return parts


def next_version(current, bump="iteration"):
    parts = numbers(current)
    index = ("number", "version", "iteration").index(bump)
    if parts[index] == 255:
        raise ValueError("Component exhausted. Bump a larger component.")
    parts[index] += 1
    parts[index + 1:] = [0] * (2 - index)
    return ".".join(map(str, parts))


def read(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def checked_image(artifacts):
    raw = (artifacts / "he36_hmk.bin").read_bytes()
    sha = hashlib.sha256(raw).hexdigest()
    report = read(artifacts / "he36_hmk.json")
    start = 0x08000100
    if not (512 <= len(raw) <= 0x1DE00 and len(raw) % 4 == 0 and
            isinstance(report, dict) and report.get("ok") is True and report.get("sha256") == sha and
            report.get("image_size") == len(raw) and isinstance(report.get("checks"), list) and report["checks"] and
            all(isinstance(c, dict) and c.get("ok") is True for c in report["checks"]) and
            report.get("entry") == report.get("flash_start") == start and
            report.get("image_end") == start + len(raw)):
        raise ValueError("Failed application validation or stale ELF report")
    manifest = read(artifacts / "he36_foundation.json")
    if not isinstance(manifest, list) or not all(isinstance(v, dict) for v in manifest):
        raise ValueError("Malformed Foundation manifest")
    app = [v for v in manifest if v.get("file") == "he36_hmk.bin"]
    if not (len(app) == 1 and isinstance(app[0].get("start"), str) and int(app[0]["start"], 0) == start and
            app[0].get("size") == len(raw) and app[0].get("sha256") == sha):
        raise ValueError("Foundation manifest does not match the application")
    upper, lower, jump, magic, origin = struct.unpack_from("<IiIII", raw)
    handler = (upper & ~4095) + (lower >> 20)
    if not (upper & 4095 == 0x2B7 and lower & 0xFFFFF == 0x28293 and
            jump == 0x28067 and magic == 0x46363348 and origin == start and
            struct.unpack_from("<I", raw, 64)[0] == 0x20007E00 and
            handler % 2 == 0 and start + 0x1E0 <= handler < start + len(raw)):
        raise ValueError("Invalid Foundation vectors")
    return raw, sha


def stage(artifacts, firmware, version, *, early_bank_8us=False):
    raw, sha = checked_image(artifacts)
    manifest = firmware / "latest.json"
    current = read(manifest)
    if numbers(version) <= numbers(current["version"]):
        raise ValueError("Release must be newer than the active build")
    previous = firmware / f"he36-{current['version']}.bin"
    if (current["filename"] != previous.name or set(firmware.glob("*.bin")) != {previous}
            or previous.is_symlink() or previous.stat().st_size != current["size"]
            or hashlib.sha256(previous.read_bytes()).hexdigest() != current["sha256"]):
        raise ValueError("Current web release is inconsistent")
    target = firmware / f"he36-{version}.bin"
    release = dict(version=version, filename=target.name, size=len(raw), sha256=sha)
    if early_bank_8us:
        release["experimental"] = "early-bank-8us"
    # Readers can continue using the old file until the manifest changes.
    with tempfile.TemporaryDirectory(dir=firmware.parent) as tmp:
        pending = Path(tmp) / "latest.json"
        pending.write_text(json.dumps(release, indent=2) + "\n", encoding="utf-8", newline="\n")
        rollback = Path(tmp) / "previous.json"
        rollback.write_bytes(manifest.read_bytes())
        with target.open("xb") as output:
            try:
                output.write(raw)
                output.close()
                os.replace(pending, manifest)
            except BaseException:
                output.close()
                target.unlink(missing_ok=True)
                raise
        try:
            previous.unlink()
        except OSError:
            # A browser or scanner on Windows may still hold the old BIN open.
            os.replace(rollback, manifest)
            target.unlink()
            raise
    return release


def git(*args, cwd=ROOT):
    return subprocess.check_output(["git", *args], cwd=cwd, text=True).strip()


def dependency(pin, patch=None):
    # Cache immutable checkouts separately from the developer's own clones.
    rev = pin["commit"]
    suffix = "-" + hashlib.sha256(patch.read_bytes()).hexdigest()[:16] if patch else ""
    dest = ROOT / "build/deps" / (pin["name"].lower() + "-" + rev[:12] + suffix)
    dest.parent.mkdir(parents=True, exist_ok=True)
    if not dest.exists():
        with tempfile.TemporaryDirectory(dir=dest.parent) as temp:
            path = Path(temp) / "src"
            git("init", "-q", str(path))
            git("config", "core.autocrlf", "false", cwd=path)
            git("fetch", "-q", "--depth=1", pin["url"], rev, cwd=path)
            git("checkout", "-q", "--detach", rev, cwd=path)
            if patch:
                git("apply", "--index", str(patch), cwd=path)
            git("config", "he36.tree", git("write-tree", cwd=path), cwd=path)
            path.rename(dest)
    if (not (dest / ".git").is_dir() or git("rev-parse", "HEAD", cwd=dest) != rev
            or git("write-tree", cwd=dest) != git("config", "he36.tree", cwd=dest)
            or git("diff", "--name-only", cwd=dest)
            or git("ls-files", "--others", "--exclude-standard", cwd=dest)):
        raise ValueError(f"Dependency cache changed. Move it aside and retry: {dest}")
    return dest


def build(version, *, early_bank_8us=False):
    numbers(version)
    pins = {p["name"]: p for p in read(ROOT / "deps.lock")["third_party"]}
    lib = dependency(pins["libhmk"], ROOT / "external/libhmk.patch")
    usb = dependency(pins["TinyUSB"])
    out = BUILD / version
    # A retry can reuse Ninja outputs. The build and host tests must still succeed.
    out.mkdir(parents=True, exist_ok=True)
    extra = ["-AdcEarlyBankSelect", "-AdcLongSettle"] if early_bank_8us else []
    subprocess.run(["powershell.exe", "-NoProfile", "-File", "tools/build.ps1",
                    "-Python", sys.executable, "-BuildDir", str(out), "-ReleaseVersion", version,
                    "-LibhmkDir", str(lib), "-TinyUsbDir", str(usb), *PRESET, *extra], cwd=ROOT, check=True)
    return out / "artifacts"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bump", choices=("number", "version", "iteration"), default="iteration")
    parser.add_argument("--publish", action="store_true", help="commit the bundle and push main to Pages")
    parser.add_argument("--early-bank-8us", action="store_true",
                        help="test early bank selection with at least 8 us settling plus the guard")
    args = parser.parse_args()
    BUILD.mkdir(parents=True, exist_ok=True)
    # The OS releases the lock even if the build is interrupted.
    import msvcrt
    with (BUILD / ".lock").open("a+b") as lock:
        lock.seek(0)
        try:
            msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
        except OSError:
            parser.error("Another HE36 release is running")
        run_release(args)


def require_committed_inputs():
    inputs = ("CMakeLists.txt", "deps.lock", "bsp", "cmake", "external", "foundation",
              "include", "linker", "platform", "port", "src", "tools", "tests", "web", ".github")
    if git("branch", "--show-current") != "main" or git("status", "--porcelain", "--", *inputs):
        raise ValueError("Publish from main with firmware, tests and web edits committed")


def run_release(args):
    if args.publish:
        require_committed_inputs()
        head = git("rev-parse", "HEAD")
    version = next_version(read(WEB / "latest.json")["version"], args.bump)
    print("Building", version, flush=True)
    artifacts = build(version, early_bank_8us=args.early_bank_8us)
    if args.publish:
        require_committed_inputs()
        if head != git("rev-parse", "HEAD"):
            raise ValueError("Source commit changed during build")
    release = stage(artifacts, WEB, version, early_bank_8us=args.early_bank_8us)
    print("Web driver ready:", release["filename"], release["sha256"])
    if args.publish:
        git("add", "-A", "--", "web/static/firmware")
        git("commit", "--only", "-m", f"Publish HE36 {version}", "--", "web/static/firmware")
        git("push", "origin", "main")


if __name__ == "__main__":
    main()
