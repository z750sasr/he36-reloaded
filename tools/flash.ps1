<#
.SYNOPSIS
    Write an HE36 image to flash through a WCH-LinkE.

.DESCRIPTION
    Historical write wrapper. It can modify device flash and is not a generic
    deployment workflow or authorization mechanism. Any future use requires an
    independently reviewed image-specific plan and exact current-session
    authorization. Historical read/start recipes and tools are retired; no
    generic device readback, start, or recovery workflow is approved.

    This script's image-integrity checks are limited guardrails; direct loaders
    can bypass them. Probe-named images and audited archived probe hashes are
    refused, but this does not establish safety or authorize a device operation.
    Read docs/FLASHING.md and docs/RECOVERY.md for current restrictions.

.PARAMETER Image
    Binary to write. Defaults to build/artifacts/he36_kbd.bin, the keyboard
    image; pass -Image build/artifacts/he36_firmware.bin for the Phase 1
    bring-up image.

.PARAMETER ExpectedSha256
    Required SHA-256 digest of the exact image bytes. This guards against
    accidental image substitution; it is not operator authorization.

.PARAMETER Speed
    SDI clock in kHz. 6000 is the verified value on this board.

.PARAMETER ShowLog
    Print the complete openocd log instead of the summary lines only.

.EXAMPLE
    ./tools/flash.ps1 -ExpectedSha256 <64-hex-digits>
    ./tools/flash.ps1 -Image build/artifacts/he36_firmware.bin -ExpectedSha256 <64-hex-digits>
#>
[CmdletBinding()]
param(
    [string]$Image = "build/artifacts/he36_kbd.bin",
    [string]$ExpectedSha256,
    [int]$Speed = 6000,
    [switch]$SkipRun,
    [switch]$ShowLog,
    [string]$OpenOcd = "C:\tools\wch-openocd\bin\openocd.exe",
    [string]$Cfg = "C:\tools\wch-openocd\bin\wch-riscv.cfg"
)

$ErrorActionPreference = "Continue"
$root = Split-Path -Parent $PSScriptRoot
$image = if ([System.IO.Path]::IsPathRooted($Image)) { $Image } else { Join-Path $root $Image }

if (-not (Test-Path $image)) { throw "image not found: $image" }

# Deny by both name and hash: a stale destructive binary can survive in an old
# build directory or be renamed. This exact legacy artifact was identified in
# the Phase 7 audit (see docs/VALIDATION_REPORT.md).
$probeName = [System.IO.Path]::GetFileName($image)
$bytes = [System.IO.File]::ReadAllBytes($image)
$sha256 = [System.Security.Cryptography.SHA256]::Create()
try {
    $sha = [BitConverter]::ToString($sha256.ComputeHash($bytes)).Replace("-", "")
} finally {
    $sha256.Dispose()
}
$legacyProbeSha256 = @(
    # Hash in the earlier Phase 7 notes (the archived artifact differs).
    "B65AEBCC74307849486EB22FAF11FA7895C51AB9D02D4A564AC8C089ECD18D0D",
    # Actual 4,136-byte stale writer found in historical build directories.
    "7A2BED4BFFDF5CA74366097903466082B97E98C75FF9CB5A530AF4E39E2F295D"
)
if ($probeName -match 'flashprobe' -or $sha -in $legacyProbeSha256) {
    throw "refusing quarantined persistence probe image '$image'; see docs/VALIDATION_REPORT.md"
}
if ([string]::IsNullOrWhiteSpace($ExpectedSha256) -or
    $ExpectedSha256 -notmatch '^[0-9A-Fa-f]{64}$') {
    throw "-ExpectedSha256 must provide the exact 64-digit image digest; this is not operator authorization"
}
if ($sha -ne $ExpectedSha256.ToUpperInvariant()) {
    throw "refusing image SHA-256 $sha; it does not match -ExpectedSha256"
}
if (-not (Test-Path $OpenOcd)) { throw "openocd not found: $OpenOcd (see docs/FLASHING.md)" }
if (-not (Test-Path $Cfg)) { throw "openocd config not found: $Cfg" }

