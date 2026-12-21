# HE36 Profile Switcher

A ready-to-run Windows executable is available at [`dist/HE36ProfileSwitcher.exe`](dist/HE36ProfileSwitcher.exe). Double-click it to start five-second background monitoring. Its tray icon appears in the notification area near the clock (possibly under the `^` hidden-icons button). Right-click the icon and choose **Configure profiles...** to open the rule editor, or **Exit** to stop. You can also open the editor with `HE36ProfileSwitcher.exe --configure`. Build from source with `./build.ps1` (Python 3.14 and the pinned packages in `requirements-build.txt`).

This utility checks running process names every five seconds and selects the mapped HE36 profile. When no configured application is running, it switches back to the configured default (Profile 1 by default).

The seven-profile source supports Profiles 1 through 7 and sends zero-based indices 0 through 6. Rebuild older local executables to expose the two extra slots. Four- and five-profile firmware will reject slots beyond their supported range. The tool uses HMK raw HID command `0x08` to read the active profile and HE36 command `0x9D` to switch only when needed. Profile changes are runtime-only; the tool never sends the separate **Save to keyboard** command. The local `build-keyboard-priority` artifact has command `0x9D` but supports only four profiles and is not confirmed installed on the keyboard. The app will report `0x9D` as unsupported on firmware that lacks it. The command is included in the pinned libhmk patch; stock HE36 firmware does not support it.

## Setup

From PowerShell in this folder:

```powershell
.\run.ps1 start
```

The launcher installs pinned Python dependencies if needed, creates a shortcut in the current user's Startup folder, and starts the app without a console window. It does not require administrator privileges. The default config is created at `%APPDATA%\HE36ProfileSwitcher\config.json`.

Open the rule editor by right-clicking the tray icon and selecting **Configure profiles...**, running `HE36ProfileSwitcher.exe --configure`, or using:

```powershell
.\run.ps1 configure
```

Add exact executable names such as `game.exe` and choose a profile. Matching is case-insensitive. If more than one mapped app is running, the first rule wins; **Move up** and **Move down** set priority. When every mapped app exits, the default profile is selected. Rules are re-read each five-second cycle.

`config.example.json` shows the file format. Profile values in the configuration and UI range from 1 to 7. The tool converts them to firmware's zero-based profile indexes. `device` identifies the vendor HID collection and should only be changed if the device's descriptors have changed. There is no main taskbar window while monitoring; use the notification-area icon to configure or exit. You can pin the executable to the taskbar as a launch shortcut if you prefer.

## Commands

```powershell
.\run.ps1 start       # install/start in background and enable sign-in startup
.\run.ps1 configure   # edit default profile and process rules
.\run.ps1 once        # run one real process/HID check in the current console
.\run.ps1 uninstall   # remove startup shortcut and stop the background process
```

For a non-writing logic check, run:

```powershell
python .\he36_profile_switcher.py --once --dry-run
```

The app log is `%LOCALAPPDATA%\HE36ProfileSwitcher\profile-switcher.log`. If no matching keyboard interface is connected, it waits and retries. If multiple matching vendor interfaces exist, it refuses to guess. Choose **Exit** from the tray menu or run `./run.ps1 uninstall` to stop monitoring; uninstall also removes the startup shortcut.

## Safety and verification

This utility does not read sensor or keypress data, inspect window titles, or write settings to nonvolatile storage. It reads the active profile and writes a new profile selection only when needed. A configuration error keeps the last valid rules in memory.

The included tests fake HID responses and validate config parsing, process priority, response framing, device disambiguation, Profile 5 index encoding, and the absence of a settings-save command. Tests are offline; they do not verify connection or behavior on a physical keyboard. No device was accessed while developing this tool.
