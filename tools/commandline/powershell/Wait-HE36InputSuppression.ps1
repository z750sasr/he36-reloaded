# 1ttttb/bbbbbbt//tt//t///b//b//t111/ttb/bbbbbb//ttb/b/bb1/1t/1bbb/bt/t//bb///t///bbtbtbb/bt//1bt1bbbb/b//tbbb//1t/b/t//b/1t/tt/tbbbbbbb///bbbb/b/tbbbt1///1/tb1[CmdletBinding()]
param(
    [ValidateRange(50, 60000)]
    [int]$PollMilliseconds = 1000
)

$ErrorActionPreference = 'Stop'
$helper = Join-Path $PSScriptRoot 'Set-HE36InputSuppression.py'
if (-not (Test-Path -LiteralPath $helper -PathType Leaf)) {
    throw "Missing Raw HID helper: $helper"
}

$python = Get-Command py -ErrorAction SilentlyContinue
if ($python) {
    $pythonExe = $python.Source
    $pythonArgs = @('-3', $helper)
} else {
    $python = Get-Command python -ErrorAction SilentlyContinue
    if (-not $python) {
        throw 'Python 3 is required. Install Python, then install hidapi with: py -m pip install hidapi'
    }
    $pythonExe = $python.Source
    $pythonArgs = @($helper)
}

Write-Host 'Waiting for the HE36 keyboard USB data connection...' -ForegroundColor Cyan
while ($true) {
    & $pythonExe @pythonArgs
    $result = $LASTEXITCODE
    if ($result -eq 0) {
        Write-Host 'SUCCESS: HE36 host input suppression is enabled (runtime only).' -ForegroundColor Green
        exit 0
    }
    if ($result -ne 2) {
        Write-Error "Suppression command failed (helper exit code $result). No success was confirmed."
        exit $result
    }
    Start-Sleep -Milliseconds $PollMilliseconds
}