# OpenOCD reads an immutable temporary copy of the exact bytes whose digest
# was checked above, preventing replacement of the source between check and use.
$tmpImage = Join-Path ([System.IO.Path]::GetTempPath()) ("he36-image-{0}.bin" -f [guid]::NewGuid().ToString("N"))
[System.IO.File]::WriteAllBytes($tmpImage, $bytes)
$imageForCfg = $tmpImage.Replace("\", "/")

$cmds = @(
    "init",
    "reset halt",
    "sleep 200",
    "set he36_rc [catch {flash write_image erase $imageForCfg 0x00000000 bin} he36_err]",
    'puts "HE36_WRITE rc=$he36_rc err=$he36_err"'
)
if (-not $SkipRun) {
    # Everything below is best effort, and it must never hide the write result
    # printed above: a second `reset halt` on this board can wedge the
    # WCH-LinkE's SDI interface until the board is power-cycled, so the image may
    # have been written correctly even when this stage fails.
    #
    # The image begins with `j handle_reset`, so 0x08000000 is a valid entry
    # point even though the vector table itself is not at the start of flash.
    # Resume is often rejected (dmstatus=0x00000c82); a rejected resume leaves
    # the core halted, which is harmless and needs a power cycle instead.
    $cmds += @(
        'set he36_rst [catch {reset halt} he36_rst_err]',
        'puts "HE36_RESET rc=$he36_rst err=$he36_rst_err"',
        'set he36_pc [catch {reg pc 0x08000000} he36_pc_err]',
        'puts "HE36_PC rc=$he36_pc err=$he36_pc_err"',
        'set he36_run [catch {resume} he36_run_err]',
        'puts "HE36_RUN rc=$he36_run err=$he36_run_err"'
    )
}
$cmds += 'shutdown'

$tmp = Join-Path ([System.IO.Path]::GetTempPath()) ("he36-flash-{0}.cfg" -f [guid]::NewGuid().ToString("N"))
Set-Content -Path $tmp -Value ($cmds -join "`n") -Encoding ASCII

try {
    $out = & $OpenOcd -s (Split-Path -Parent $Cfg) -f (Split-Path -Leaf $Cfg) -c "adapter speed $Speed" -f $tmp 2>&1 |
        ForEach-Object { $s = "$_"; if ($ShowLog) { Write-Host $s }; $s }
} finally {
    Remove-Item $tmp -ErrorAction SilentlyContinue
    Remove-Item $tmpImage -ErrorAction SilentlyContinue
}

$write = ($out | Where-Object { $_ -match "^HE36_WRITE " }) | Select-Object -Last 1
Write-Host ("image    {0} ({1} bytes)" -f $image, $bytes.Length)
if (-not $write -or $write -notmatch "rc=0") {
    Write-Host "FAILED"
    Write-Host ("  flash write failed: {0}" -f $write)
    Write-Host "See docs/RECOVERY.md. Nothing else was changed."
    exit 1
}
Write-Host "write    ok"
$run = ($out | Where-Object { $_ -match "^HE36_RUN " }) | Select-Object -Last 1
if ($SkipRun) {
    Write-Host "run      skipped (-SkipRun); the target is halted"
} elseif ($run -and $run -match "rc=0") {
    Write-Host "run      start accepted (reset halt, pc 0x08000000, resume)"
} else {
    Write-Host "run      resume REJECTED: power-cycle the board to start the image"
}
$rst = ($out | Where-Object { $_ -match "^HE36_RESET " }) | Select-Object -Last 1
if ($rst -and $rst -notmatch "rc=0") {
    Write-Host "link     lost at the post-write reset; the write above still stands"
    Write-Host "         power-cycle the board, then verify (docs/FLASHING.md)"
}
Write-Host "verify   programmer write/start status is not boot or functional evidence; no generic readback workflow is approved"
Write-Host "         (run it in a fresh session, right after a power cycle)"
exit 0
