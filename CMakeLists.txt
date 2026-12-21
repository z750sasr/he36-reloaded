cmake_minimum_required(VERSION 3.25)
set(HE36_RELEASE_VERSION "0.2.0" CACHE STRING "Release number.version.iteration")
project(he36_reloaded VERSION ${HE36_RELEASE_VERSION} LANGUAGES C ASM)

if(NOT CMAKE_TOOLCHAIN_FILE)
    message(FATAL_ERROR
        "This is a cross-compiled firmware project. Configure with "
        "-DCMAKE_TOOLCHAIN_FILE=cmake/riscv-none-elf.cmake")
endif()

set(HE36_DIAG_UART OFF CACHE BOOL
    "Build the USART1 console. PA9/PA10 are unverified on the HE36, so this drives real pins.")
set(HE36_SYSCLK_HZ "144000000" CACHE STRING "Requested SYSCLK in Hz")
set(HE36_CLOCK_USE_HSE OFF CACHE BOOL
    "Run the PLL from HSE instead of the verified HSI shipping path. Experimental on this board; enable only after measuring the crystal and validating the resulting image on hardware.")
set(HE36_USB48M_FROM_PHY ON CACHE BOOL
    "Clock the USB controllers from the USBHS PHY PLL (vendor sequence). OFF takes 48 MHz from PLLCLK/3 instead; the two are the only clocking options that exist, and which one this board accepts is measured, not assumed")
set(HE36_CLOCK_HSE_HZ "8000000" CACHE STRING "Crystal frequency in Hz (used when HE36_CLOCK_USE_HSE=ON)")
set(HE36_LED_LEVEL "100" CACHE STRING
    "Strip brightness in percent, 0..100. The strips are this board's largest load, and the debug link's 3V3 pin is not sized for them, so a low level is the lever that keeps a marginal supply up during bring-up")

option(HE36_PERSISTENT_SETTINGS "Enable the experimental HE36 settings journal" OFF)
option(HE36_FAST_SCAN "Build the experimental high-rate Hall scanner for libhmk" OFF)
option(HE36_ADC_TIMER_TRIGGERED "Trigger settled ADC sequences from TIM4 CC4 at a clock-derived rate" OFF)
option(HE36_ADC_EARLY_BANK_SELECT "Experiment with selecting the next bank before copying frozen ADC samples" OFF)
option(HE36_ADC_LONG_SETTLE "Give early-selected banks at least 8 us before the normal guard" OFF)
option(HE36_ADC_DMA_IRQ_SCAN "Service finite TIM4 ADC transactions from DMA1 channel 1 IRQ" OFF)
option(HE36_USB_RELIABLE_KEYBOARD "Completion-aware HE36 keyboard report transport" OFF)
option(HE36_USB_KEYBOARD_TRANSITION_QUEUE "Queue logical keyboard report transitions" OFF)
option(HE36_USB_KEYBOARD_PRIORITY "Process USB completions before the keyboard scan" OFF)
option(HE36_USB_KEYBOARD_FAST_REARM "Rearm a queued keyboard report after TinyUSB dispatch" OFF)
option(HE36_USB_KEYBOARD_EARLY_DISPATCH "Dispatch one pending USB event before layout" OFF)
if(HE36_USB_KEYBOARD_EARLY_DISPATCH AND NOT HE36_USB_KEYBOARD_FAST_REARM)
    message(FATAL_ERROR "Early USB dispatch requires fast keyboard rearm")
endif()
option(HE36_FOUNDATION "Build a relocated application and slow-flash recovery image" OFF)
option(HE36_USB_STATUS_PAGES "Expose detailed read-only USB status" OFF)
option(HE36_USB_REMOTE_WAKEUP "Enable hardware-timed USB remote wake in he36_hmk" OFF)
set(HE36_COMPAT_STAGE 0 CACHE STRING "Ordered HID and lighting compatibility stage, 0..5")
if(NOT HE36_COMPAT_STAGE MATCHES "^[0-5]$")
    message(FATAL_ERROR "HE36_COMPAT_STAGE must be 0 through 5")
endif()
option(HE36_TRANSPORT_DIAGNOSTICS "Expose read-only ADC, RGB and USB counters" OFF)
option(HE36_USB_PERF_DIAGNOSTICS "Measure existing keyboard report delivery timing" OFF)
option(HE36_RGB_BRIGHTNESS_EXPERIMENT "Allow temporary RGB peak limits" OFF)
if(HE36_COMPAT_STAGE GREATER_EQUAL 3 AND NOT HE36_RGB_BRIGHTNESS_EXPERIMENT)
    message(FATAL_ERROR "The lighting compatibility stages require the existing RGB output limiter")
endif()
option(HE36_RGB_SMOOTH_30FPS "Render Foundation RGB at a scheduled 30 FPS" OFF)
option(HE36_RGB_LIGHTBAR_60FPS "Schedule lightbar animations at 60 FPS" OFF)
option(HE36_RGB_TRANSPORT_RECOVERY "Bound and recover stalled RGB transports" OFF)
if(HE36_RGB_TRANSPORT_RECOVERY AND NOT HE36_RGB_SMOOTH_30FPS)
    message(FATAL_ERROR "Transport recovery requires smooth RGB")
endif()
if(HE36_RGB_LIGHTBAR_60FPS AND NOT HE36_RGB_SMOOTH_30FPS)
    message(FATAL_ERROR "HE36_RGB_LIGHTBAR_60FPS requires HE36_RGB_SMOOTH_30FPS")
