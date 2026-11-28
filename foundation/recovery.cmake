# All recovery code and loadable data live in the slow flash window.
set(_recovery_platform ${HE36_PLATFORM_SOURCES})
list(REMOVE_ITEM _recovery_platform bsp/he36/board.c)
add_executable(he36_recovery
    ${_recovery_platform}
    platform/ch32v305/usb_hs.c
    platform/ch32v305/flash_settings.c
    foundation/recovery.c
    foundation/usb_descriptors.c)
he36_configure_image(he36_recovery)
target_include_directories(he36_recovery PRIVATE foundation src/usb "${HE36_TINYUSB_DIR}/src")
target_compile_definitions(he36_recovery PRIVATE HE36_RECOVERY_IMAGE=1 HE36_USB_RHPORT=0
    HE36_USB48M_FROM_PHY=$<BOOL:${HE36_USB48M_FROM_PHY}>)
target_link_options(he36_recovery BEFORE PRIVATE
    -Wl,--defsym=__image_origin=0x08020000
    -Wl,--defsym=__fast_len=0x10000
    -Wl,--defsym=__image_ram_len=0x5FF8)
target_link_libraries(he36_recovery PRIVATE he36_tinyusb)

add_executable(he36_reset_stub foundation/reset.S)
target_compile_options(he36_reset_stub PRIVATE ${HE36_ARCH_FLAGS})
target_link_options(he36_reset_stub PRIVATE ${HE36_ARCH_FLAGS}
    -nostdlib -nostartfiles -Wl,--build-id=none -Wl,-e,_start)

set(_foundation_output "${CMAKE_BINARY_DIR}/artifacts")
add_custom_command(OUTPUT "${_foundation_output}/he36_foundation.hex"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${_foundation_output}"
    COMMAND ${CMAKE_OBJCOPY} -O binary "$<TARGET_FILE:he36_recovery>" "${_foundation_output}/he36_recovery.bin"
    COMMAND ${CMAKE_OBJCOPY} -O binary -j .init "$<TARGET_FILE:he36_reset_stub>" "${_foundation_output}/he36_reset_stub.bin"
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/foundation/package.py"
        "${_foundation_output}" "$<TARGET_FILE:he36_recovery>"
    DEPENDS he36_hmk he36_recovery he36_reset_stub foundation/package.py foundation/he36_recovery.h
    VERBATIM)
add_custom_target(he36_foundation ALL DEPENDS "${_foundation_output}/he36_foundation.hex")
