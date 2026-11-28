<#
.SYNOPSIS
    Historical keyboard restore entry point — disabled pending a reviewed recovery plan.

.DESCRIPTION
    This wrapper intentionally performs no device operation. The retained backup
    images and earlier restore procedure are not an approved, image-specific
    recovery plan. Do not use -Force to bypass this block. A future recovery tool
    requires a reviewed plan and separate exact-action authorization in the
    current session.
#>
[CmdletBinding()]
param(
    [string]$Backup = "backup\he36_kbd-flashed-lighting-fix.bin",
    [string]$ExpectSha256 = "E1C93B3D5B90C8933D4ED4F7826CE07B1F801EF608895072E97D9E563E5CE510",
    [switch]$Force,
    [string]$OpenOcd = "C:\tools\wch-openocd\bin\openocd.exe",
    [string]$Cfg = "C:\tools\wch-openocd\bin\wch-riscv.cfg"
)

Write-Error "BLOCKED: restore_kbd.ps1 is disabled; no image was read or sent to a device. See docs/RECOVERY.md for current restrictions."
exit 3