endif()
option(HE36_RGB_EFFECTS "Install and run Foundation RGB effects from slow flash" OFF)
option(HE36_SENSOR_RAW_ONLY "Skip BSP filtering and baseline updates while preserving the scan block layout" OFF)
option(HE36_ADC_INTERLEAVED_POLLING "Add ADC scan service points between existing libhmk tasks" OFF)
option(HE36_SCAN_DIAGNOSTICS "Expose ADC boundary and scan-poll counters over raw HID 0x9F" OFF)
option(HE36_SCAN_POLL_PROFILING "Profile software scan polls and the maximum service gap" ON)
option(HE36_DETAILED_PERF_TIMING "Collect optional ADC and foreground phase timing" ON)
option(HE36_DIAGNOSTIC_FIXED_ADC_TUNING "Use diagnostic sample-code 1 / 12 us without changing saved tuning" OFF)
option(HE36_DIAGNOSTIC_SKIP_RGB_RENDER "Skip LED configuration/render task for an isolated diagnostic run" OFF)
option(HE36_BUILD_SCAN_BENCHMARK "Build a separate tight-loop acquisition-only Foundation image" OFF)
set(HE36_SCANBENCH_SAMPLE_CODE 1 CACHE STRING "Scanbench ADC sample-time code")
set(HE36_SCANBENCH_SETTLE_US 12 CACHE STRING "Scanbench bank settling time in microseconds")
if(HE36_TRANSPORT_DIAGNOSTICS AND (NOT HE36_SCAN_DIAGNOSTICS OR
    NOT HE36_USB_KEYBOARD_TRANSITION_QUEUE OR NOT HE36_RGB_SMOOTH_30FPS))
    message(FATAL_ERROR "Transport diagnostics requires scan diagnostics, USB-P2 and 30 FPS RGB")
endif()
if(HE36_RGB_BRIGHTNESS_EXPERIMENT AND (NOT HE36_RGB_SMOOTH_30FPS OR HE36_RGB_DIAGNOSTIC))
    message(FATAL_ERROR "RGB brightness experiment requires normal 30 FPS RGB")
endif()
if(HE36_RGB_SMOOTH_30FPS AND NOT HE36_RGB_EFFECTS)
    message(FATAL_ERROR "HE36_RGB_SMOOTH_30FPS requires HE36_RGB_EFFECTS")
endif()
if(HE36_RGB_EFFECTS AND NOT HE36_FOUNDATION)
    message(FATAL_ERROR "HE36_RGB_EFFECTS requires HE36_FOUNDATION")
endif()
if(HE36_FOUNDATION)
    # Foundation must keep its persistent settings journal, while scan speed
    # and main-loop ordering remain independently opt-in for conservative
    # recovery builds.
    set(HE36_PERSISTENT_SETTINGS ON)
endif()
if(HE36_ADC_TIMER_TRIGGERED AND (NOT HE36_FOUNDATION OR NOT HE36_FAST_SCAN))
    message(FATAL_ERROR "HE36_ADC_TIMER_TRIGGERED requires HE36_FOUNDATION and HE36_FAST_SCAN")
endif()
if(HE36_ADC_EARLY_BANK_SELECT AND NOT HE36_ADC_DMA_IRQ_SCAN)
    message(FATAL_ERROR "HE36_ADC_EARLY_BANK_SELECT requires HE36_ADC_DMA_IRQ_SCAN")
endif()
if(HE36_ADC_LONG_SETTLE AND NOT HE36_ADC_EARLY_BANK_SELECT)
    message(FATAL_ERROR "HE36_ADC_LONG_SETTLE requires HE36_ADC_EARLY_BANK_SELECT")
endif()
if(HE36_ADC_DMA_IRQ_SCAN AND (NOT HE36_ADC_TIMER_TRIGGERED OR
        NOT HE36_RGB_EFFECTS OR NOT HE36_SCAN_DIAGNOSTICS))
    message(FATAL_ERROR "HE36_ADC_DMA_IRQ_SCAN requires HE36_ADC_TIMER_TRIGGERED, HE36_RGB_EFFECTS and HE36_SCAN_DIAGNOSTICS")
endif()
foreach(_diag_option HE36_SENSOR_RAW_ONLY HE36_ADC_INTERLEAVED_POLLING
        HE36_SCAN_DIAGNOSTICS HE36_DIAGNOSTIC_FIXED_ADC_TUNING
        HE36_DIAGNOSTIC_SKIP_RGB_RENDER HE36_BUILD_SCAN_BENCHMARK)
    if(${_diag_option} AND NOT HE36_FOUNDATION)
        message(FATAL_ERROR "${_diag_option} requires HE36_FOUNDATION")
    endif()
endforeach()
if(HE36_DIAGNOSTIC_SKIP_RGB_RENDER AND NOT HE36_RGB_EFFECTS)
    message(FATAL_ERROR "HE36_DIAGNOSTIC_SKIP_RGB_RENDER requires HE36_RGB_EFFECTS")
endif()

set(HE36_RGB_DIAGNOSTIC OFF CACHE BOOL "libhmk RGB diagnostic sequence, 500 ms per step")
option(HE36_PER_KEY_CALIBRATION "Enable guarded physical-key calibration" OFF)
option(HE36_CALIBRATION_FLASH_WRITES "Enable qualified fast-flash calibration commits" OFF)
if(HE36_USB_REMOTE_WAKEUP AND (NOT HE36_PER_KEY_CALIBRATION OR
    NOT HE36_USB_KEYBOARD_TRANSITION_QUEUE OR HE36_COMPAT_STAGE LESS 1))
    message(FATAL_ERROR "Remote wake requires calibrated input and completion-aware USB protocol tracking")
endif()
if(HE36_PER_KEY_CALIBRATION AND NOT HE36_ADC_DMA_IRQ_SCAN)
    message(FATAL_ERROR "HE36_PER_KEY_CALIBRATION requires the Foundation IRQ scanner")
endif()
if(HE36_CALIBRATION_FLASH_WRITES AND NOT HE36_PER_KEY_CALIBRATION)
    message(FATAL_ERROR "HE36_CALIBRATION_FLASH_WRITES requires HE36_PER_KEY_CALIBRATION")
endif()
option(HE36_ENABLE_LTO "Enable app-only GCC link time optimization" OFF)
option(HE36_OPTIMIZE_FOR_SPEED "Use -O2 instead of the default -Os for firmware and USB objects" OFF)
if(HE36_OPTIMIZE_FOR_SPEED)
    set(_he36_optimization_flag -O2)
else()
    set(_he36_optimization_flag -Os)
endif()
set(HE36_LED_KEY_ORDER "1" CACHE STRING "Key order: 0 RGB, 1 GRB")
set(HE36_LED_BAR_ORDER "1" CACHE STRING "Bar order: 0 RGB, 1 GRB")
if(NOT HE36_LED_LEVEL MATCHES "^[0-9]+$" OR HE36_LED_LEVEL GREATER 100)
    message(FATAL_ERROR "HE36_LED_LEVEL must be 0..100")
