<#
.SYNOPSIS
    Validate the initial HE36 Foundation install plan, or program it with -Program.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidatePattern('^wchlink://[0-9a-fA-F]+$')]
    [string]$Probe,
    [string]$BuildDir = "build-foundation",
    [switch]$Program
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$artifacts = Join-Path (Join-Path $root $BuildDir) "artifacts"
# The reviewed extended-range LinkE tool stays in the commissioned location;
# BuildDir selects only a package and never a different programmer binary.
$tool = Join-Path $root "build-foundation/linke/target/release/ch32rv.exe"
$manifest = ConvertFrom-Json -InputObject (Get-Content -Raw -LiteralPath (Join-Path $artifacts "he36_foundation.json"))

# The WCH stub writes a contiguous span per invocation. Use one BIN per
# call, recovery first, so it is in place before replacing the reset page.
$layout = @(
    @{ File = "he36_recovery.bin";   Start = 0x08020000; Limit = 0x10000 },
    @{ File = "he36_reset_stub.bin"; Start = 0x08000000; Limit = 256 },
    @{ File = "he36_hmk.bin";        Start = 0x08000100; Limit = 0x1DE00 },
    @{ File = "he36_app_commit.bin"; Start = 0x0801DF00; Limit = 256 }
)

if ($manifest.Count -ne $layout.Count) { throw "Unexpected foundation manifest." }
foreach ($span in $layout) {
    $entry = @($manifest | Where-Object { $_.file -ceq $span.File })
    if ($entry.Count -ne 1 -or [Convert]::ToInt32($entry[0].start.Substring(2), 16) -ne $span.Start) {
        throw ("Unexpected address for " + $span.File)
    }
    $image = Get-Item -LiteralPath (Join-Path $artifacts $span.File)
    $hash = (Get-FileHash -LiteralPath $image.FullName -Algorithm SHA256).Hash
    if ($image.Length -le 0 -or $image.Length -gt $span.Limit -or
        $image.Length -ne $entry[0].size -or $hash -ne $entry[0].sha256) {
        throw ("Invalid size or hash for " + $span.File)
    }
    Write-Output ("0x{0:X8}  {1,-24}  {2,6} bytes  {3}" -f $span.Start, $span.File, $image.Length, $hash)
}

if (!$Program) { return }
if (!(Test-Path -LiteralPath $tool -PathType Leaf)) { throw "Run python foundation/prepare_linke.py first." }
foreach ($span in $layout) {
    $image = Join-Path $artifacts $span.File
    $address = "0x{0:X8}" -f $span.Start
    & $tool flash $image --probe $Probe --chip CH32V305RBT6 --format bin --at $address --erase sector --verify readback --reset none
    if ($LASTEXITCODE -ne 0) { throw ("Sector programming or readback failed for " + $span.File) }
}
