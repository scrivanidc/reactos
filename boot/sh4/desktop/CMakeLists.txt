#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the DLLs of explorer, one step at a time
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# The unchanged sources of the DLLs explorer needs, read from their
# CMakeLists.txt files: version, usp10, imm32, msimg32, uxtheme and
# comctl32 so far, with the GUIDs of sdk/lib/uuid.
# The image bases are those of sdk/cmake/baseaddress.cmake.
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

set(W32SS_DIR ${REACTOS_SOURCE_DIR}/win32ss)
set(WIN32_DIR ${REACTOS_SOURCE_DIR}/dll/win32)
set(WINE_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/wine)
set(PSEH_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/lib/pseh/include)

# Delay-loaded, not built yet: calling them fails (delayimp raises
# ERROR_MOD_NOT_FOUND)
sh4_pe_declare_import(winmm winmm.dll ${WIN32_DIR}/winmm/winmm.spec)

# uuid: the GUIDs of sdk/lib/uuid, from its IDL files (widl) and C files
set(UUID_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/uuid)
file(READ ${UUID_DIR}/CMakeLists.txt _uuid_cmake)
string(REGEX REPLACE "#[^\n]*" "" _uuid_cmake "${_uuid_cmake}")
string(REGEX MATCHALL "list\\(APPEND IDL_SOURCES[^)]*\\)" _uuid_lists "${_uuid_cmake}")
set(UUID_IDL_SOURCE)
foreach(_list ${_uuid_lists})
    string(REGEX MATCHALL "[A-Za-z0-9_]+\\.idl" _idls "${_list}")
    list(APPEND UUID_IDL_SOURCE ${_idls})
endforeach()
# The MSVC-only ones
list(REMOVE_ITEM UUID_IDL_SOURCE atliface.idl cor.idl cordebug.idl metahost.idl)
set(UUID_SOURCE)
foreach(_idl ${UUID_IDL_SOURCE})
    get_filename_component(_name ${_idl} NAME_WE)
    generate_idl_iids(${REACTOS_SOURCE_DIR}/sdk/include/psdk/${_idl})
    list(APPEND UUID_SOURCE ${CMAKE_CURRENT_BINARY_DIR}/${_name}_i.c)
endforeach()
sh4_sources_from(UUID_C_SOURCE ${UUID_DIR}/CMakeLists.txt)
add_library(sh4_um_uuid OBJECT ${UUID_SOURCE} ${UUID_C_SOURCE})
# Strong definitions: sh-elf GCC makes selectany weak, and the linker
# takes no weak definition out of an archive
target_compile_definitions(sh4_um_uuid PRIVATE DECLSPEC_SELECTANY=)
set_target_properties(sh4_um_uuid PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_uuid psdk xdk)

# msimg32.dll: forwards to gdi32 (uxtheme delay-loads it). The spec's
# DllInitialize is DllMain of the default entry library, which has none.
file(STRINGS ${WIN32_DIR}/msimg32/msimg32.spec _msimg32_lines)
set(MSIMG32_SH4_SPEC ${CMAKE_CURRENT_BINARY_DIR}/msimg32_sh4.spec)
set(_msimg32_spec "")
foreach(_line ${_msimg32_lines})
    if(NOT _line MATCHES "DllInitialize")
        string(APPEND _msimg32_spec "${_line}\n")
    endif()
endforeach()
file(WRITE ${MSIMG32_SH4_SPEC} "${_msimg32_spec}")

add_library(sh4_msimg32_objs OBJECT ${WIN32_DIR}/msimg32/msimg32_main.c)
target_include_directories(sh4_msimg32_objs BEFORE PRIVATE ${WINE_INCLUDE})
set_target_properties(sh4_msimg32_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_msimg32_objs psdk xdk)

sh4_pe_module(msimg32
    DLL
    FILE msimg32.dll
    BASE 0x79870000
    ENTRY 0
    SUBSYSTEM console
    SPEC ${MSIMG32_SH4_SPEC}
    OBJECTS sh4_msimg32_objs
    LIBRARIES sh4_um_wine
    IMPORTS gdi32 msvcrt kernel32 ntdll)

# version.dll
add_library(sh4_version_objs OBJECT ${WIN32_DIR}/version/version.c)
target_compile_definitions(sh4_version_objs PRIVATE __WINESRC__)
set_target_properties(sh4_version_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_version_objs psdk xdk)

sh4_pe_module(version
    DLL
    FILE version.dll
    BASE 0x7ab80000
    ENTRY 0
    SUBSYSTEM console
    SPEC ${WIN32_DIR}/version/version.spec
    OBJECTS sh4_version_objs
    LIBRARIES sh4_um_wine
    IMPORTS msvcrt kernel32 ntdll
    OLDNAMES
    RESOURCES ${WIN32_DIR}/version/version.rc)

# usp10.dll (Uniscribe)
sh4_sources_from(USP10_SOURCE ${WIN32_DIR}/usp10/CMakeLists.txt)
add_library(sh4_usp10_objs OBJECT ${USP10_SOURCE})
target_compile_definitions(sh4_usp10_objs PRIVATE __WINESRC__)
target_include_directories(sh4_usp10_objs BEFORE PRIVATE ${WINE_INCLUDE})
set_target_properties(sh4_usp10_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_usp10_objs psdk xdk)

sh4_pe_module(usp10
    DLL
    FILE usp10.dll
    BASE 0x79590000
    ENTRY 0
    SUBSYSTEM console
    SPEC ${WIN32_DIR}/usp10/usp10.spec
    OBJECTS sh4_usp10_objs
    LIBRARIES sh4_um_wine
    IMPORTS advapi32 user32 gdi32 msvcrt kernel32 ntdll
    OLDNAMES)

