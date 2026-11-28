<#
.SYNOPSIS
    Watch the HE36 appear and disappear on the USB tree.

.DESCRIPTION
    This is the only test that needs no debug link, no flashing and no SWD: it
    reads the Windows device tree, so it keeps working in exactly the setup the
    keyboard has to survive - its own cable, its own power, nothing else.

    Each attach and detach is printed with a timestamp, and a failed port
    ("Unknown USB Device (Device Descriptor Request Failed)", the D-036
    signature) is called out when it appears, because that state is otherwise
    indistinguishable from "nothing plugged in" to a human watching for lights.

.PARAMETER Seconds
    Stop after this many seconds. 0 (default) runs until Ctrl+C.

.PARAMETER DeviceId
    PnP instance-id pattern to watch.

.EXAMPLE
    ./tools/usb_watch.ps1
    Plug the keyboard in, pull it, put it back. Every transition is one line.
#>
[CmdletBinding()]
param(
    [string]$DeviceId = '*VID_1209&PID_0001*',
    [int]$Seconds = 0
)

$ErrorActionPreference = 'Continue'

function Get-Transition([bool]$present, [bool]$wasPresent) {
    if ($present -and -not $wasPresent) { return 'attached' }
    if (-not $present -and $wasPresent) { return 'detached' }
    return ''
}

function Find-Keyboard([string]$pattern) {
    @(Get-PnpDevice -PresentOnly | Where-Object { $_.InstanceId -like $pattern })
}

function Find-FailedPort {
    @(Get-PnpDevice -PresentOnly | Where-Object { $_.InstanceId -like '*VID_0000*' })
}

Write-Host 'watching for the keyboard; Ctrl+C to stop'
Write-Host ('pattern  {0}' -f $DeviceId)

# Seed from the current state so the first line is a transition only if one
# happens after the script starts.
$present = (Find-Keyboard $DeviceId).Count -gt 0
$attaches = 0
$detaches = 0
$failedSeen = 0
$started = Get-Date

if ($present) {
    Write-Host ('{0:HH:mm:ss.fff}  already attached' -f (Get-Date))
} else {
    Write-Host ('{0:HH:mm:ss.fff}  not attached' -f (Get-Date))
}

while ($true) {
    Start-Sleep -Milliseconds 400
    $now = Find-Keyboard $DeviceId
    $isPresent = $now.Count -gt 0
    $change = Get-Transition $isPresent $present

    if ($change -eq 'attached') {
        $attaches++
        $node = $now[0]
        Write-Host ('{0:HH:mm:ss.fff}  attached  {1}  {2}' -f (Get-Date), $node.InstanceId, $node.Status)
    } elseif ($change -eq 'detached') {
        $detaches++
        Write-Host ('{0:HH:mm:ss.fff}  detached' -f (Get-Date))
    }
    $present = $isPresent

    $failed = Find-FailedPort
    if ($failed.Count -gt 0 -and $failedSeen -eq 0) {
        $failedSeen++
        Write-Host ('{0:HH:mm:ss.fff}  WARNING  failed port {1}: the device was' -f (Get-Date), $failed[0].InstanceId)
        Write-Host '         seen but never enumerated - do not read this as a dead keyboard'
    }

    if ($Seconds -gt 0 -and ((Get-Date) - $started).TotalSeconds -ge $Seconds) { break }
}

Write-Host ('{0} attach(es), {1} detach(es), {2} failed-port warning(s)' -f $attaches, $detaches, $failedSeen)
if ($attaches -eq 0 -and -not $present) { exit 2 }
exit 0
