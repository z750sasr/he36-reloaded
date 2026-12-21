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

.PARAMETER OptimizeForSpeed
    Compile firmware and USB objects with -O2 instead of the default -Os.

.PARAMETER RawOnlyScan
    Skip BSP filtering and baseline maintenance while retaining raw samples.

.PARAMETER AdcDmaIrqScan
    Advance one-shot TIM4 ADC transactions from the DMA1 channel 1 interrupt.

.PARAMETER AdcEarlyBankSelect
    Experimental IRQ-only bank switch before copying the previous samples.

.PARAMETER AdcLongSettle
    Apply an 8 us minimum in the early-bank application before the 2 us guard.

.PARAMETER InterleavedAdcPolling
    Add bounded scan service points between existing libhmk main-loop tasks.

.PARAMETER ScanDiagnostics
    Expose active tuning and scan counters through raw-HID command 0x9F.

.PARAMETER FixedAdcTuning
    Apply sample code 1 / 12 us without changing saved tuning.

.PARAMETER SkipRgbRenderDiagnostic
    Opt-in diagnostic bypass of the LED configuration/render task.

.PARAMETER BuildScanBenchmark
    Build an additional isolated acquisition-only Foundation image.

.EXAMPLE
    ./tools/build.ps1 -Clean
    ./tools/build.ps1 -DiagUart -BuildDir build-uart
    ./tools/build.ps1 -Hse -BuildDir build-hse
    ./tools/build.ps1 -OptimizeForSpeed -Foundation -RgbEffects -BuildDir build-fast