endif()
foreach(_order HE36_LED_KEY_ORDER HE36_LED_BAR_ORDER)
    if(NOT "${${_order}}" MATCHES "^[01]$")
        message(FATAL_ERROR "${_order} must be 0 (RGB) or 1 (GRB)")
    endif()
endforeach()

find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)

# ---------------------------------------------------------------- metadata --
find_package(Git QUIET)
set(HE36_GIT_SHA "unknown")
set(HE36_GIT_DIRTY 0)
if(GIT_FOUND)
    execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --short=8 HEAD
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        RESULT_VARIABLE _git_rc OUTPUT_VARIABLE _git_sha OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET)
    if(_git_rc EQUAL 0)
        set(HE36_GIT_SHA "${_git_sha}")
        execute_process(COMMAND "${GIT_EXECUTABLE}" status --porcelain
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            RESULT_VARIABLE _st_rc OUTPUT_VARIABLE _st_out ERROR_QUIET)
        if(NOT _st_out STREQUAL "")
            set(HE36_GIT_DIRTY 1)
        endif()
    endif()
endif()

# Build timestamp. Overridable so two builds of the same tree can be compared
# byte for byte: set HE36_BUILD_TIME, or the usual SOURCE_DATE_EPOCH. The
# timestamp is converted with Python because this CMake's string(TIMESTAMP)
# does not accept an epoch value.
set(HE36_BUILD_TIME "" CACHE STRING "Override the UTC build timestamp (ISO 8601)")
if(HE36_BUILD_TIME STREQUAL "")
    if(DEFINED ENV{SOURCE_DATE_EPOCH} AND NOT "$ENV{SOURCE_DATE_EPOCH}" STREQUAL "")
        execute_process(
            COMMAND "${Python3_EXECUTABLE}" -c
                "import datetime,sys;print(datetime.datetime.fromtimestamp(int(sys.argv[1]),datetime.timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ'))"
                "$ENV{SOURCE_DATE_EPOCH}"
            OUTPUT_VARIABLE HE36_BUILD_TIME
            OUTPUT_STRIP_TRAILING_WHITESPACE
            RESULT_VARIABLE _ts_rc ERROR_QUIET)
        if(NOT _ts_rc EQUAL 0 OR HE36_BUILD_TIME STREQUAL "")
            message(FATAL_ERROR "SOURCE_DATE_EPOCH is not a valid Unix timestamp")
        endif()
        message(STATUS "Build timestamp pinned to SOURCE_DATE_EPOCH: ${HE36_BUILD_TIME}")
    else()
        string(TIMESTAMP HE36_BUILD_TIME "%Y-%m-%dT%H:%M:%SZ" UTC)
    endif()
endif()

set(HE36_VERSION_MAJOR "${PROJECT_VERSION_MAJOR}")
set(HE36_VERSION_MINOR "${PROJECT_VERSION_MINOR}")
set(HE36_VERSION_PATCH "${PROJECT_VERSION_PATCH}")
set(HE36_VERSION_STRING
    "${HE36_VERSION_MAJOR}.${HE36_VERSION_MINOR}.${HE36_VERSION_PATCH}")

function(he36_hex_byte value out)
    if(value GREATER 255)
        message(FATAL_ERROR "Each release component must fit in one byte")
    endif()
    math(EXPR byte "256 + ${value}" OUTPUT_FORMAT HEXADECIMAL)
    string(SUBSTRING "${byte}" 3 2 digits)
    set(${out} "${digits}" PARENT_SCOPE)
endfunction()

he36_hex_byte(${HE36_VERSION_MAJOR} _v_major)
he36_hex_byte(${HE36_VERSION_MINOR} _v_minor)
he36_hex_byte(${HE36_VERSION_PATCH} _v_patch)
set(HE36_FW_VERSION_HEX "${_v_major}${_v_minor}${_v_patch}00")

if(HE36_GIT_SHA STREQUAL "unknown")
    set(HE36_BUILD_ID_HEX "00000000")
else()
    string(SUBSTRING "${HE36_GIT_SHA}" 0 8 HE36_BUILD_ID_HEX)
endif()

configure_file(include/he36_build.h.in "${CMAKE_BINARY_DIR}/generated/he36_build.h" @ONLY)

# ------------------------------------------------------------------ target --
set(HE36_ARCH_FLAGS
    -march=rv32imafc
    -mabi=ilp32f
    -mcmodel=medany
    -msmall-data-limit=0
    -mno-save-restore)

set(HE36_WARNING_FLAGS
    -Wall -Wextra -Wundef -Wshadow -Wstrict-prototypes -Wmissing-prototypes
    -Wpointer-arith -Wcast-align -Wwrite-strings -Wswitch-default
    -Werror=implicit-function-declaration -Werror=return-type)

if(HE36_DIAG_UART)
    set(_he36_diag 1)
else()
    set(_he36_diag 0)
endif()

if(HE36_CLOCK_USE_HSE)
    set(_he36_use_hse 1)
else()
    set(_he36_use_hse 0)
endif()

