#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     CMake toolchain file for the Hitachi SH-4 cross compiler
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# Compiler: GCC for sh-elf (the KallistiOS toolchain works as is).
# PE tools: binutils configured with --target=sh-pe (dlltool, windres, windmc,
#           objcopy), needed once modules are linked as PE images.
#
# Usage:
#   cmake -G Ninja -DCMAKE_TOOLCHAIN_FILE=toolchain-sh4.cmake -DARCH=sh4 ...
#

# Pass these variables to try_compile() projects
set(CMAKE_TRY_COMPILE_PLATFORM_VARIABLES ARCH SH4_GCC_ROOT SH4_PE_ROOT)

if(NOT DEFINED ARCH)
    set(ARCH sh4)
endif()

if(NOT DEFINED SH4_GCC_ROOT)
    set(SH4_GCC_ROOT "/opt/toolchains/dc/sh-elf" CACHE PATH "Root of the sh-elf GCC toolchain")
endif()

if(NOT DEFINED SH4_PE_ROOT)
    set(SH4_PE_ROOT "$ENV{HOME}/sh4pe-tools" CACHE PATH "Root of the sh-pe binutils")
endif()

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR sh4)

set(CMAKE_C_COMPILER   "${SH4_GCC_ROOT}/bin/sh-elf-gcc")
set(CMAKE_CXX_COMPILER "${SH4_GCC_ROOT}/bin/sh-elf-g++")
set(CMAKE_ASM_COMPILER "${SH4_GCC_ROOT}/bin/sh-elf-gcc")
set(CMAKE_ASM_COMPILER_ID "GNU")
set(CMAKE_AR           "${SH4_GCC_ROOT}/bin/sh-elf-ar" CACHE FILEPATH "Archiver")
set(CMAKE_RANLIB       "${SH4_GCC_ROOT}/bin/sh-elf-ranlib" CACHE FILEPATH "Ranlib")
set(CMAKE_OBJCOPY      "${SH4_GCC_ROOT}/bin/sh-elf-objcopy" CACHE FILEPATH "ELF objcopy")

# PE tools are optional until the build produces PE modules
find_program(CMAKE_DLLTOOL sh-pe-dlltool PATHS "${SH4_PE_ROOT}/bin" NO_DEFAULT_PATH)
find_program(CMAKE_RC_COMPILER sh-pe-windres PATHS "${SH4_PE_ROOT}/bin" NO_DEFAULT_PATH)
find_program(CMAKE_MC_COMPILER sh-pe-windmc PATHS "${SH4_PE_ROOT}/bin" NO_DEFAULT_PATH)
find_program(SH4_PE_OBJCOPY sh-pe-objcopy PATHS "${SH4_PE_ROOT}/bin" NO_DEFAULT_PATH)
find_program(SH4_PE_LD sh-pe-ld PATHS "${SH4_PE_ROOT}/bin" NO_DEFAULT_PATH)
find_program(SH4_PE_AS sh-pe-as PATHS "${SH4_PE_ROOT}/bin" NO_DEFAULT_PATH)
find_program(SH4_PE_WINDRES sh-pe-windres PATHS "${SH4_PE_ROOT}/bin" NO_DEFAULT_PATH)
find_program(SH4_ELF_NM sh-elf-nm PATHS "${SH4_TOOLCHAIN_ROOT}/bin" /opt/toolchains/dc/sh-elf/bin)

# Code generation flags shared by every SH-4 module:
#  -ml                        little endian (the Dreamcast runs the SH-4 in LE mode)
#  -m4-single                 SH-4 FPU, single precision by default, 64-bit double
#  -matomic-model=soft-gusa   restartable atomic sequences (no atomic insns on SH7091)
#  -fshort-wchar              WCHAR is 16 bits on NT; sh-elf defaults to 32 bits
#  -include sh4gcc.h          macros MinGW GCC predefines (_WIN32, __stdcall, __int64...)
set(SH4_ARCH_FLAGS "-ml -m4-single -matomic-model=soft-gusa -fshort-wchar -include ${CMAKE_CURRENT_LIST_DIR}/sdk/include/reactos/sh4/sh4gcc.h")

set(CMAKE_C_FLAGS_INIT   "${SH4_ARCH_FLAGS}")
set(CMAKE_CXX_FLAGS_INIT "${SH4_ARCH_FLAGS}")
set(CMAKE_ASM_FLAGS_INIT "${SH4_ARCH_FLAGS}")

# Nothing is linked implicitly
set(CMAKE_C_STANDARD_LIBRARIES "-lgcc" CACHE STRING "Standard C Libraries")
set(CMAKE_CXX_STANDARD_LIBRARIES "-lgcc" CACHE STRING "Standard C++ Libraries")
set(CMAKE_EXE_LINKER_FLAGS_INIT "-nostdlib")

# Let CMake test the compiler without linking a program
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
