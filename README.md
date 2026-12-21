# HE36 Reloaded

[Open the web driver](https://z750sasr.github.io/he36-reloaded/) | [USB Recovery and latest firmware](https://z750sasr.github.io/he36-reloaded/recovery/)

The factory firmware was overwritten during the original investigation, and there was no usable stock image to restore. We wanted to get that HE36 typing again. The project grew into an independent firmware for the 36-key Hall-effect board and a way to update it through USB after the first installation.

## Getting the keyboard back

We started at the board. The firmware had to select one of three Hall-sensor banks, read twelve ADC channels in the correct order, and turn those readings into USB keyboard reports. Once typing worked, we brought up the per-key LEDs and the separate five-segment lightbar. The [sensor notes](docs/SENSORS.md) and [bring-up journal](docs/PROGRESS.md) record what the bench tests established and where earlier attempts failed.

The libhmk port gave us remapping, actuation, Rapid Trigger, advanced keys, and macros. We added seven profiles, per-key calibration thresholds, mouse movement bindings, adjustable USB polling, and a temporary input-suppression control for testing sensitive settings. Each profile keeps its own keymap and lighting. **Save to keyboard** commits the current configuration to the flash journal.

## Making updates possible without the probe

The original workflow needed a WCH-LinkE every time. We split the firmware into a reset stub, an application in fast flash, and a resident USB recovery program in slow flash. Recovery accepts the application image from the configurator, verifies its CRC, and commits it. Recovery revision 0x0102 can restart the keyboard after verification.

This path has been exercised on the physical board. The LinkE installed the resident recovery and verified it by readback. A later USB-only upload installed the profile-cycle fix, and Windows detected the normal keyboard again after the recovery restart. See the [Foundation notes](foundation/README.md) for the image layout and the [flashing guide](docs/FLASHING.md) for first installation.

The animated lighting code also runs from slow flash. The application carries a copy that it installs and verifies on startup. The keyboard can show custom colors on its Fn layers, an animated preset on its base layer, and an optional travel-sensitive overlay. The lightbar has its own effect, brightness, and speed, including an intermediate 1.5 setting for compatible configurators.

## What the tuning taught us

One bug only became clear after reading the live profile and Hall data. A single F1 stroke could cross one profile's actuation point, switch profiles, and cross the next profile's higher actuation point before the key came back up. Profile Cycle now waits for the switch to return near rest before it can advance again. The host regression test covers the full `0 → 1 → 2 → 3 → 4 → 0` loop with the troublesome threshold changes.

Scan rate and USB polling are measured separately. The scanner processes each fresh DMA bank once. Two ADC passes per bank would yield about 8,333 full scans per second before firmware overhead. The actual rate, ADC stability under different switches, and USB report cadence still need bench measurements. The [performance notes](docs/PERFORMANCE.md) and [USB notes](docs/USB.md) explain how those measurements differ.

## Build and publish firmware

Firmware stays at the repository root. The [web driver](web/README.md) lives in `web/`. Both share `web/static/firmware/latest.json`. Only the latest application is offered there. Previous binaries remain in Git history.

Use Windows PowerShell, Git, Python 3.10 or newer and the xPack RISC-V GNU toolchain. Set your toolchain path and run from the repository root.

    python -m pip install cmake ninja ziglang
    $env:RISCV_TOOLCHAIN_BIN = 'C:/path/to/xpack-riscv-none-elf-gcc/bin'
    python tools/release.py

This increments the iteration, fetches the pinned [dependencies](external/README.md) into `build/deps/`, applies the libhmk patch and runs the standard seven-profile Foundation build with host tests and ELF checks. Find the application under `build/releases/NUMBER.VERSION.ITERATION/artifacts/he36_hmk.bin`. Recovery, the reset stub and scanbench stay out of the web bundle.

| Choose one command | Result from 1.0.1 |
| --- | --- |
| `python tools/release.py` | 1.0.2 in the local driver |
| `python tools/release.py --bump version` | 1.1.0 in the local driver |
| `python tools/release.py --bump number` | 2.0.0 in the local driver |
| `python tools/release.py --publish` | Build 1.0.2 and push the release to GitHub Pages |

Each component is decimal, 0 through 255. To publish in one step, commit source changes on `main` first and add `--publish` to your chosen command. It commits only the firmware bundle and pushes local main to origin. The image records the source commit before that bundle commit. GitHub Actions tests the driver, checks the bundle and deploys it. Refocus the recovery tab or use **Check for updates** to see a new release. Flashing always requires user action.

To preview locally, run `bun install --frozen-lockfile` and `bun run dev` from `web/`. To publish a preview you already built from committed source, run these commands from the repository root on main. Running the build command again would advance the iteration.

    git add -A -- web/static/firmware
    git commit --only -m "Publish tested HE36 firmware" -- web/static/firmware
    git push origin main

For experiments use `tools/build.ps1 -BuildDir build/local` with the required flags and dependency paths. This leaves the release manifest alone.

For an HE36 with Foundation recovery already installed, enter USB Recovery from the configurator and choose he36_hmk.bin. Wait for **Firmware verified**, then use **Restart keyboard** when recovery offers it. The [Foundation guide](foundation/README.md) covers commissioning and earlier recovery revisions.

## Where to read next

- [Progress journal](docs/PROGRESS.md) for the chronological bench notes
- [Memory map](docs/MEMORY_MAP.md) for flash, settings, and SRAM placement
- [Windows HE36 Profile Switcher](tools/profile-switcher/README.md) for process-based automatic profile selection
- [Writing RGB effects in C](foundation/RGB_EFFECTS.md) for the renderer and presets
- [Licences and attribution](docs/LICENSES.md) for this tree and its dependencies