# libhmk checkout and the four files that implement its hardware contract
# (include/hardware/*_api.h). They are compiled against the real headers below,
# so contract drift fails this build.
set(HE36_LIBHMK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../libhmk" CACHE PATH "libhmk checkout used by the libhmk image")
set(HE36_PORT_SOURCES
    port/libhmk/board.c
    port/libhmk/timer.c
    port/libhmk/flash.c
    port/libhmk/analog.c
    port/libhmk/led_config.c)

# Everything except the image-specific main(): boot, clock, platform
# services and the board descriptor. Both images share it.
set(HE36_PLATFORM_SOURCES
    platform/ch32v305/startup_ch32v305.S
    platform/ch32v305/clock.c
    platform/ch32v305/clock_plan.c
    platform/ch32v305/tick.c
    platform/ch32v305/crc32.c
    platform/ch32v305/mailbox.c
    platform/ch32v305/fault.c
    platform/ch32v305/selftest.c
    platform/ch32v305/diag_uart.c
    platform/ch32v305/libc_min.c
    platform/ch32v305/flash.c
    platform/ch32v305/store.c
    platform/ch32v305/iwdg.c
    bsp/he36/board.c)

# Include paths, warnings, optimisation and the linker script are identical
# for every image; the differences live in the source list.
function(he36_configure_image target)
    target_include_directories(${target} PRIVATE
        platform/ch32v305/include
        bsp/he36/include
        include
        "${CMAKE_BINARY_DIR}/generated")
    target_compile_options(${target} PRIVATE
        ${HE36_ARCH_FLAGS}
        ${HE36_WARNING_FLAGS}
        -ffunction-sections -fdata-sections
        -fno-common -fno-builtin -fno-tree-loop-distribute-patterns
        ${_he36_optimization_flag} -g3)
    target_compile_definitions(${target} PRIVATE
        HE36_TARGET=1
        HE36_DIAG_UART=${_he36_diag}
        HE36_CLOCK_USE_HSE=${_he36_use_hse}
        HE36_CLOCK_HSE_HZ=${HE36_CLOCK_HSE_HZ}u
        HE36_SYSCLK_HZ=${HE36_SYSCLK_HZ}u
        HE36_LED_LEVEL=${HE36_LED_LEVEL}
        HE36_LED_KEY_ORDER=${HE36_LED_KEY_ORDER}
        HE36_LED_BAR_ORDER=${HE36_LED_BAR_ORDER}
        HE36_RGB_DIAGNOSTIC=$<BOOL:${HE36_RGB_DIAGNOSTIC}>
        HE36_LED_CHANNEL_CAP=$<IF:$<STREQUAL:${target},he36_hmk>,32,2>)
    target_link_options(${target} PRIVATE
        ${HE36_ARCH_FLAGS}
        -T${CMAKE_CURRENT_SOURCE_DIR}/linker/ch32v305rb.ld
        -nostartfiles -nostdlib
        -Wl,--gc-sections
        -Wl,--build-id=none
        -Wl,--no-warn-rwx-segments
        -Wl,-Map=${CMAKE_BINARY_DIR}/${target}.map
        -Wl,--print-memory-usage)
    target_link_libraries(${target} PRIVATE gcc)
endfunction()

# elf/bin/hex/map/json in build/artifacts, plus the static layout check.
function(he36_add_artifacts target)
    set(_dir "${CMAKE_BINARY_DIR}/artifacts")
    set(_elf "${_dir}/${target}.elf")
    set(_bin "${_dir}/${target}.bin")
    set(_hex "${_dir}/${target}.hex")
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${_dir}"
        COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:${target}> "${_elf}"
        COMMAND ${CMAKE_OBJCOPY} -O binary "${_elf}" "${_bin}"
        COMMAND ${CMAKE_OBJCOPY} -O ihex "${_elf}" "${_hex}"
        COMMAND ${CMAKE_COMMAND} -E copy
                "${CMAKE_BINARY_DIR}/${target}.map" "${_dir}/${target}.map"
        COMMAND ${Python3_EXECUTABLE}
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/validate_elf.py"
                --elf "${_elf}" --bin "${_bin}"
                --manifest "${_dir}/${target}.json"
                ${ARGN}
        COMMAND ${Python3_EXECUTABLE}
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/memory_report.py"
                --elf "${_elf}" --out "${_dir}/${target}-memory.md"
                --image "${target}"
        COMMENT "Validating and reporting ${target}")
endfunction()

# ------------------------------------------------------- image 1: sensors --
add_executable(he36_firmware
    ${HE36_PLATFORM_SOURCES}
    bsp/he36/sensor.c
    bsp/he36/sensor_map.c
    platform/ch32v305/adc.c
    src/app/main.c)
he36_configure_image(he36_firmware)
he36_add_artifacts(he36_firmware)

# ----------------------------------------------------- image 2: USB + RGB --
# TinyUSB is vendored under deps.lock; only the files this image needs are
# compiled, and they are compiled with the project's arch flags but without
# the project's strict warning set (third-party code is not ours to police).
set(HE36_TINYUSB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../he36_reloaded-deps/tinyusb" CACHE PATH
    "TinyUSB 0.20 checkout used by the USB image")
set(_he36_tusb_rel
    src/tusb.c
    src/common/tusb_fifo.c
    src/device/usbd.c
    src/device/usbd_control.c
    src/class/hid/hid_device.c
    src/portable/wch/dcd_ch32_usbhs.c)

