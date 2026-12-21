<#
.SYNOPSIS
    Build and run the host unit tests.

.DESCRIPTION
    The testable part of the firmware (clock planning, CRC-32, mailbox record
    handling) is plain C. It is compiled for the host with the Zig C compiler
    that ships as a Python wheel, so the suite needs no RISC-V emulator, no
    cross toolchain and no hardware.
#>
[CmdletBinding()]
param(
    [string]$Python = "python",
    [string]$BuildDir = "build-tests",
    [string]$LibhmkDir,
    [string]$TinyUsbDir,
    [string]$FoundationApp
)

$ErrorActionPreference = "Continue"
$root = Split-Path -Parent $PSScriptRoot
$libhmk = if ($LibhmkDir) { (Resolve-Path -LiteralPath $LibhmkDir).ProviderPath } else {
    [System.IO.Path]::GetFullPath((Join-Path $root "../libhmk"))
}

$previousTestLib = $env:HE36_TEST_LIBHMK
Push-Location $root
try {
    $env:HE36_TEST_LIBHMK = $libhmk
    & $Python -m unittest discover -s tests -p "test_*.py"
    if ($LASTEXITCODE -ne 0) { throw "Python host tests failed" }

    New-Item -ItemType Directory -Force -Path $BuildDir | Out-Null
    $exe = Join-Path $BuildDir "he36_tests.exe"

    $ccArgs = @(
        "-m", "ziglang", "cc", "-std=c11", "-O1", "-g",
        "-Wall", "-Wextra", "-Werror", "-Wundef", "-Wshadow",
        "-Iplatform/ch32v305/include",
        "-Ibsp/he36/include",
        "-Isrc/usb",
        "-Isrc/app",
        "-DHE36_SETTINGS_TEST_BACKEND=1",
        "-Itests/libhmk_host",
        "-I$libhmk/include",
        "-Iport/libhmk/include",
        "platform/ch32v305/clock_plan.c",
        "tests/test_adc_timing.c",
        "tests/test_adc_sequence.c",
        "tests/test_adc_transaction.c",
        "bsp/he36/sensor_map.c",
        "bsp/he36/led_encode.c",
        "bsp/he36/led_map.c",
        "port/libhmk/led_config.c",
        "tests/test_led.c",
        "tests/test_led_config.c",
        "platform/ch32v305/crc32.c",
        "platform/ch32v305/store.c",
        "platform/ch32v305/mailbox.c",
        "src/usb/usb_watch.c",
        "src/app/he36_keydiag.c",
        "src/app/he36_keylogic.c",
        "tests/test_main.c",
        "tests/test_libc_min.c",
        "tests/test_clock_plan.c",
        "tests/test_crc32.c",
        "tests/test_mailbox.c",
        "tests/test_sensor_map.c",
        "tests/test_usb_watch.c",
        "tests/test_keydiag.c",
        "tests/test_keylogic.c",
        "port/libhmk/wear_leveling_ram.c",
        "tests/test_libhmk_ram_store.c",
        "tests/test_flash_blank.c",
        "tests/fake_store_flash.c",
        "tests/test_store_fake_flash.c",
        "platform/ch32v305/settings_journal.c",
        "tests/test_settings_journal.c",
        "-o", $exe
    )
    & $Python @ccArgs
    if ($LASTEXITCODE -ne 0) { throw "host test build failed with $LASTEXITCODE" }

    & $exe
    if ($LASTEXITCODE -ne 0) { throw "host tests failed with $LASTEXITCODE" }

    $tickExe = Join-Path $BuildDir "he36_tick_tests.exe"
    & $Python -m ziglang cc -std=c11 -O2 -Wall -Wextra -Werror `
        -Iplatform/ch32v305/include tests/test_tick.c -o $tickExe
    if ($LASTEXITCODE -ne 0) { throw "tick test build failed" }
    & $tickExe
    if ($LASTEXITCODE -ne 0) { throw "tick tests failed" }

    $usbPerfExe = Join-Path $BuildDir "he36_usb_perf_tests.exe"
    & $Python -m ziglang cc -std=c11 -O1 -Wall -Wextra -Werror -Wundef -Wshadow `
        -DHE36_USB_PERF_TEST_CLOCK=1 -Iplatform/ch32v305/include `
        platform/ch32v305/usb_perf.c tests/test_usb_perf.c -o $usbPerfExe
    if ($LASTEXITCODE -ne 0) { throw "USB performance diagnostics test build failed" }
    & $usbPerfExe
    if ($LASTEXITCODE -ne 0) { throw "USB performance diagnostics tests failed" }

    $sensorPollExe = Join-Path $BuildDir "he36_sensor_poll_tests.exe"
    & $Python -m ziglang cc -std=c11 -O1 -g -Wall -Wextra -Werror -Wundef -Wshadow `
        -DHE36_FAST_SCAN=1 -DHE36_SCAN_DIAGNOSTICS=1 -DHE36_RGB_EFFECTS=1 `
        -Itests/sensor_poll_stubs -Iplatform/ch32v305/include -Ibsp/he36/include -Itests `
        bsp/he36/sensor.c bsp/he36/sensor_map.c tests/test_sensor_poll.c `
        tests/test_sensor_poll_main.c -o $sensorPollExe
    if ($LASTEXITCODE -ne 0) { throw "sensor poll retry test build failed" }
    & $sensorPollExe
    if ($LASTEXITCODE -ne 0) { throw "sensor poll retry tests failed" }

    $timerSensorPollExe = Join-Path $BuildDir "he36_sensor_poll_timer_tests.exe"
    & $Python -m ziglang cc -std=c11 -O1 -g -Wall -Wextra -Werror -Wundef -Wshadow `
        -DHE36_FAST_SCAN=1 -DHE36_SCAN_DIAGNOSTICS=1 -DHE36_RGB_EFFECTS=1 `
        -DHE36_ADC_TIMER_TRIGGERED=1 `
        -Itests/sensor_poll_stubs -Iplatform/ch32v305/include -Ibsp/he36/include -Itests `
        bsp/he36/sensor.c bsp/he36/sensor_map.c tests/test_sensor_poll.c `
        tests/test_sensor_poll_main.c -o $timerSensorPollExe
    if ($LASTEXITCODE -ne 0) { throw "timer-triggered sensor poll test build failed" }
    & $timerSensorPollExe
    if ($LASTEXITCODE -ne 0) { throw "timer-triggered sensor poll tests failed" }

    foreach ($selection in "irq", "irq_early", "irq_early_long") {
        $irqSensorPollExe = Join-Path $BuildDir "he36_sensor_poll_${selection}_tests.exe"
        $earlyFlags = @()
        if ($selection -ne "irq") { $earlyFlags += "-DHE36_ADC_EARLY_BANK_SELECT=1" }
        if ($selection -eq "irq_early_long") { $earlyFlags += "-DHE36_ADC_LONG_SETTLE=1" }
        & $Python -m ziglang cc -std=c11 -O1 -g -Wall -Wextra -Werror -Wundef -Wshadow `
            -DHE36_FAST_SCAN=1 -DHE36_SCAN_DIAGNOSTICS=1 -DHE36_RGB_EFFECTS=1 `
            -DHE36_ADC_TIMER_TRIGGERED=1 -DHE36_ADC_DMA_IRQ_SCAN=1 @earlyFlags `
            -Itests/sensor_poll_stubs -Iplatform/ch32v305/include -Ibsp/he36/include -Itests `
            bsp/he36/sensor.c bsp/he36/sensor_map.c tests/test_sensor_poll.c `
            tests/test_sensor_poll_main.c -o $irqSensorPollExe
        if ($LASTEXITCODE -ne 0) { throw "DMA interrupt sensor ($selection) test build failed" }
        & $irqSensorPollExe
        if ($LASTEXITCODE -ne 0) { throw "DMA interrupt sensor ($selection) tests failed" }
    }

    $recoveryExe = Join-Path $BuildDir "he36_recovery_tests.exe"
    & $Python -m ziglang cc -std=c11 -O1 -Wall -Wextra -Werror `
        -Iplatform/ch32v305/include tests/test_foundation_update.c `
        platform/ch32v305/crc32.c -o $recoveryExe
    if ($LASTEXITCODE -ne 0) { throw "foundation recovery test build failed" }
    if ($FoundationApp) { & $recoveryExe $FoundationApp } else { & $recoveryExe }
    if ($LASTEXITCODE -ne 0) { throw "foundation recovery tests failed" }

    $rgbExe = Join-Path $BuildDir "he36_rgb_effects_tests.exe"
    & $Python -m ziglang cc -std=gnu11 -mno-ms-bitfields -O1 -Wall -Wextra -Werror -DHE36_LIBHMK=1 -DHE36_RGB_EFFECTS=1 `
        -DHE36_FAST_SCAN=1 -DHE36_PERSISTENT_SETTINGS=1 -DHE36_SETTINGS_TEST_BACKEND=1 `
        -Iplatform/ch32v305/include -Ibsp/he36/include -Iport/libhmk/include `
        "-I$libhmk/include" tests/test_rgb_effects.c bsp/he36/led_map.c `
        port/libhmk/led_config.c port/libhmk/rgb_effects.c port/libhmk/rgb_install.c `
        port/libhmk/settings.c port/libhmk/wear_leveling_ram.c "$libhmk/src/eeconfig.c" `
        "$libhmk/src/layout.c" `
        platform/ch32v305/settings_journal.c platform/ch32v305/crc32.c -o $rgbExe
    if ($LASTEXITCODE -ne 0) { throw "RGB effects test build failed" }
    & $rgbExe
    if ($LASTEXITCODE -ne 0) { throw "RGB effects tests failed" }

    $rgb30Exe = Join-Path $BuildDir "he36_rgb_smooth_tests.exe"
    & $Python -m ziglang cc -std=gnu11 -mno-ms-bitfields -O1 -Wall -Wextra -Werror -DHE36_LIBHMK=1 -DHE36_RGB_EFFECTS=1 `
        -DHE36_RGB_SMOOTH_30FPS=1 -DHE36_RGB_LIGHTBAR_60FPS=1 -DHE36_CALIBRATION_FLASH_WRITES=1 -DHE36_ADC_DMA_IRQ_SCAN=1 -DHE36_COMPAT_STAGE=5 -DHE36_RGB_BRIGHTNESS_EXPERIMENT=1 -DHE36_PER_KEY_CALIBRATION=1 `
        -DHE36_FAST_SCAN=1 -DHE36_PERSISTENT_SETTINGS=1 -DHE36_SETTINGS_TEST_BACKEND=1 `
        -Iplatform/ch32v305/include -Ibsp/he36/include -Iport/libhmk/include `
        "-I$libhmk/include" tests/test_rgb_effects.c bsp/he36/led_map.c `
        port/libhmk/led_config.c port/libhmk/rgb_effects.c port/libhmk/rgb_install.c `
        port/libhmk/settings.c port/libhmk/wear_leveling_ram.c "$libhmk/src/eeconfig.c" `
        "$libhmk/src/layout.c" platform/ch32v305/settings_journal.c platform/ch32v305/crc32.c -o $rgb30Exe
    if ($LASTEXITCODE -ne 0) { throw "RGB-P1 render test build failed" }
    & $rgb30Exe
    if ($LASTEXITCODE -ne 0) { throw "RGB-P1 render tests failed" }

    $rgb30Exe = Join-Path $BuildDir "he36_rgb_seven_tests.exe"
    & $Python -m ziglang cc -std=gnu11 -DHE36_SEVEN_PROFILES=1 port/libhmk/profile_cache.c -mno-ms-bitfields -O1 -Wall -Wextra -Werror -DHE36_LIBHMK=1 -DHE36_RGB_EFFECTS=1 `
        -DHE36_RGB_SMOOTH_30FPS=1 -DHE36_RGB_LIGHTBAR_60FPS=1 -DHE36_CALIBRATION_FLASH_WRITES=1 -DHE36_ADC_DMA_IRQ_SCAN=1 -DHE36_COMPAT_STAGE=5 -DHE36_RGB_BRIGHTNESS_EXPERIMENT=1 -DHE36_PER_KEY_CALIBRATION=1 `
        -DHE36_FAST_SCAN=1 -DHE36_PERSISTENT_SETTINGS=1 -DHE36_SETTINGS_TEST_BACKEND=1 `
        -Iplatform/ch32v305/include -Ibsp/he36/include -Iport/libhmk/include `
        "-I$libhmk/include" tests/test_rgb_effects.c bsp/he36/led_map.c `
        port/libhmk/led_config.c port/libhmk/rgb_effects.c port/libhmk/rgb_install.c `
        port/libhmk/settings.c port/libhmk/wear_leveling_ram.c "$libhmk/src/eeconfig.c" `
        "$libhmk/src/layout.c" platform/ch32v305/settings_journal.c platform/ch32v305/crc32.c -o $rgb30Exe
    if ($LASTEXITCODE -ne 0) { throw "RGB-P1 render test build failed" }
    & $rgb30Exe
    if ($LASTEXITCODE -ne 0) { throw "RGB-P1 render tests failed" }

    $rgbTransportExe = Join-Path $BuildDir "he36_rgb_transport_tests.exe"
    & $Python -m ziglang cc -std=c11 -O1 -Wall -Wextra -Werror -DHE36_RGB_SMOOTH_30FPS=1 `
        -Iplatform/ch32v305/include -Ibsp/he36/include `
        tests/test_led_transport.c bsp/he36/led_encode.c -o $rgbTransportExe
    if ($LASTEXITCODE -ne 0) { throw "RGB-P1 transport test build failed" }
    & $rgbTransportExe
    if ($LASTEXITCODE -ne 0) { throw "RGB-P1 transport tests failed" }

    $rgbBrightnessExe = Join-Path $BuildDir "he36_rgb_brightness_tests.exe"
    & $Python -m ziglang cc -std=c11 -O1 -Wall -Wextra -Werror `
        -DHE36_RGB_SMOOTH_30FPS=1 -DHE36_COMPAT_STAGE=4 -DHE36_RGB_BRIGHTNESS_EXPERIMENT=1 `
        -Iplatform/ch32v305/include -Ibsp/he36/include `
        tests/test_led_transport.c bsp/he36/led_encode.c -o $rgbBrightnessExe
    if ($LASTEXITCODE -ne 0) { throw "RGB brightness test build failed" }
    & $rgbBrightnessExe
    if ($LASTEXITCODE -ne 0) { throw "RGB brightness tests failed" }

    $rgbRecoveryExe = Join-Path $BuildDir "he36_rgb_recovery_tests.exe"
    & $Python -m ziglang cc -std=c11 -O1 -Wall -Wextra -Werror `
        -DHE36_RGB_SMOOTH_30FPS=1 -DHE36_RGB_TRANSPORT_RECOVERY=1 -DHE36_COMPAT_STAGE=4 -DHE36_RGB_BRIGHTNESS_EXPERIMENT=1 `
        -Iplatform/ch32v305/include -Ibsp/he36/include `
        tests/test_led_transport.c bsp/he36/led_encode.c -o $rgbRecoveryExe
    if ($LASTEXITCODE -ne 0) { throw "RGB recovery test build failed" }
    & $rgbRecoveryExe
    if ($LASTEXITCODE -ne 0) { throw "RGB recovery tests failed" }

    $inputExe = Join-Path $BuildDir "he36_input_ownership_tests.exe"
    $tinyusb = if ($TinyUsbDir) { Join-Path (Resolve-Path -LiteralPath $TinyUsbDir).ProviderPath "src" } else {
        Join-Path $root "../he36_reloaded-deps/tinyusb/src"
    }
    & $Python -m ziglang cc -std=gnu11 -mno-ms-bitfields -O1 -Wall -Wextra -Werror -Wno-unused-parameter `
        -DHE36_LIBHMK=1 -DHE36_RGB_EFFECTS=1 -DHE36_FOUNDATION_APP=1 `
        -DBOARD_USB_FS=1 -DBOARD_USB_HS=1 -DCFG_TUSB_MCU=OPT_MCU_CH32V307 -Iport/libhmk/include -Isrc/usb `
        -Iplatform/ch32v305/include -Ibsp/he36/include `
        "-I$libhmk/include" "-I$tinyusb" tests/test_input_ownership.c `
        "$libhmk/src/layout.c" "$libhmk/src/hid.c" "$libhmk/src/keycodes.c" `
        "$libhmk/src/advanced_keys.c" "$libhmk/src/deferred_actions.c" `
        "$libhmk/src/matrix.c" "$libhmk/src/xinput.c" -o $inputExe
    if ($LASTEXITCODE -ne 0) { throw "input ownership test build failed" }
    & $inputExe
    if ($LASTEXITCODE -ne 0) { throw "input ownership tests failed with $LASTEXITCODE" }

    $inputExe = Join-Path $BuildDir "he36_input_seven_tests.exe"
    & $Python -m ziglang cc -std=gnu11 -DHE36_SEVEN_PROFILES=1 -DHE36_PERSISTENT_SETTINGS=1 -DHE36_USB_RELIABLE_KEYBOARD=1 -DHE36_USB_KEYBOARD_TRANSITION_QUEUE=1 port/libhmk/profile_cache.c "$libhmk/src/eeconfig.c" -mno-ms-bitfields -O1 -Wall -Wextra -Werror -Wno-unused-parameter `
        -DHE36_LIBHMK=1 -DHE36_RGB_EFFECTS=1 -DHE36_FOUNDATION_APP=1 `
        -DBOARD_USB_FS=1 -DBOARD_USB_HS=1 -DCFG_TUSB_MCU=OPT_MCU_CH32V307 -Iport/libhmk/include -Isrc/usb `
        -Iplatform/ch32v305/include -Ibsp/he36/include `
        "-I$libhmk/include" "-I$tinyusb" tests/test_input_ownership.c `
        "$libhmk/src/layout.c" "$libhmk/src/hid.c" "$libhmk/src/keycodes.c" `
        "$libhmk/src/advanced_keys.c" "$libhmk/src/deferred_actions.c" `
        "$libhmk/src/matrix.c" "$libhmk/src/xinput.c" -o $inputExe
    if ($LASTEXITCODE -ne 0) { throw "input ownership test build failed" }
    & $inputExe
    if ($LASTEXITCODE -ne 0) { throw "input ownership tests failed with $LASTEXITCODE" }

    $usbKeyboardExe = Join-Path $BuildDir "he36_usb_keyboard_transport_tests.exe"
    & $Python -m ziglang cc -std=gnu11 -mno-ms-bitfields -O1 -Wall -Wextra -Werror -Wno-unused-parameter `
        -DHE36_LIBHMK=1 -DHE36_RGB_EFFECTS=1 -DHE36_FOUNDATION_APP=1 -DHE36_USB_RELIABLE_KEYBOARD=1 `
        -DBOARD_USB_FS=1 -DBOARD_USB_HS=1 -DCFG_TUSB_MCU=OPT_MCU_CH32V307 -Iport/libhmk/include -Isrc/usb `
        -Iplatform/ch32v305/include -Ibsp/he36/include "-I$libhmk/include" "-I$tinyusb" `
        tests/test_usb_keyboard_transport.c "$libhmk/src/hid.c" "$libhmk/src/keycodes.c" -o $usbKeyboardExe
    if ($LASTEXITCODE -ne 0) { throw "USB-P1 keyboard test build failed" }
    & $usbKeyboardExe
    if ($LASTEXITCODE -ne 0) { throw "USB-P1 keyboard tests failed" }

    $usbQueueExe = Join-Path $BuildDir "he36_usb_keyboard_queue_tests.exe"
    & $Python -m ziglang cc -std=gnu11 -mno-ms-bitfields -O1 -Wall -Wextra -Werror -Wno-unused-parameter `
        -DHE36_LIBHMK=1 -DHE36_RGB_EFFECTS=1 -DHE36_FOUNDATION_APP=1 -DHE36_USB_RELIABLE_KEYBOARD=1 `
        -DHE36_USB_KEYBOARD_TRANSITION_QUEUE=1 -DHE36_TRANSPORT_DIAGNOSTICS=1 -DHE36_USB_STATUS_PAGES=1 -DHE36_USB_REMOTE_WAKEUP=1 -DHE36_COMPAT_STAGE=2 `
        -DBOARD_USB_FS=1 -DBOARD_USB_HS=1 -DCFG_TUSB_MCU=OPT_MCU_CH32V307 -Iport/libhmk/include -Isrc/usb `
        -Iplatform/ch32v305/include -Ibsp/he36/include "-I$libhmk/include" "-I$tinyusb" `
        tests/test_usb_keyboard_transport.c "$libhmk/src/hid.c" "$libhmk/src/keycodes.c" "$libhmk/src/deferred_actions.c" "$libhmk/src/advanced_keys.c" -o $usbQueueExe
    if ($LASTEXITCODE -ne 0) { throw "USB-P2 keyboard queue test build failed" }
    & $usbQueueExe
    if ($LASTEXITCODE -ne 0) { throw "USB-P2 keyboard queue tests failed" }

    $usbRearmExe = Join-Path $BuildDir "he36_usb_keyboard_rearm_tests.exe"
    & $Python -m ziglang cc -std=gnu11 -mno-ms-bitfields -O1 -Wall -Wextra -Werror -Wno-unused-parameter `
        -DHE36_LIBHMK=1 -DHE36_RGB_EFFECTS=1 -DHE36_FOUNDATION_APP=1 -DHE36_USB_RELIABLE_KEYBOARD=1 `
        -DHE36_USB_KEYBOARD_TRANSITION_QUEUE=1 -DHE36_USB_STATUS_PAGES=1 -DHE36_USB_REMOTE_WAKEUP=1 -DHE36_COMPAT_STAGE=2 `
        -DHE36_PER_KEY_CALIBRATION=1 -DHE36_USB_KEYBOARD_FAST_REARM=1 -DHE36_USB_KEYBOARD_EARLY_DISPATCH=1 `
        -DBOARD_USB_FS=1 -DBOARD_USB_HS=1 -DCFG_TUSB_MCU=OPT_MCU_CH32V307 -Iport/libhmk/include -Isrc/usb `
        -Iplatform/ch32v305/include -Ibsp/he36/include "-I$libhmk/include" "-I$tinyusb" `
        tests/test_usb_keyboard_transport.c "$libhmk/src/hid.c" "$libhmk/src/keycodes.c" "$libhmk/src/deferred_actions.c" "$libhmk/src/advanced_keys.c" -o $usbRearmExe
    if ($LASTEXITCODE -ne 0) { throw "USB fast rearm test build failed" }
    & $usbRearmExe
    if ($LASTEXITCODE -ne 0) { throw "USB fast rearm tests failed" }

    $wakeExe = Join-Path $BuildDir "he36_usb_wake_tests.exe"
    & $Python -m ziglang cc -std=gnu11 -mno-ms-bitfields -O1 -Wall -Wextra -Werror `
        -DHE36_LIBHMK=1 -DHE36_RGB_EFFECTS=1 -DHE36_USB_REMOTE_WAKEUP=1 -DHE36_USB_RELIABLE_KEYBOARD=1 `
        -DHE36_USB_KEYBOARD_TRANSITION_QUEUE=1 -DHE36_FOUNDATION_APP=1 `
        -DBOARD_USB_FS=1 -DBOARD_USB_HS=1 -DCFG_TUSB_MCU=OPT_MCU_CH32V307 `
        -Isrc/usb -Iport/libhmk/include -Iplatform/ch32v305/include -Ibsp/he36/include `
        "-I$libhmk/include" "-I$tinyusb" tests/test_usb_power.c src/usb/usb_session.c src/usb/usb_watch.c -o $wakeExe
    if ($LASTEXITCODE -ne 0) { throw "USB wake session test build failed" }
    & $wakeExe
    if ($LASTEXITCODE -ne 0) { throw "USB wake session tests failed" }

    $calibrationExe = Join-Path $BuildDir "he36_calibration_tests.exe"
    & $Python -m ziglang cc -std=c11 -O2 -Wall -Wextra -Werror -DHE36_CAL_TEST=1 `
        -DHE36_LIBHMK=1 -DHE36_RGB_EFFECTS=1 -Iplatform/ch32v305/include `
        -Ibsp/he36/include -Iport/libhmk/include "-I$libhmk/include" `
        tests/test_calibration.c port/libhmk/calibration.c `
        platform/ch32v305/calibration_journal.c platform/ch32v305/crc32.c -o $calibrationExe
    if ($LASTEXITCODE -ne 0) { throw "adaptive calibration test build failed" }
    & $calibrationExe
    if ($LASTEXITCODE -ne 0) { throw "adaptive calibration tests failed" }

    $flashExe = Join-Path $BuildDir "he36_flash_tests.exe"
    $flashArgs = @(
        "-m", "ziglang", "cc", "-std=c11", "-O1", "-g",
        "-Wall", "-Wextra", "-Werror", "-Wundef", "-Wshadow",
        "-DHE36_FLASH_TEST_BACKEND=1",
        "-Iplatform/ch32v305/include",
        "-Itests",
        "platform/ch32v305/flash.c",
        "tests/fake_flash_controller.c",
        "tests/test_flash_controller.c",
        "tests/test_flash_main.c",
        "-o", $flashExe
    )
    & $Python @flashArgs
    if ($LASTEXITCODE -ne 0) { throw "flash controller host test build failed with $LASTEXITCODE" }

    & $flashExe
    if ($LASTEXITCODE -ne 0) { throw "flash controller host tests failed with $LASTEXITCODE" }
} finally {
    $env:HE36_TEST_LIBHMK = $previousTestLib
    Pop-Location
}