# imm32.dll (input methods; user32 loads it in every GUI process)
set(IMM32_DIR ${W32SS_DIR}/user/imm32)
sh4_sources_from(IMM32_SOURCE ${IMM32_DIR}/CMakeLists.txt)
add_library(sh4_imm32_objs OBJECT ${IMM32_SOURCE})
target_compile_definitions(sh4_imm32_objs PRIVATE UNICODE _UNICODE IMM_WIN3_SUPPORT)
target_include_directories(sh4_imm32_objs PRIVATE
    ${WINE_INCLUDE} ${W32SS_DIR}/include ${PSEH_INCLUDE})
set_target_properties(sh4_imm32_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_imm32_objs psdk xdk)

sh4_pe_module(imm32
    DLL
    FILE imm32.dll
    BASE 0x7a4d0000
    ENTRY _ImmDllInitialize
    SUBSYSTEM console
    SPEC ${IMM32_DIR}/imm32.spec
    OBJECTS sh4_imm32_objs
    LIBRARIES sh4_um_wine sh4_win32ksys_objs sh4_um_uuid sh4_um_pseh
    IMPORTS advapi32 user32 gdi32 kernel32 ntdll
    RESOURCES ${IMM32_DIR}/imm32.rc)

# uxtheme.dll (visual styles; comctl32 calls it all the time)
set(UXTHEME_DIR ${WIN32_DIR}/uxtheme)
sh4_sources_from(UXTHEME_SOURCE ${UXTHEME_DIR}/CMakeLists.txt)
add_library(sh4_uxtheme_objs OBJECT ${UXTHEME_SOURCE})
target_compile_definitions(sh4_uxtheme_objs PRIVATE __WINESRC__ __ROS_LONG64__)
target_include_directories(sh4_uxtheme_objs PRIVATE
    ${W32SS_DIR}/include ${PSEH_INCLUDE})
set_target_properties(sh4_uxtheme_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_uxtheme_objs psdk xdk)

sh4_pe_module(uxtheme
    DLL
    FILE uxtheme.dll
    BASE 0x79c10000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${UXTHEME_DIR}/uxtheme.spec
    OBJECTS sh4_uxtheme_objs
    LIBRARIES sh4_um_wine
    IMPORTS user32 advapi32 gdi32 msvcrt kernel32 ntdll
    DELAY_IMPORTS msimg32
    RESOURCES ${UXTHEME_DIR}/uxtheme.rc)

# comctl32.dll (common controls)
set(COMCTL32_DIR ${WIN32_DIR}/comctl32)
sh4_sources_from(COMCTL32_SOURCE ${COMCTL32_DIR}/CMakeLists.txt)
list(APPEND COMCTL32_SOURCE ${COMCTL32_DIR}/stubs.c)
add_library(sh4_comctl32_objs OBJECT ${COMCTL32_SOURCE})
target_compile_definitions(sh4_comctl32_objs PRIVATE
    _WINE __ROS_LONG64__ _COMCTL32_ __WINESRC__ UNICODE _UNICODE)
target_compile_options(sh4_comctl32_objs PRIVATE
    -U_WIN32_WINNT -D_WIN32_WINNT=0x600 -UWINVER -DWINVER=0x600)
target_include_directories(sh4_comctl32_objs BEFORE PRIVATE ${WINE_INCLUDE} ${PSEH_INCLUDE})
set_target_properties(sh4_comctl32_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_comctl32_objs psdk xdk)

sh4_pe_module(comctl32
    DLL
    FILE comctl32.dll
    BASE 0x7b9e0000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${COMCTL32_DIR}/comctl32.spec
    OBJECTS sh4_comctl32_objs
    LIBRARIES sh4_um_wine sh4_um_uuid sh4_um_pseh
    IMPORTS user32 gdi32 advapi32 usp10 imm32 msvcrt kernel32 ntdll
    OLDNAMES
    DELAY_IMPORTS winmm uxtheme
    RESOURCES ${COMCTL32_DIR}/rsrc.rc)

# dcatl.dll: the C++ and ATL test DLL of dcwin32 (boot/sh4/dcwin32), built
# as the C++ modules are: no exceptions or RTTI (_ATL_NO_EXCEPTIONS), the
# runtime of boot/sh4/cpprt
set(ATL_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/atl)
set(DCWIN32_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../dcwin32)
add_library(sh4_dcatl_objs OBJECT ${DCWIN32_DIR}/dcatl.cpp)
target_compile_definitions(sh4_dcatl_objs PRIVATE UNICODE _UNICODE _ATL_NO_EXCEPTIONS)
target_include_directories(sh4_dcatl_objs PRIVATE ${ATL_DIR}
    ${REACTOS_SOURCE_DIR}/sdk/include/c++ ${PSEH_INCLUDE})
set_target_properties(sh4_dcatl_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_dcatl_objs psdk xdk)

sh4_pe_module(dcatl
    DLL
    FILE dcatl.dll
    BASE 0x10000000
    ENTRY __DllMainCRTStartup
    SUBSYSTEM windows
    SPEC ${DCWIN32_DIR}/dcatl.spec
    OBJECTS sh4_dcatl_objs
    LIBRARIES sh4_um_crtinit sh4_um_cpprt sh4_um_uuid sh4_um_pseh
    IMPORTS user32 gdi32 msvcrt kernel32 ntdll)