if(EXISTS "${HE36_TINYUSB_DIR}/src/tusb.h")
    set(_he36_tusb_sources)
    foreach(_f IN LISTS _he36_tusb_rel)
        list(APPEND _he36_tusb_sources "${HE36_TINYUSB_DIR}/${_f}")
    endforeach()

    add_library(he36_tinyusb OBJECT ${_he36_tusb_sources})
    target_include_directories(he36_tinyusb PRIVATE
        "${HE36_TINYUSB_DIR}/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/usb"
        "${CMAKE_CURRENT_SOURCE_DIR}/platform/ch32v305/include")
    target_compile_options(he36_tinyusb PRIVATE
        ${HE36_ARCH_FLAGS}
        -Wall
        -ffunction-sections -fdata-sections
        -fno-common -fno-builtin
        ${_he36_optimization_flag} -g3)

    add_executable(he36_usb
        ${HE36_PLATFORM_SOURCES}
        bsp/he36/led_strip.c
        bsp/he36/led_encode.c
        platform/ch32v305/usb_hs.c
        src/usb/usb_descriptors.c
        src/usb/hid_keyboard.c
        src/usb/he36_hid_vendor.c
        src/app/main_usb.c)
    target_include_directories(he36_usb PRIVATE
        src/usb
        "${HE36_TINYUSB_DIR}/src")
    target_compile_definitions(he36_usb PRIVATE
        HE36_USB48M_FROM_PHY=$<BOOL:${HE36_USB48M_FROM_PHY}>)
    he36_configure_image(he36_usb)
    target_link_libraries(he36_usb PRIVATE he36_tinyusb)
    he36_add_artifacts(he36_usb --no-scan)

    # ---------------------------------- image 5: libhmk application layer ----
    # The upstream application stack (analog matrix, advanced keys, layout,
    # HID, the web-configurator channel) compiled from an unmodified libhmk
    # checkout on top of port/libhmk. A separate image on purpose: he36_kbd,
    # the image this keyboard is typing on, stays untouched until this one has
    # been accepted on the hardware.
    if(EXISTS "${HE36_LIBHMK_DIR}/src/main.c")
        file(GLOB _he36_hmk_app "${HE36_LIBHMK_DIR}/src/*.c")
        # The HE36 port owns the flash API, and this image uses an explicit
        # volatile RAM backend instead of upstream flash-backed wear levelling.
        list(REMOVE_ITEM _he36_hmk_app
            "${HE36_LIBHMK_DIR}/src/flash.c"
            "${HE36_LIBHMK_DIR}/src/wear_leveling.c")

        # TinyUSB built with the libhmk image settings (3 HID interfaces).
        set(_hmk_tusb_sources ${_he36_tusb_sources})
        if(HE36_USB_REMOTE_WAKEUP)
            find_package(Git REQUIRED)
            set(_dcd_dir "${CMAKE_CURRENT_BINARY_DIR}/app-dcd")
            set(_dcd "${HE36_TINYUSB_DIR}/src/portable/wch/dcd_ch32_usbhs.c")
            set(_dcd_patch "${CMAKE_CURRENT_SOURCE_DIR}/external/tinyusb-usbhs-wake.patch")
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_dcd_patch}" "${_dcd}")
            file(MAKE_DIRECTORY "${_dcd_dir}")
            execute_process(COMMAND "${Python3_EXECUTABLE}" -c
                "from pathlib import Path; import sys; folder, *inputs = map(Path, sys.argv[1:]); [(folder / p.name).write_bytes(p.read_bytes().replace(bytes((13, 10)), bytes((10,)))) for p in inputs]"
                "${_dcd_dir}" "${_dcd}" "${_dcd_patch}" COMMAND_ERROR_IS_FATAL ANY)
            execute_process(COMMAND "${GIT_EXECUTABLE}" -c core.autocrlf=false apply --no-index
                "${_dcd_dir}/tinyusb-usbhs-wake.patch"
                WORKING_DIRECTORY "${_dcd_dir}" COMMAND_ERROR_IS_FATAL ANY)
            list(REMOVE_ITEM _hmk_tusb_sources "${_dcd}")
            list(APPEND _hmk_tusb_sources "${_dcd_dir}/dcd_ch32_usbhs.c")
        endif()
        if(HE36_USB_KEYBOARD_EARLY_DISPATCH)
            find_package(Git REQUIRED)
            set(_usbd "${HE36_TINYUSB_DIR}/src/device/usbd.c")
            set(_usbd_patch "${CMAKE_CURRENT_SOURCE_DIR}/external/tinyusb-usbd-one-event.patch")
            set(_usbd_dir "${CMAKE_CURRENT_BINARY_DIR}/app-usbd")
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_usbd}" "${_usbd_patch}")
            file(MAKE_DIRECTORY "${_usbd_dir}")
            execute_process(COMMAND "${Python3_EXECUTABLE}" -c
                "from pathlib import Path; import sys; folder, *inputs = map(Path, sys.argv[1:]); [(folder / p.name).write_bytes(p.read_bytes().replace(bytes((13, 10)), bytes((10,)))) for p in inputs]"
                "${_usbd_dir}" "${_usbd}" "${_usbd_patch}" COMMAND_ERROR_IS_FATAL ANY)
            execute_process(COMMAND "${GIT_EXECUTABLE}" -c core.autocrlf=false apply --no-index
                "${_usbd_dir}/tinyusb-usbd-one-event.patch"
                WORKING_DIRECTORY "${_usbd_dir}" COMMAND_ERROR_IS_FATAL ANY)
            list(REMOVE_ITEM _hmk_tusb_sources "${_usbd}")
            list(APPEND _hmk_tusb_sources "${_usbd_dir}/usbd.c")
        endif()
        add_library(he36_hmk_tusb OBJECT ${_hmk_tusb_sources})
        if(HE36_USB_REMOTE_WAKEUP)
            target_include_directories(he36_hmk_tusb PRIVATE "${HE36_TINYUSB_DIR}/src/portable/wch")
        endif()
        target_include_directories(he36_hmk_tusb PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/src/usb"
            "${HE36_TINYUSB_DIR}/src"
            "${CMAKE_CURRENT_SOURCE_DIR}/port/libhmk/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/platform/ch32v305/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/bsp/he36/include"
            "${HE36_LIBHMK_DIR}/include")
        target_compile_definitions(he36_hmk_tusb PRIVATE
            CFG_TUSB_MCU=OPT_MCU_CH32V307
            HE36_LIBHMK=1
            BOARD_USB_HS=1
            BOARD_USB_FS=1)
        target_compile_options(he36_hmk_tusb PRIVATE
            ${HE36_ARCH_FLAGS}
            -Wall
            -ffunction-sections -fdata-sections
            -fno-common -fno-builtin
            ${_he36_optimization_flag} -g3)

        # bsp/he36/board.c defines board_init() for the HE36 images; here the
        # libhmk port owns that symbol and nothing uses the pin descriptor.
        set(_he36_hmk_platform ${HE36_PLATFORM_SOURCES})
        list(REMOVE_ITEM _he36_hmk_platform bsp/he36/board.c)

        add_executable(he36_hmk
            ${_he36_hmk_platform}
            src/usb/usb_watch.c
            src/usb/usb_session.c
            bsp/he36/sensor.c
            bsp/he36/sensor_map.c
            bsp/he36/led_map.c
            bsp/he36/led_strip.c
            bsp/he36/led_encode.c
            platform/ch32v305/adc.c
            platform/ch32v305/usb_hs.c
            ${HE36_PORT_SOURCES}
            port/libhmk/usb_polling.c
            port/libhmk/wear_leveling_ram.c
            ${_he36_hmk_app})
        target_include_directories(he36_hmk PRIVATE
            src/usb
            port/libhmk/include
            "${HE36_LIBHMK_DIR}/include"
            "${HE36_TINYUSB_DIR}/src")
        target_compile_definitions(he36_hmk PRIVATE
            CFG_TUSB_MCU=OPT_MCU_CH32V307
            HE36_LIBHMK=1
            BOARD_USB_HS=1
            BOARD_USB_FS=1
            HE36_USB_RHPORT=0
            HE36_USB48M_FROM_PHY=$<BOOL:${HE36_USB48M_FROM_PHY}>)
        if(HE36_USB_REMOTE_WAKEUP)
            target_compile_definitions(he36_hmk PRIVATE HE36_USB_REMOTE_WAKEUP=1)
        endif()
        he36_configure_image(he36_hmk)
        if(HE36_ENABLE_LTO)
            target_compile_options(he36_hmk PRIVATE $<$<COMPILE_LANGUAGE:C>:-flto>)
            target_compile_options(he36_hmk_tusb PRIVATE -flto)
            target_link_options(he36_hmk PRIVATE ${_he36_optimization_flag} -flto)
            # Keep IRQ entry, RAM writer, relocated effects, and startup ABI boundaries.
            set_property(SOURCE
                platform/ch32v305/adc.c platform/ch32v305/usb_hs.c
                platform/ch32v305/clock.c platform/ch32v305/flash_settings.c
                platform/ch32v305/libc_min.c platform/ch32v305/mailbox.c
                port/libhmk/rgb_effects.c port/libhmk/rgb_install.c
                port/libhmk/settings.c bsp/he36/sensor.c bsp/he36/led_strip.c
                bsp/he36/led_encode.c
                APPEND PROPERTY COMPILE_OPTIONS -fno-lto)
        endif()
        if(HE36_FAST_SCAN)
            target_compile_definitions(he36_hmk PRIVATE HE36_FAST_SCAN=1)
        endif()
        if(HE36_ADC_TIMER_TRIGGERED)
            target_compile_definitions(he36_hmk PRIVATE HE36_ADC_TIMER_TRIGGERED=1)
            if(HE36_ADC_DMA_IRQ_SCAN)
                target_compile_definitions(he36_hmk PRIVATE HE36_ADC_DMA_IRQ_SCAN=1)
                if(HE36_ADC_EARLY_BANK_SELECT)
                    target_compile_definitions(he36_hmk PRIVATE HE36_ADC_EARLY_BANK_SELECT=1)
                    if(HE36_ADC_LONG_SETTLE)
                        target_compile_definitions(he36_hmk PRIVATE HE36_ADC_LONG_SETTLE=1)
                    endif()
                endif()
            endif()
        endif()
        if(HE36_USB_KEYBOARD_TRANSITION_QUEUE)
            if(NOT HE36_FOUNDATION OR NOT HE36_USB_RELIABLE_KEYBOARD)
                message(FATAL_ERROR "Keyboard transition queue requires Foundation and completion-aware keyboard transport")
            endif()
            target_compile_definitions(he36_hmk PRIVATE HE36_USB_KEYBOARD_TRANSITION_QUEUE=1)
        endif()
        if(HE36_USB_RELIABLE_KEYBOARD)
            target_compile_definitions(he36_hmk PRIVATE HE36_USB_RELIABLE_KEYBOARD=1)
        endif()
        if(HE36_USB_KEYBOARD_PRIORITY)
            target_compile_definitions(he36_hmk PRIVATE HE36_USB_KEYBOARD_PRIORITY=1)
        endif()
        if(HE36_USB_KEYBOARD_FAST_REARM)
            if(NOT HE36_USB_KEYBOARD_PRIORITY OR NOT HE36_USB_KEYBOARD_TRANSITION_QUEUE OR
                NOT HE36_RGB_EFFECTS OR NOT HE36_PER_KEY_CALIBRATION OR HE36_COMPAT_STAGE LESS 2)
                message(FATAL_ERROR "Fast keyboard rearm requires USB priority, USB-P2, RGB effects, per-key calibration and compatibility stage 2 or later")
            endif()
            target_compile_definitions(he36_hmk PRIVATE HE36_USB_KEYBOARD_FAST_REARM=1)
        endif()
        if(HE36_USB_KEYBOARD_EARLY_DISPATCH)
            target_compile_definitions(he36_hmk PRIVATE HE36_USB_KEYBOARD_EARLY_DISPATCH=1)
        endif()
        if(HE36_SENSOR_RAW_ONLY)
            target_compile_definitions(he36_hmk PRIVATE HE36_SENSOR_RAW_ONLY=1)
        endif()
        if(HE36_ADC_INTERLEAVED_POLLING)
            target_compile_definitions(he36_hmk PRIVATE HE36_ADC_INTERLEAVED_POLLING=1)
        endif()
        if(HE36_SCAN_DIAGNOSTICS)
            target_compile_definitions(he36_hmk PRIVATE HE36_SCAN_DIAGNOSTICS=1
                HE36_DETAILED_PERF_TIMING=$<BOOL:${HE36_DETAILED_PERF_TIMING}>
                HE36_SCAN_POLL_PROFILING=$<OR:$<BOOL:${HE36_SCAN_POLL_PROFILING}>,$<BOOL:${HE36_DETAILED_PERF_TIMING}>>)
        endif()
        if(HE36_DIAGNOSTIC_FIXED_ADC_TUNING)
            target_compile_definitions(he36_hmk PRIVATE HE36_DIAGNOSTIC_FIXED_ADC_TUNING=1)
        endif()
        if(HE36_DIAGNOSTIC_SKIP_RGB_RENDER)
            target_compile_definitions(he36_hmk PRIVATE HE36_DIAGNOSTIC_SKIP_RGB_RENDER=1)
        endif()
        target_link_libraries(he36_hmk PRIVATE he36_hmk_tusb)
        if(HE36_FOUNDATION)
            target_include_directories(he36_hmk PRIVATE foundation)
            target_compile_definitions(he36_hmk PRIVATE HE36_FOUNDATION_APP=1)
            target_link_options(he36_hmk BEFORE PRIVATE
                -Wl,--defsym=__image_origin=0x08000100
                -Wl,--defsym=__fast_len=0x1DE00
                -Wl,--defsym=__image_ram_len=0x5FF8)
            set(_metadata_mode --foundation)
            set(_image_validation --foundation-app)
            include(foundation/recovery.cmake)
        endif()
        if(HE36_RGB_EFFECTS)
            target_sources(he36_hmk PRIVATE port/libhmk/rgb_effects.c port/libhmk/rgb_install.c)
            set_property(SOURCE port/libhmk/rgb_effects.c APPEND PROPERTY COMPILE_OPTIONS
                -fno-jump-tables -fno-tree-switch-conversion)
            if(HE36_RGB_BRIGHTNESS_EXPERIMENT)
                target_compile_definitions(he36_hmk PRIVATE HE36_RGB_BRIGHTNESS_EXPERIMENT=1)
            endif()
            if(HE36_RGB_SMOOTH_30FPS)
                target_compile_definitions(he36_hmk PRIVATE HE36_RGB_SMOOTH_30FPS=1)
            endif()
            if(HE36_RGB_LIGHTBAR_60FPS)
                target_compile_definitions(he36_hmk PRIVATE HE36_RGB_LIGHTBAR_60FPS=1)
            endif()
            if(HE36_RGB_TRANSPORT_RECOVERY)
                target_compile_definitions(he36_hmk PRIVATE HE36_RGB_TRANSPORT_RECOVERY=1)
            endif()
            target_compile_definitions(he36_hmk PRIVATE HE36_RGB_EFFECTS=1 HE36_SEVEN_PROFILES=1)
            target_sources(he36_hmk PRIVATE port/libhmk/profile_cache.c)
            target_link_options(he36_hmk BEFORE PRIVATE -Wl,--defsym=__settings_start=0x08064000)
            list(APPEND _metadata_mode --rgb-effects)
            list(APPEND _image_validation --rgb-effects)
            if(HE36_USB_STATUS_PAGES)
                if(NOT HE36_USB_KEYBOARD_TRANSITION_QUEUE)
                    message(FATAL_ERROR "USB status pages require USB-P2")
                endif()
                target_compile_definitions(he36_hmk PRIVATE HE36_USB_STATUS_PAGES=1)
                list(APPEND _metadata_mode --usb-status-pages)
            endif()
            if(HE36_USB_PERF_DIAGNOSTICS)
                if(NOT HE36_USB_STATUS_PAGES OR NOT HE36_PER_KEY_CALIBRATION OR HE36_COMPAT_STAGE LESS 4)
                    message(FATAL_ERROR "USB performance diagnostics require USB status, calibration and compatibility stage 4 or later")
                endif()
                target_sources(he36_hmk PRIVATE platform/ch32v305/usb_perf.c)
                target_compile_definitions(he36_hmk PRIVATE HE36_USB_PERF_DIAGNOSTICS=1)
            endif()
            if(HE36_COMPAT_STAGE GREATER 0)
                if(NOT HE36_USB_KEYBOARD_TRANSITION_QUEUE OR NOT HE36_RGB_SMOOTH_30FPS)
                    message(FATAL_ERROR "The compatibility stages require USB-P2 and smooth RGB")
                endif()
                target_compile_definitions(he36_hmk PRIVATE HE36_COMPAT_STAGE=${HE36_COMPAT_STAGE})
            endif()
            if(HE36_COMPAT_STAGE GREATER_EQUAL 5)
                if(NOT HE36_PERSISTENT_SETTINGS)
                    message(FATAL_ERROR "Persistent lighting policy requires the settings journal")
                endif()
                list(APPEND _metadata_mode --lighting-policy)
            endif()
            if(HE36_TRANSPORT_DIAGNOSTICS)
                target_compile_definitions(he36_hmk PRIVATE HE36_TRANSPORT_DIAGNOSTICS=1)
                list(APPEND _metadata_mode --transport-diagnostics)
            endif()
            if(HE36_RGB_BRIGHTNESS_EXPERIMENT)
                list(APPEND _metadata_mode --rgb-brightness-experiment)
                list(APPEND _image_validation --rgb-brightness-experiment)
            endif()
        endif()
        if(HE36_PERSISTENT_SETTINGS)
            set(_settings_metadata "${CMAKE_BINARY_DIR}/settings-metadata/metadata.h")
            add_custom_command(OUTPUT "${_settings_metadata}"
                COMMAND ${Python3_EXECUTABLE}
                    "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_he36_libhmk.py"
                    --persistent-metadata "${_settings_metadata}" ${_metadata_mode}
                DEPENDS tools/gen_he36_libhmk.py bsp/he36/sensor_map.c
                VERBATIM)
            target_sources(he36_hmk PRIVATE
                "${_settings_metadata}"
                platform/ch32v305/flash_settings.c
                platform/ch32v305/settings_journal.c
                port/libhmk/settings.c)
            target_include_directories(he36_hmk BEFORE PRIVATE "${CMAKE_BINARY_DIR}/settings-metadata")
            target_compile_definitions(he36_hmk PRIVATE HE36_PERSISTENT_SETTINGS=1)
            if(HE36_PER_KEY_CALIBRATION)
                target_sources(he36_hmk PRIVATE port/libhmk/calibration.c
                    platform/ch32v305/calibration_journal.c)
                target_compile_definitions(he36_hmk PRIVATE HE36_PER_KEY_CALIBRATION=1)
                list(APPEND _image_validation --per-key-calibration)
                if(HE36_CALIBRATION_FLASH_WRITES)
                    target_compile_definitions(he36_hmk PRIVATE HE36_CALIBRATION_FLASH_WRITES=1)
                    list(APPEND _image_validation --calibration-writes)
                endif()
            endif()
            he36_add_artifacts(he36_hmk --settings-journal ${_image_validation})
        else()
            he36_add_artifacts(he36_hmk)
        endif()
    else()
        message(STATUS "libhmk not found at ${HE36_LIBHMK_DIR}; the libhmk image is not built")
    endif()
    # ------------------------------------------ image 3: the keyboard itself --
    # Sensor scan, HID report path and LED feedback in one image: the first
    # build in which pressing a key types a character.
    add_executable(he36_kbd
        ${HE36_PLATFORM_SOURCES}
        bsp/he36/sensor.c
        bsp/he36/sensor_map.c
        bsp/he36/led_strip.c
        bsp/he36/led_encode.c
        bsp/he36/led_map.c
        platform/ch32v305/adc.c
        platform/ch32v305/usb_hs.c
        src/usb/usb_descriptors.c
        src/usb/hid_keyboard.c
        src/usb/he36_hid_vendor.c
        src/usb/usb_watch.c
        src/usb/usb_session.c
        src/app/he36_keydiag.c
        src/app/he36_keylogic.c
        src/app/main_kbd.c)
    target_include_directories(he36_kbd PRIVATE
        src/usb
        src/app
        "${HE36_TINYUSB_DIR}/src")
    target_compile_definitions(he36_kbd PRIVATE
        HE36_USB_RHPORT=0
        HE36_USB_SESSION_DESC_STATS=1
        HE36_USB48M_FROM_PHY=$<BOOL:${HE36_USB48M_FROM_PHY}>)
    he36_configure_image(he36_kbd)
    target_link_libraries(he36_kbd PRIVATE he36_tinyusb)
    he36_add_artifacts(he36_kbd)
