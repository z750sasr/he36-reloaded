# -*- mode: python ; coding: utf-8 -*-
"""Build a portable, single-file HE36 switcher, including Python 3.14 Tcl/Tk."""

from pathlib import Path
import os
import zipfile

from PyInstaller.utils.hooks import collect_submodules

project = Path(SPECPATH)
tcl_root_value = os.environ.get("HE36_TCL_ROOT")
if not tcl_root_value:
    raise SystemExit("Set HE36_TCL_ROOT to the Python installation's tcl directory")
tcl_root = Path(tcl_root_value)

def extract_library(pattern: str, archive_prefix: str, destination: Path) -> None:
    archives = sorted(tcl_root.glob(pattern))
    if not archives:
        raise SystemExit(f"Could not find {pattern} under {tcl_root}")
    destination.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(archives[0]) as archive:
        for item in archive.infolist():
            if not item.filename.startswith(archive_prefix) or item.is_dir():
                continue
            relative = Path(item.filename[len(archive_prefix):])
            if ".." in relative.parts:
                raise SystemExit(f"Unsafe Tcl/Tk archive path: {item.filename}")
            target = destination / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(archive.read(item))


tcl_data = project / "build" / "_tcl_data"
tk_data = project / "build" / "_tk_data"
extract_library("libtcl*.zip", "tcl_library/", tcl_data)
extract_library("libtk*.zip", "tk_library/", tk_data)

datas = []
for root, target in ((tcl_data, "_tcl_data"), (tk_data, "_tk_data")):
    for path in root.rglob("*"):
        if path.is_file():
            datas.append((str(path), str(Path(target) / path.relative_to(root).parent)))

hiddenimports = collect_submodules("hid") + collect_submodules("psutil")

a = Analysis(
    [str(project / "he36_profile_switcher.py")],
    pathex=[str(project)],
    binaries=[],
    datas=datas,
    hiddenimports=hiddenimports,
    hookspath=[],
    hooksconfig={},
    runtime_hooks=[],
    excludes=[],
    noarchive=False,
    optimize=0,
)
pyz = PYZ(a.pure)
exe = EXE(
    pyz,
    a.scripts,
    a.binaries,
    a.datas,
    [],
    name="HE36ProfileSwitcher",
    debug=False,
    bootloader_ignore_signals=False,
    strip=False,
    upx=False,
    icon=str(project / "icon.ico"),
    console=False,
    disable_windowed_traceback=False,
    argv_emulation=False,
    target_arch=None,
    codesign_identity=None,
    entitlements_file=None,
)
