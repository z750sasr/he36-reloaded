[CmdletBinding()]
param()

$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$python = Get-Command py.exe -ErrorAction Stop
$pythonBase = (& $python.Source -3.14 -c "import sys; print(sys.base_prefix)").Trim()
$env:HE36_TCL_ROOT = Join-Path (Split-Path $pythonBase -Parent) "tcl"
if (-not (Test-Path -LiteralPath $env:HE36_TCL_ROOT)) {
    $env:HE36_TCL_ROOT = Join-Path $pythonBase "tcl"
}
if (-not (Test-Path -LiteralPath $env:HE36_TCL_ROOT)) {
    $env:HE36_TCL_ROOT = "C:/Python314/tcl"
}
if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $env:HE36_TCL_ROOT)) {
    throw "Python 3.14 Tcl/Tk data not found. Set up Python 3.14, then install requirements-build.txt."
}

& $python.Source -3.14 -m pip install --user -r (Join-Path $root "requirements-build.txt")
if ($LASTEXITCODE -ne 0) { throw "Could not install the pinned build requirements." }

& $python.Source -3.14 -m PyInstaller --noconfirm --clean (Join-Path $root "HE36ProfileSwitcher.spec")
if ($LASTEXITCODE -ne 0) { throw "PyInstaller failed with exit code $LASTEXITCODE." }

$exe = Join-Path $root "dist/HE36ProfileSwitcher.exe"
if (-not (Test-Path -LiteralPath $exe)) { throw "Build completed without producing $exe." }
Write-Host "Built $exe"
Write-Host "Double-click to start. Right-click the notification-area icon and choose Configure profiles..."
