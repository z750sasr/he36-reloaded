<#
.SYNOPSIS
    Configure, build and statically validate the HE36 firmware.

.DESCRIPTION
    Produces build/artifacts/he36_firmware.{elf,bin,hex,map,json} and runs the
    ELF validator, which rejects an image that violates the documented memory
    map. Nothing here touches hardware.

.PARAMETER DiagUart
    Build the USART1 console variant (drives PA9/PA10, unverified on this PCB).

.PARAMETER Hse
    Run the 144 MHz PLL from the 8 MHz crystal (verified present and starting)
    instead of the internal RC oscillator. Falls back to HSI at runtime when the
    crystal does not start.

.EXAMPLE
    ./tools/build.ps1 -Clean
    ./tools/build.ps1 -DiagUart -BuildDir build-uart
    ./tools/build.ps1 -Hse -BuildDir build-hse
#>
[CmdletBinding()]
param(
    [switch]$Clean,
    [switch]$DiagUart,
    [switch]$SkipTests,
    [switch]$Hse,
    [switch]$RgbDiagnostic,
    [switch]$PersistentSettings,
    [switch]$FastScan,
    [switch]$KeyboardPriority,
    [switch]$Foundation,
    [switch]$RgbEffects,
    [ValidateRange(0, 1)][int]$KeyOrder = 1,
    [ValidateRange(0, 1)][int]$BarOrder = 1,
    # Strip brightness in percent (0..100). The strips are the board's largest
    # load: at 0 the LED code still runs and the strips stay dark, which is the
    # control that tells "the firmware wedged" apart from "the supply sagged".
    [ValidateRange(0, 100)][int]$LedLevel = 100,
    [string]$BuildDir = "build",
    [string]$Python = "python"
)

$ErrorActionPreference = "Continue"
$root = Split-Path -Parent $PSScriptRoot

function Invoke-Native {
    param(
        [Parameter(Mandatory = $true)][string]$Exe,
        [Parameter(Mandatory = $true)][string[]]$Arguments,
        [Parameter(Mandatory = $true)][string]$What
    )
    & $Exe @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$What failed with exit code $LASTEXITCODE"
    }
}

Push-Location $root
try {
    # Prefer a ninja on PATH, then the one installed by the pip wheel.
    $ninja = $null
    $cmd = Get-Command ninja -ErrorAction SilentlyContinue
    if ($cmd) { $ninja = $cmd.Source }
    if (-not $ninja) {
        foreach ($scheme in @("nt", "nt_user")) {
            $probe = & $Python -c "import os, sysconfig; print(os.path.join(sysconfig.get_path('scripts', '$scheme'), 'ninja.exe'))"
            if ($probe) { $probe = ($probe | Select-Object -Last 1).Trim() }
            if ($probe -and (Test-Path $probe)) { $ninja = $probe; break }
        }
    }
    if (-not $ninja) {
        throw "ninja not found. Install it with 'pip install ninja' or put ninja on PATH."
    }

    if ($Clean -and (Test-Path $BuildDir)) {
        Remove-Item -Recurse -Force $BuildDir -ErrorAction Stop
    }

    $diag = if ($DiagUart) { "ON" } else { "OFF" }
    # Not $hse: PowerShell variable names are case-insensitive, so $hse would
    # collide with the [switch]$Hse parameter above.
    $hseArg = if ($Hse) { "ON" } else { "OFF" }
    Invoke-Native -Exe $Python -What "cmake configure" -Arguments @(
        "-m", "cmake", "-S", ".", "-B", $BuildDir, "-G", "Ninja",
        "--toolchain=cmake/riscv-none-elf.cmake",
        "-DCMAKE_BUILD_TYPE=MinSizeRel",
        "-DCMAKE_MAKE_PROGRAM=$ninja",
        "-DHE36_DIAG_UART=$diag",
        "-DHE36_CLOCK_USE_HSE=$hseArg",
        "-DHE36_LED_LEVEL=$LedLevel",
        "-DHE36_PERSISTENT_SETTINGS=$(if ($PersistentSettings) { 'ON' } else { 'OFF' })",
        "-DHE36_FAST_SCAN=$(if ($FastScan) { 'ON' } else { 'OFF' })",
        "-DHE36_FOUNDATION=$(if ($Foundation) { 'ON' } else { 'OFF' })",
        "-DHE36_RGB_EFFECTS=$(if ($RgbEffects) { 'ON' } else { 'OFF' })",
        "-DHE36_USB_KEYBOARD_PRIORITY=$(if ($KeyboardPriority) { 'ON' } else { 'OFF' })",
        "-DHE36_RGB_DIAGNOSTIC=$(if ($RgbDiagnostic) { 'ON' } else { 'OFF' })",
        "-DHE36_LED_KEY_ORDER=$KeyOrder",
        "-DHE36_LED_BAR_ORDER=$BarOrder"
    )

    Invoke-Native -Exe $ninja -What "build" -Arguments @("-C", $BuildDir)

    if (-not $SkipTests) {
        $testOptions = @{ Python = $Python }
        if ($Foundation) {
            $testOptions.FoundationApp = Join-Path $BuildDir "artifacts/he36_hmk.bin"
        }
        & (Join-Path $PSScriptRoot "test.ps1") @testOptions
        if ($LASTEXITCODE -ne 0) { throw "host tests failed with $LASTEXITCODE" }
    }

    $artifacts = Join-Path $BuildDir "artifacts"
    Write-Host ""
    Write-Host "artifacts in $artifacts"
    Get-ChildItem $artifacts | Sort-Object Name | ForEach-Object {
        Write-Host ("  {0,-24} {1,10} bytes" -f $_.Name, $_.Length)
    }
    Write-Host ""
    Write-Host "Nothing was flashed. See docs/FLASHING.md before touching hardware."
} finally {
    Pop-Location
}
