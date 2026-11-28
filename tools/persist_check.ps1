<#
.SYNOPSIS
    Phase 7 persistence probe is quarantined pending safety fixes.

.DESCRIPTION
    The removed legacy probe could repeat destructive writes when its marker
    was absent, and its report/recovery flow could return success for invalid
    evidence or a failed restore. The target source is now inert; archived
    binaries remain in historical build folders. This wrapper performs no device
    operation. -DryRun only prints that it is blocked.
#>
[CmdletBinding()]
param(
    [string]$ProbeImage = "build\artifacts\he36_flashprobe.bin",
    [switch]$KeepProbe,
    [switch]$DryRun,
    [string]$OpenOcd = "C:\tools\wch-openocd\bin\openocd.exe",
    [string]$Cfg = "C:\tools\wch-openocd\bin\wch-riscv.cfg"
)

if ($DryRun) {
    Write-Host "BLOCKED: Phase 7 persistence probe is quarantined."
    Write-Host "No files, hardware, or flash were changed."
    Write-Host "See docs/VALIDATION_REPORT.md for confirmed findings and gates."
    exit 0
}

Write-Host "BLOCKED: no probe was flashed and no device operation was attempted."
Write-Host "The removed legacy probe had repeat-write and false-success defects."
Write-Host "Keep persistence disabled; see docs/VALIDATION_REPORT.md."
exit 3
