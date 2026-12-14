#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the Control Panel, its applets and the accessories
#              (ROADMAP-SH4.md stage 1 on)
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# The unchanged sources, definitions and imports of the upstream
# CMakeLists.txt files, as boot/sh4/shell does. The image bases are those
# of sdk/cmake/baseaddress.cmake; programs load at 0x01000000.
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

set(WIN32_DIR ${REACTOS_SOURCE_DIR}/dll/win32)
set(CPL_DIR ${REACTOS_SOURCE_DIR}/dll/cpl)
set(APPS_DIR ${REACTOS_SOURCE_DIR}/base/applications)
set(WINE_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/wine)
set(WINE_BINARY_INCLUDE ${REACTOS_BINARY_DIR}/sdk/include/wine)
set(PSEH_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/lib/pseh/include)
set(ATL_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/atl)
set(CPP_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/c++)
set(IDL_DIR ${REACTOS_SOURCE_DIR}/sdk/include/reactos/idl)
include_directories(${IDL_DIR})   # widl takes the directory's include paths

#
# powrprof.dll (power schemes; sysdm and powercfg import it)
#
set(POWRPROF_DIR ${WIN32_DIR}/powrprof)
add_library(sh4_powrprof_objs OBJECT ${POWRPROF_DIR}/powrprof.c)
target_compile_definitions(sh4_powrprof_objs PRIVATE UNICODE _UNICODE _CRT_NON_CONFORMING_SWPRINTFS)
target_include_directories(sh4_powrprof_objs PRIVATE ${PSEH_INCLUDE})
set_target_properties(sh4_powrprof_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_powrprof_objs psdk xdk)

sh4_pe_module(powrprof
    DLL
    FILE powrprof.dll
    BASE 0x7a1b0000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${POWRPROF_DIR}/powrprof.spec
    OBJECTS sh4_powrprof_objs
    LIBRARIES sh4_um_wine
    IMPORTS advapi32 user32 comctl32 msvcrt kernel32 ntdll
    RESOURCES ${POWRPROF_DIR}/powrprof.rc)

#
# winspool.drv: the spooler client. comdlg32 imports it; without the
# spooler service its RPC calls fail, so there are no printers.
#
set(WINSPOOL_DIR ${REACTOS_SOURCE_DIR}/win32ss/printing/base/winspool)
add_rpc_files(client ${IDL_DIR}/winspool.idl)
sh4_sources_from(WINSPOOL_SOURCE ${WINSPOOL_DIR}/CMakeLists.txt)
add_library(sh4_winspool_objs OBJECT ${WINSPOOL_SOURCE} ${CMAKE_CURRENT_BINARY_DIR}/winspool_c.c)
target_compile_definitions(sh4_winspool_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_winspool_objs PRIVATE ${WINSPOOL_DIR}
    ${REACTOS_SOURCE_DIR}/win32ss/printing/include ${CMAKE_CURRENT_BINARY_DIR} ${IDL_DIR}
    ${PSEH_INCLUDE})
set_target_properties(sh4_winspool_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_winspool_objs psdk xdk)

sh4_pe_module(winspool
    DLL
    FILE winspool.drv
    BASE 0x7b850000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${WINSPOOL_DIR}/winspool.spec
    OBJECTS sh4_winspool_objs
    LIBRARIES sh4_um_wine sh4_um_pseh
    IMPORTS advapi32 gdi32 user32 rpcrt4 msvcrt kernel32 ntdll
    RESOURCES ${WINSPOOL_DIR}/winspool.rc)