else()
    message(STATUS "TinyUSB not found at ${HE36_TINYUSB_DIR}; the USB image is not built")
endif()

# ------------------------------------- image 4: acquisition-only benchmark --
if(HE36_BUILD_SCAN_BENCHMARK)
    if(NOT HE36_SCANBENCH_SAMPLE_CODE MATCHES "^[0-7]$" OR
        NOT HE36_SCANBENCH_SETTLE_US MATCHES "^[1-9][0-9]*$" OR
        HE36_SCANBENCH_SETTLE_US GREATER 500)
        message(FATAL_ERROR "Scanbench tuning requires sample code 0-7 and settle time 1-500 us")
    endif()
    add_executable(he36_scanbench
        ${HE36_PLATFORM_SOURCES}
        bsp/he36/sensor.c
        bsp/he36/sensor_map.c
        platform/ch32v305/adc.c
        src/app/main_scanbench.c)
    target_include_directories(he36_scanbench PRIVATE foundation)
    target_compile_definitions(he36_scanbench PRIVATE
        HE36_FOUNDATION_APP=1
        HE36_FAST_SCAN=1
        HE36_RGB_EFFECTS=1
        HE36_SENSOR_RAW_ONLY=1
        HE36_SCAN_DIAGNOSTICS=1
        HE36_SCANBENCH_SAMPLE_CODE=${HE36_SCANBENCH_SAMPLE_CODE}u
        HE36_SCANBENCH_SETTLE_US=${HE36_SCANBENCH_SETTLE_US}u)
    if(HE36_ADC_TIMER_TRIGGERED)
        target_compile_definitions(he36_scanbench PRIVATE HE36_ADC_TIMER_TRIGGERED=1)
        if(HE36_ADC_DMA_IRQ_SCAN)
            target_compile_definitions(he36_scanbench PRIVATE HE36_ADC_DMA_IRQ_SCAN=1)
        endif()
    endif()
    target_link_options(he36_scanbench BEFORE PRIVATE
        -Wl,--defsym=__image_origin=0x08000100
        -Wl,--defsym=__fast_len=0x1DE00
        -Wl,--defsym=__image_ram_len=0x5FF8)
    he36_configure_image(he36_scanbench)
    he36_add_artifacts(he36_scanbench --foundation-app)
