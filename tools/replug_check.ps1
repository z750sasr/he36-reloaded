<#
.SYNOPSIS
    Retired historical USB reconnect acceptance script — disabled.

.DESCRIPTION
    This stub performs no flash, debugger read, reset, unplug/replug, power
    cycle, or host-device monitoring. Historical offline verdict logic is not a
    live test or hardware qualification. See docs/RECOVERY.md and
    docs/FLASHING.md for current restrictions.
#>
[CmdletBinding()]
param(
    [int]$Cycles = 10,
    [string]$Image = "build/artifacts/he36_kbd.bin",
    [string]$ExpectedSha256,
    [int]$SettleSec = 4,
    [int]$WaitSec = 90,
    [switch]$SkipFlash,
    [string]$DeviceId = '*VID_1209&PID_0001*',
    [switch]$TypeConfirmed,
    [switch]$SelfTest
)

Write-Error "BLOCKED: tools/replug_check.ps1 is retired and performs no device operation."
exit 3
