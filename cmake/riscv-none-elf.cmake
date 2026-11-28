# Cross-compilation settings for the CH32V305 (RV32IMafc, bare metal).
#
# The toolchain is the xPack riscv-none-elf GCC build; set TOOLCHAIN_BIN to its
# bin directory, or rely on RISCV_TOOLCHAIN_BIN / the documented default.
# Every tool is located with find_program so the platform executable suffix is
# kept (CMake rejects a compiler path without it on Windows).

set(CMAKE_SYSTEM_NAME      Generic)
set(CMAKE_SYSTEM_PROCESSOR riscv)

if(NOT TOOLCHAIN_BIN)
    if(DEFINED ENV{RISCV_TOOLCHAIN_BIN})
        set(TOOLCHAIN_BIN "$ENV{RISCV_TOOLCHAIN_BIN}")
    else()
        set(TOOLCHAIN_BIN "C:/tools/riscv/xpack-riscv-none-elf-gcc-15.2.0-1/bin")
    endif()
endif()

function(he36_find_tool suffix variable)
    find_program(${variable} NAMES riscv-none-elf-${suffix}
        HINTS "${TOOLCHAIN_BIN}" NO_DEFAULT_PATH)
    if(NOT ${variable})
        find_program(${variable} NAMES riscv-none-elf-${suffix})
    endif()
    if(NOT ${variable})
        message(FATAL_ERROR
            "riscv-none-elf-${suffix} was not found. Set TOOLCHAIN_BIN to the "
            "bin directory of the xPack riscv-none-elf toolchain.")
    endif()
endfunction()

he36_find_tool(gcc HE36_CC)
he36_find_tool(g++ HE36_CXX)
he36_find_tool(ar HE36_AR)
he36_find_tool(ranlib HE36_RANLIB)
he36_find_tool(objcopy HE36_OBJCOPY)
he36_find_tool(objdump HE36_OBJDUMP)
he36_find_tool(size HE36_SIZE)
he36_find_tool(nm HE36_NM)
he36_find_tool(readelf HE36_READELF)

set(CMAKE_C_COMPILER   "${HE36_CC}")
set(CMAKE_ASM_COMPILER "${HE36_CC}")
set(CMAKE_CXX_COMPILER "${HE36_CXX}")
set(CMAKE_AR           "${HE36_AR}")
set(CMAKE_RANLIB       "${HE36_RANLIB}")
set(CMAKE_OBJCOPY      "${HE36_OBJCOPY}")
set(CMAKE_OBJDUMP      "${HE36_OBJDUMP}")
set(CMAKE_SIZE         "${HE36_SIZE}")
set(CMAKE_NM           "${HE36_NM}")
set(CMAKE_READELF      "${HE36_READELF}")

set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