endif()

# ------------------------------------------------ image 5: ADC stall probe --
# A one-shot diagnostic that runs the twelve Hall channels three ways and
# publishes what each one did. Not part of any shipping image.
add_executable(he36_adcprobe
    ${HE36_PLATFORM_SOURCES}
    bsp/he36/sensor_map.c
    src/app/main_adcprobe.c)
he36_configure_image(he36_adcprobe)
he36_add_artifacts(he36_adcprobe)

# --------------------------------------- image 5: quarantined probe stub ---
# This target is intentionally inert. The legacy destructive probe was removed
# after the Phase 7 audit; old binaries remain in historical build directories
# and must not be flashed. The stub links no sensor module and has no .scan
# block: --no-scan tells the validator that the window is legitimately unused.
add_executable(he36_flashprobe
    ${HE36_PLATFORM_SOURCES}
    src/app/main_flashprobe.c)
he36_configure_image(he36_flashprobe)
he36_add_artifacts(he36_flashprobe --no-scan --flashprobe-inert)

# --------------------------------------------------- libhmk hardware port ----
# The four files in port/libhmk implement libhmk's hardware contract
# (include/hardware/*_api.h). They are compiled here against the REAL libhmk
# headers so contract drift fails this build. The he36_hmk image additionally
# uses an SRAM-only wear-leveling backend; flash erase/program remain disabled.
if(EXISTS "${HE36_LIBHMK_DIR}/include/hardware/hardware.h")
    add_library(he36_port_check OBJECT ${HE36_PORT_SOURCES})
    target_include_directories(he36_port_check PRIVATE
        src/usb
        port/libhmk/include
        "${HE36_LIBHMK_DIR}/include"
        "${HE36_TINYUSB_DIR}/src"
        platform/ch32v305/include
        bsp/he36/include)
    target_compile_options(he36_port_check PRIVATE
        ${HE36_ARCH_FLAGS}
        ${HE36_WARNING_FLAGS}
        -ffunction-sections -fdata-sections
        -fno-common -fno-builtin
        ${_he36_optimization_flag} -g3)
    target_compile_definitions(he36_port_check PRIVATE
        HE36_TARGET=1
        HE36_LIBHMK=1
        HE36_SYSCLK_HZ=${HE36_SYSCLK_HZ}u
        CFG_TUSB_MCU=OPT_MCU_CH32V307
        BOARD_USB_HS=1)
    message(STATUS "libhmk port type-checked against ${HE36_LIBHMK_DIR}")