#
# comdlg32.dll (common dialogs: open, save, color, font, find, print)
#
set(COMDLG32_DIR ${WIN32_DIR}/comdlg32)
sh4_sources_from(COMDLG32_SOURCE ${COMDLG32_DIR}/CMakeLists.txt)
add_library(sh4_comdlg32_objs OBJECT ${COMDLG32_SOURCE})
target_compile_definitions(sh4_comdlg32_objs PRIVATE _WINE __WINESRC__)
target_include_directories(sh4_comdlg32_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
target_include_directories(sh4_comdlg32_objs PRIVATE ${COMDLG32_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_comdlg32_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_comdlg32_objs psdk xdk wineheaders)

# autocomp.cpp: ATL's atlbase.h, not Wine's
add_library(sh4_comdlg32_autocomp OBJECT ${COMDLG32_DIR}/autocomp.cpp)
target_compile_definitions(sh4_comdlg32_autocomp PRIVATE _WINE _ATL_NO_EXCEPTIONS)
target_compile_options(sh4_comdlg32_autocomp PRIVATE -Wno-overloaded-virtual)
target_include_directories(sh4_comdlg32_autocomp BEFORE PRIVATE ${ATL_DIR} ${WINE_INCLUDE})
target_include_directories(sh4_comdlg32_autocomp PRIVATE ${COMDLG32_DIR} ${CPP_INCLUDE} ${PSEH_INCLUDE})
set_target_properties(sh4_comdlg32_autocomp PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_comdlg32_autocomp psdk xdk)

sh4_pe_module(comdlg32
    DLL
    FILE comdlg32.dll
    BASE 0x7b670000
    ENTRY __DllMainCRTStartup
    SUBSYSTEM console
    SPEC ${COMDLG32_DIR}/comdlg32.spec
    OBJECTS sh4_comdlg32_objs sh4_comdlg32_autocomp
    LIBRARIES sh4_um_crtinit sh4_um_cpprt sh4_um_wine sh4_um_wine_dll_register sh4_um_uuid
              sh4_um_pseh sh4_um_recalloc
    IMPORTS shell32 shlwapi comctl32 winspool user32 gdi32 advapi32 msvcrt kernel32 ntdll
    OLDNAMES
    DELAY_IMPORTS ole32
    RESOURCES ${COMDLG32_DIR}/rsrc.rc)

#
# rundll32.exe and control.exe
#
set(RUNDLL32_DIR ${REACTOS_SOURCE_DIR}/base/system/rundll32)
add_library(sh4_rundll32_objs OBJECT ${RUNDLL32_DIR}/rundll32.c)
target_compile_definitions(sh4_rundll32_objs PRIVATE UNICODE _UNICODE)
set_target_properties(sh4_rundll32_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_rundll32_objs psdk xdk)

sh4_pe_module(rundll32
    FILE rundll32.exe
    BASE 0x01000000
    ENTRY _wWinMainCRTStartup
    SUBSYSTEM windows
    OBJECTS sh4_rundll32_objs
    LIBRARIES sh4_um_crtinit
    IMPORTS user32 msvcrt kernel32 ntdll
    RESOURCES ${RUNDLL32_DIR}/rundll32.rc)

set(CONTROL_DIR ${APPS_DIR}/control)
add_library(sh4_control_objs OBJECT ${CONTROL_DIR}/control.c)
target_compile_definitions(sh4_control_objs PRIVATE UNICODE _UNICODE)
set_target_properties(sh4_control_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_control_objs psdk xdk)

sh4_pe_module(control
    FILE control.exe
    BASE 0x01000000
    ENTRY _wWinMainCRTStartup
    SUBSYSTEM windows
    OBJECTS sh4_control_objs
    LIBRARIES sh4_um_crtinit sh4_um_uuid
    IMPORTS advapi32 shell32 shlwapi user32 msvcrt kernel32
    DELAY_IMPORTS ole32
    RESOURCES ${CONTROL_DIR}/control.rc)

#
# sysdm.cpl (System Properties), with udmihelp and dmilib (SMBIOS)
#
set(SYSDM_DIR ${CPL_DIR}/sysdm)
sh4_sources_from(SYSDM_SOURCE ${SYSDM_DIR}/CMakeLists.txt)
add_library(sh4_sysdm_objs OBJECT ${SYSDM_SOURCE}
    ${REACTOS_SOURCE_DIR}/sdk/lib/udmihelp/udmihelp.c
    ${REACTOS_SOURCE_DIR}/sdk/lib/dmilib/dmilib.c)
target_compile_definitions(sh4_sysdm_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_sysdm_objs PRIVATE ${SYSDM_DIR}
    ${REACTOS_SOURCE_DIR}/sdk/lib/udmihelp ${REACTOS_SOURCE_DIR}/sdk/lib/dmilib ${PSEH_INCLUDE})
set_target_properties(sh4_sysdm_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_sysdm_objs psdk xdk)

sh4_pe_module(sysdm
    DLL
    FILE sysdm.cpl
    BASE 0x70a30000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${SYSDM_DIR}/sysdm.spec
    OBJECTS sh4_sysdm_objs
    LIBRARIES sh4_um_uuid sh4_um_pseh
    IMPORTS advapi32 setupapi user32 gdi32 comctl32 comdlg32 msimg32 shell32 shlwapi ole32
            powrprof msvcrt kernel32 ntdll
    RESOURCES ${SYSDM_DIR}/sysdm.rc)
