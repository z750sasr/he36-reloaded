# HE36 input-suppression watcher

`Wait-HE36InputSuppression.ps1` waits for the HE36 **USB data interface**, sends the existing Raw HID `0x9C` command to enable host input suppression, and exits with a success message only after the firmware confirms the enabled state.

The command sets the firmware's volatile runtime flag only. It does not write settings or flash, and suppression is lost on restart. Hall scanning and WebHID configuration remain available while host keyboard/mouse/media/gamepad reports are suppressed.

## Requirements

- Windows PowerShell 5.1 or PowerShell 7.
- Python 3 and the Python `hidapi` package (`py -m pip install hidapi`). The script does not install packages automatically.
- Keyboard connected to the computer over USB **data** and running HE36 RGB-effects firmware with command `0x9C`.

The WCH-LinkE is not a Raw HID transport. If the keyboard only has 5 V power and the LinkE attached, there is no USB data interface for this command; connect the keyboard's USB data cable to the computer as well.

## Run

From this folder:

```powershell
.\Wait-HE36InputSuppression.ps1
```

Optional poll interval:

```powershell
.\Wait-HE36InputSuppression.ps1 -PollMilliseconds 500
```

The watcher exits `0` on firmware-confirmed success. If a matching HE36 vendor HID interface appears but the command is rejected, times out, or returns an unexpected state, it exits with an error rather than claiming success. Ctrl+C stops the wait.
