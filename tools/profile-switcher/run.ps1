[CmdletBinding()]
param(
    [ValidateSet("start", "configure", "once", "uninstall")]
    [string]$Action = "start"
)

$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$app = Join-Path $root "he36_profile_switcher.py"
$exe = Join-Path $root "dist/HE36ProfileSwitcher.exe"
$hasExe = Test-Path -LiteralPath $exe
if ($hasExe) {
    $app = $exe
    $pythonw = $null
    $python = $null
} else {
    $pythonw = (Get-Command pythonw.exe -ErrorAction Stop).Source
    $python = Join-Path (Split-Path $pythonw -Parent) "python.exe"
}
$startup = [Environment]::GetFolderPath("Startup")
$linkPath = Join-Path $startup "HE36 Profile Switcher.lnk"

switch ($Action) {
    "configure" {
        if ($hasExe) {
            Start-Process -FilePath $exe -ArgumentList "--configure"
        } else {
            & $python $app --configure
            exit $LASTEXITCODE
        }
    }
    "once" {
        & $python $app --once
        exit $LASTEXITCODE
    }
    "uninstall" {
        if (Test-Path -LiteralPath $linkPath) { Remove-Item -LiteralPath $linkPath }
        Get-CimInstance Win32_Process |
            Where-Object { ($hasExe -and $_.ExecutablePath -eq $exe) -or (-not $hasExe -and $_.ExecutablePath -eq $pythonw -and $_.CommandLine -like "*$app*") } |
            ForEach-Object { Stop-Process -Id $_.ProcessId -Force }
        Write-Host "Removed the startup shortcut. The app configuration was kept at $env:APPDATA\HE36ProfileSwitcher."
        exit 0
    }
    "start" {
        if (-not $hasExe -and -not (Test-Path -LiteralPath (Join-Path $root "requirements.txt"))) {
            throw "The profile switcher requirements file is missing."
        }
        if (-not $hasExe) {
            & $python -c "import hid, psutil, pystray, PIL" 2>$null
            if ($LASTEXITCODE -ne 0) {
                Write-Host "Installing the pinned Python packages..."
                & $python -m pip install --user -r (Join-Path $root "requirements.txt")
                if ($LASTEXITCODE -ne 0) { throw "Could not install the profile switcher's Python packages." }
            }
        }
        if (-not (Test-Path -LiteralPath $linkPath)) {
            $shell = New-Object -ComObject WScript.Shell
            $shortcut = $shell.CreateShortcut($linkPath)
            $shortcut.TargetPath = if ($hasExe) { $exe } else { $pythonw }
            $shortcut.Arguments = if ($hasExe) { "" } else { '"' + $app + '"' }
            $shortcut.WorkingDirectory = $root
            $shortcut.Description = "Switch HE36 profiles for running applications"
            $shortcut.Save()
            Write-Host "Added HE36 Profile Switcher to your Windows Startup folder."
        }
        $alreadyRunning = Get-CimInstance Win32_Process |
            Where-Object { ($hasExe -and $_.ExecutablePath -eq $exe) -or (-not $hasExe -and $_.ExecutablePath -eq $pythonw -and $_.CommandLine -like "*$app*") } |
            Select-Object -First 1
        if ($alreadyRunning) {
            Write-Host "HE36 Profile Switcher is already running (PID $($alreadyRunning.ProcessId))."
            exit 0
        }
        if ($hasExe) {
            Start-Process -FilePath $exe -WorkingDirectory $root
        } else {
            Start-Process -FilePath $pythonw -ArgumentList ('"' + $app + '"') -WorkingDirectory $root
        }
        Write-Host "Started in the background. Right-click its notification-area icon and choose Configure profiles..."
    }
}
