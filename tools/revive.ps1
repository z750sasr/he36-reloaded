<#
.SYNOPSIS
    Retired historical debugger recovery wrapper — disabled.

.DESCRIPTION
    This stub performs no debugger connection, reset, PC write, or resume.
    No generic live-device recovery workflow is approved. See docs/RECOVERY.md
    and the exact-action requirements in AGENTS.md.
#>
[CmdletBinding()]
param(
    [int]$Speed = 6000,
    [string]$OpenOcd = "C:\tools\wch-openocd\bin\openocd.exe",
    [string]$Cfg = "C:\tools\wch-openocd\bin\wch-riscv.cfg"
)

Write-Error "BLOCKED: tools/revive.ps1 is retired and performs no device operation."
exit 3
