# HE36 Reloaded

The factory firmware was overwritten during the original investigation, and there was no usable stock image to restore. We wanted to get that HE36 typing again. The project grew into an independent firmware for the 36-key Hall-effect board and a way to update it through USB after the first installation.

## Getting the keyboard back

We started at the board. The firmware had to select one of three Hall-sensor banks, read twelve ADC channels in the correct order, and turn those readings into USB keyboard reports. Once typing worked, we brought up the per-key LEDs and the separate five-segment lightbar. The [sensor notes](docs/SENSORS.md) and [bring-up journal](docs/PROGRESS.md) record what the bench tests established and where earlier attempts failed.

The libhmk port gave us remapping, actuation, Rapid Trigger, advanced keys, and macros. We added five profiles, per-key calibration thresholds, mouse movement bindings, adjustable USB polling, and a temporary input-suppression control for testing sensitive settings. Each profile keeps its own keymap and lighting. **Save to keyboard** commits the current configuration to the flash journal.

## Making updates possible without the probe

The original workflow needed a WCH-LinkE every time. We split the firmware into a reset stub, an application in fast flash, and a resident USB recovery program in slow flash. Recovery accepts the application image from the configurator, verifies its CRC, and commits it. Recovery revision 0x0102 can restart the keyboard after verification.

This path has been exercised on the physical board. The LinkE installed the resident recovery and verified it by readback. A later USB-only upload installed the profile-cycle fix, and Windows detected the normal keyboard again after the recovery restart. See the [Foundation notes](foundation/README.md) for the image layout and the [flashing guide](docs/FLASHING.md) for first installation.

The animated lighting code also runs from slow flash. The application carries a copy that it installs and verifies on startup. The keyboard can show custom colors on its Fn layers, an animated preset on its base layer, and an optional travel-sensitive overlay. The lightbar has its own effect, brightness, and speed, including an intermediate 1.5 setting for compatible configurators.

## What the tuning taught us

One bug only became clear after reading the live profile and Hall data. A single F1 stroke could cross one profile's actuation point, switch profiles, and cross the next profile's higher actuation point before the key came back up. Profile Cycle now waits for the switch to return near rest before it can advance again. The host regression test covers the full `0 → 1 → 2 → 3 → 4 → 0` loop with the troublesome threshold changes.

Scan rate and USB polling are measured separately. The scanner processes each fresh DMA bank once. Two ADC passes per bank would yield about 8,333 full scans per second before firmware overhead. The actual rate, ADC stability under different switches, and USB report cadence still need bench measurements. The [performance notes](docs/PERFORMANCE.md) and [USB notes](docs/USB.md) explain how those measurements differ.

## Build the application

The tested build uses Windows PowerShell, Python with CMake, Ninja and Zig, Git, and the xPack RISC-V GNU toolchain. Run these commands from the firmware checkout.

    python -m pip install cmake ninja ziglang
    git clone https://github.com/peppapighs/libhmk.git ../libhmk
    git -C ../libhmk checkout 1d2b2e2101fa4509700a24152d33335ddfda8240
    $he36Patch = (Resolve-Path external/libhmk.patch).Path
    git -C ../libhmk apply --check $he36Patch
    git -C ../libhmk apply $he36Patch
    git clone https://github.com/hathach/tinyusb.git ../he36_reloaded-deps/tinyusb
    git -C ../he36_reloaded-deps/tinyusb checkout 3af1bec1a9161ee8dec29487831f7ac7ade9e189
    $env:RISCV_TOOLCHAIN_BIN = 'C:/path/to/xpack-riscv-none-elf-gcc/bin'
    ./tools/build.ps1 -Foundation -RgbEffects -BuildDir build-foundation

Use clean dependency checkouts when applying the patch. Full version pins and dependency notices are in [deps.lock](deps.lock) and [external](external/README.md).

The build produces build-foundation/artifacts/he36_hmk.bin for USB Recovery. The artifacts directory also contains the separate resident recovery binary, the reset stub, a manifest with SHA-256 hashes, and the ELF memory report. Run ./tools/test.ps1 from the repository root to run the host tests separately.

For an HE36 with Foundation recovery already installed, enter USB Recovery from the configurator and choose he36_hmk.bin. Wait for **Firmware verified**, then use **Restart keyboard** when recovery offers it. The [Foundation guide](foundation/README.md) covers commissioning and earlier recovery revisions.

## Where to read next

- [Progress journal](docs/PROGRESS.md) for the chronological bench notes
- [Memory map](docs/MEMORY_MAP.md) for flash, settings, and SRAM placement
- [Windows HE36 Profile Switcher](tools/profile-switcher/README.md) for process-based automatic profile selection
- [Writing RGB effects in C](foundation/RGB_EFFECTS.md) for the renderer and presets
- [Licences and attribution](docs/LICENSES.md) for this tree and its dependencies