#>
[CmdletBinding()]
param(
    [switch]$Clean,
    [switch]$DiagUart,
    [switch]$SkipTests,
    [switch]$Hse,
    [switch]$RgbDiagnostic,
    [switch]$OptimizeForSpeed,
    [switch]$EnableLto,
    [switch]$PersistentSettings,
    [switch]$FastScan,
    [switch]$AdcTimerTriggered,
    [switch]$AdcDmaIrqScan,
    [switch]$AdcEarlyBankSelect,
    [switch]$AdcLongSettle,
    [switch]$PerKeyCalibration,
    [switch]$CalibrationFlashWrites,
    [switch]$KeyboardPriority,
    [switch]$KeyboardFastRearm,
    [switch]$KeyboardEarlyDispatch,
    [switch]$ReliableKeyboard,
    [switch]$KeyboardTransitionQueue,
    [switch]$Foundation,
    [switch]$RgbEffects,
    [switch]$RgbSmooth30Fps,
    [switch]$RgbLightbar60Fps,
    [switch]$RgbTransportRecovery,
    [switch]$UsbRemoteWakeup,
    [switch]$RgbBrightnessExperiment,
    [switch]$TransportDiagnostics,
    [switch]$UsbStatusPages,
    [switch]$UsbPerfDiagnostics,
    [ValidateRange(0, 5)][int]$CompatibilityStage = 0,
    [switch]$RawOnlyScan,
    [switch]$InterleavedAdcPolling,
    [switch]$ScanDiagnostics,
    [switch]$DisableDetailedPerfTiming,
    [switch]$DisableScanPollProfiling,
    [switch]$FixedAdcTuning,
    [switch]$SkipRgbRenderDiagnostic,
    [switch]$BuildScanBenchmark,
    [ValidateRange(0, 7)][int]$ScanBenchSampleCode = 1,
    [ValidateRange(1, 500)][int]$ScanBenchSettleUs = 12,
    [ValidateRange(0, 1)][int]$KeyOrder = 1,
    [ValidateRange(0, 1)][int]$BarOrder = 1,
    # Strip brightness in percent (0..100). The strips are the board's largest
    # load: at 0 the LED code still runs and the strips stay dark, which is the
    # control that tells "the firmware wedged" apart from "the supply sagged".
    [ValidateRange(0, 100)][int]$LedLevel = 100,
    [string]$BuildDir = "build",
    [ValidatePattern('^\d+\.\d+\.\d+$')][string]$ReleaseVersion = "0.2.0",
    [string]$LibhmkDir,
    [string]$TinyUsbDir,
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

    if ($Clean -and (Test-Path -LiteralPath $BuildDir)) {
        $cleanDir = (Resolve-Path -LiteralPath $BuildDir).ProviderPath
        $prefix = (Resolve-Path -LiteralPath $root).ProviderPath.TrimEnd('\') + '\'
        if (-not $cleanDir.StartsWith($prefix, [StringComparison]::OrdinalIgnoreCase) -or
            $cleanDir.Substring($prefix.Length) -notmatch '^build(?:-[^\\]+|\\[^\\]+)?$' -or
            $cleanDir.Substring($prefix.Length) -match '^build\\(releases|deps)$' -or
            (Test-Path -LiteralPath (Join-Path $cleanDir 'releases')) -or
            (Test-Path -LiteralPath (Join-Path $cleanDir 'deps')) -or
            ((Get-Item -LiteralPath (Split-Path -Parent $cleanDir)).Attributes -band [IO.FileAttributes]::ReparsePoint) -or
            ((Get-Item -LiteralPath $cleanDir).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Use -BuildDir build/local or a build-* directory for a clean development build."
        }
        Remove-Item -Recurse -Force -LiteralPath $cleanDir -ErrorAction Stop
    }

    $diag = if ($DiagUart) { "ON" } else { "OFF" }
    # Not $hse: PowerShell variable names are case-insensitive, so $hse would
    # collide with the [switch]$Hse parameter above.
    $hseArg = if ($Hse) { "ON" } else { "OFF" }
    $optimizationArg = if ($OptimizeForSpeed) { "ON" } else { "OFF" }
    $persistentArg = if ($Foundation -or $PersistentSettings) { "ON" } else { "OFF" }
    $dependencyOptions = @()
    if ($LibhmkDir) {
        $LibhmkDir = (Resolve-Path -LiteralPath $LibhmkDir -ErrorAction Stop).ProviderPath
        $dependencyOptions += "-DHE36_LIBHMK_DIR=$LibhmkDir"
    }
    if ($TinyUsbDir) {
        $TinyUsbDir = (Resolve-Path -LiteralPath $TinyUsbDir -ErrorAction Stop).ProviderPath
        $dependencyOptions += "-DHE36_TINYUSB_DIR=$TinyUsbDir"
    }
    Invoke-Native -Exe $Python -What "cmake configure" -Arguments (@(
        "-m", "cmake", "-S", ".", "-B", $BuildDir, "-G", "Ninja",
        "--toolchain=cmake/riscv-none-elf.cmake",
        "-DCMAKE_BUILD_TYPE=MinSizeRel",
        "-DHE36_RELEASE_VERSION=$ReleaseVersion",
        "-DCMAKE_MAKE_PROGRAM=$ninja",
        "-DHE36_DIAG_UART=$diag",
        "-DHE36_CLOCK_USE_HSE=$hseArg",
        "-DHE36_LED_LEVEL=$LedLevel",
        "-DHE36_PERSISTENT_SETTINGS=$persistentArg",
        "-DHE36_FAST_SCAN=$(if ($FastScan) { 'ON' } else { 'OFF' })",
        "-DHE36_ADC_TIMER_TRIGGERED=$(if ($AdcTimerTriggered) { 'ON' } else { 'OFF' })",
        "-DHE36_ADC_DMA_IRQ_SCAN=$(if ($AdcDmaIrqScan) { 'ON' } else { 'OFF' })",
        "-DHE36_ADC_EARLY_BANK_SELECT=$(if ($AdcEarlyBankSelect) { 'ON' } else { 'OFF' })",
        "-DHE36_ADC_LONG_SETTLE=$(if ($AdcLongSettle) { 'ON' } else { 'OFF' })",
        "-DHE36_PER_KEY_CALIBRATION=$(if ($PerKeyCalibration) { 'ON' } else { 'OFF' })",
        "-DHE36_CALIBRATION_FLASH_WRITES=$(if ($CalibrationFlashWrites) { 'ON' } else { 'OFF' })",
        "-DHE36_FOUNDATION=$(if ($Foundation) { 'ON' } else { 'OFF' })",
        "-DHE36_USB_STATUS_PAGES=$(if ($UsbStatusPages) { 'ON' } else { 'OFF' })",
        "-DHE36_USB_PERF_DIAGNOSTICS=$(if ($UsbPerfDiagnostics) { 'ON' } else { 'OFF' })",
        "-DHE36_COMPAT_STAGE=$CompatibilityStage",
        "-DHE36_TRANSPORT_DIAGNOSTICS=$(if ($TransportDiagnostics) { 'ON' } else { 'OFF' })",
        "-DHE36_RGB_BRIGHTNESS_EXPERIMENT=$(if ($RgbBrightnessExperiment) { 'ON' } else { 'OFF' })",
        "-DHE36_RGB_SMOOTH_30FPS=$(if ($RgbSmooth30Fps) { 'ON' } else { 'OFF' })",
        "-DHE36_RGB_LIGHTBAR_60FPS=$(if ($RgbLightbar60Fps) { 'ON' } else { 'OFF' })",
        "-DHE36_RGB_TRANSPORT_RECOVERY=$(if ($RgbTransportRecovery) { 'ON' } else { 'OFF' })",
        "-DHE36_USB_REMOTE_WAKEUP=$(if ($UsbRemoteWakeup) { 'ON' } else { 'OFF' })",
        "-DHE36_RGB_EFFECTS=$(if ($RgbEffects) { 'ON' } else { 'OFF' })",
        "-DHE36_USB_KEYBOARD_TRANSITION_QUEUE=$(if ($KeyboardTransitionQueue) { 'ON' } else { 'OFF' })",
        "-DHE36_USB_RELIABLE_KEYBOARD=$(if ($ReliableKeyboard) { 'ON' } else { 'OFF' })",
        "-DHE36_USB_KEYBOARD_PRIORITY=$(if ($KeyboardPriority) { 'ON' } else { 'OFF' })",
        "-DHE36_USB_KEYBOARD_FAST_REARM=$(if ($KeyboardFastRearm) { 'ON' } else { 'OFF' })",
        "-DHE36_USB_KEYBOARD_EARLY_DISPATCH=$(if ($KeyboardEarlyDispatch) { 'ON' } else { 'OFF' })",
        "-DHE36_SENSOR_RAW_ONLY=$(if ($RawOnlyScan) { 'ON' } else { 'OFF' })",
        "-DHE36_ADC_INTERLEAVED_POLLING=$(if ($InterleavedAdcPolling) { 'ON' } else { 'OFF' })",
        "-DHE36_SCAN_DIAGNOSTICS=$(if ($ScanDiagnostics) { 'ON' } else { 'OFF' })",
        "-DHE36_DETAILED_PERF_TIMING=$(if ($DisableDetailedPerfTiming) { 'OFF' } else { 'ON' })",
        "-DHE36_SCAN_POLL_PROFILING=$(if ($DisableScanPollProfiling) { 'OFF' } else { 'ON' })",
        "-DHE36_DIAGNOSTIC_FIXED_ADC_TUNING=$(if ($FixedAdcTuning) { 'ON' } else { 'OFF' })",
        "-DHE36_DIAGNOSTIC_SKIP_RGB_RENDER=$(if ($SkipRgbRenderDiagnostic) { 'ON' } else { 'OFF' })",
        "-DHE36_BUILD_SCAN_BENCHMARK=$(if ($BuildScanBenchmark) { 'ON' } else { 'OFF' })",
        "-DHE36_SCANBENCH_SAMPLE_CODE=$ScanBenchSampleCode",
        "-DHE36_SCANBENCH_SETTLE_US=$ScanBenchSettleUs",
        "-DHE36_RGB_DIAGNOSTIC=$(if ($RgbDiagnostic) { 'ON' } else { 'OFF' })",
        "-DHE36_OPTIMIZE_FOR_SPEED=$optimizationArg",
        "-DHE36_ENABLE_LTO=$(if ($EnableLto) { 'ON' } else { 'OFF' })",
        "-DHE36_LED_KEY_ORDER=$KeyOrder",
        "-DHE36_LED_BAR_ORDER=$BarOrder"
    ) + $dependencyOptions)

    Invoke-Native -Exe $ninja -What "build" -Arguments @("-C", $BuildDir)

    if (-not $SkipTests) {
        $testOptions = @{ Python = $Python; BuildDir = (Join-Path $BuildDir "host-tests") }
        if ($LibhmkDir) { $testOptions.LibhmkDir = $LibhmkDir }
        if ($TinyUsbDir) { $testOptions.TinyUsbDir = $TinyUsbDir }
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
