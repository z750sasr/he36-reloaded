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
    [string]$FoundationApp
)

$ErrorActionPreference = "Continue"
$root = Split-Path -Parent $PSScriptRoot
$libhmk = [System.IO.Path]::GetFullPath((Join-Path $root "../libhmk"))

Push-Location $root
try {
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
    Pop-Location
}