else()
    message(STATUS
        "libhmk not found at ${HE36_LIBHMK_DIR}; skipping the hardware port type check")
endif()

# Per-target compile and link settings come from he36_configure_image().

# ------------------------------------------------------------- artefacts ----
# Per-image artefacts are produced by he36_add_artifacts(); these aggregate
# targets cover whichever images this checkout can build.
set(_he36_images he36_firmware)
if(TARGET he36_usb)
    list(APPEND _he36_images he36_usb)
endif()

set(_he36_validate_commands)
foreach(_img IN LISTS _he36_images)
    list(APPEND _he36_validate_commands
        COMMAND ${Python3_EXECUTABLE}
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/validate_elf.py"
                --elf "${CMAKE_BINARY_DIR}/artifacts/${_img}.elf"
                --bin "${CMAKE_BINARY_DIR}/artifacts/${_img}.bin"
                --manifest "${CMAKE_BINARY_DIR}/artifacts/${_img}.json")
endforeach()

add_custom_target(artifacts DEPENDS ${_he36_images})
add_custom_target(validate
    ${_he36_validate_commands}
    DEPENDS ${_he36_images}
    COMMENT "Re-validating the current images")

message(STATUS "HE36 firmware ${HE36_VERSION_STRING} (${HE36_GIT_SHA}${HE36_GIT_DIRTY})"
               " diag_uart=${_he36_diag} sysclk=${HE36_SYSCLK_HZ}Hz"
               " hse=${_he36_use_hse}")
