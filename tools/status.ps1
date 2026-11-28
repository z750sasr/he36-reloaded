<#
.SYNOPSIS
    Retired historical status/read/recovery wrapper — disabled.

.DESCRIPTION
    This stub performs no debugger read, reset, resume, or host-device query.
    No generic live-device status or recovery workflow is approved. See
    docs/RECOVERY.md and the exact-action requirements in AGENTS.md.
#>
[CmdletBinding()]
param(
    [switch]$Full,
    [int]$WaitSeconds = 4
)

Write-Error "BLOCKED: tools/status.ps1 is retired and performs no device operation."
exit 3
