#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build a reduced msvcrt.dll and the wmain entry point
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# msvcrt.dll exports what the programs built so far import
# (msvcrt_sh4.spec): most of it forwards to ntdll, msvcrt_sh4.c has the
# rest. The Wine-based msvcrt of dll/win32/msvcrt is not built: it is much
# larger than the free memory allows.
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

add_library(sh4_msvcrt_objs OBJECT msvcrt_sh4.c)
set_target_properties(sh4_msvcrt_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_msvcrt_objs psdk xdk)

sh4_pe_module(msvcrt
    DLL
    FILE msvcrt.dll
    BASE 0x77C10000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${CMAKE_CURRENT_SOURCE_DIR}/msvcrt_sh4.spec
    OBJECTS sh4_msvcrt_objs
    IMPORTS kernel32 ntdll)

# The entry point of the wmain programs (cmd.exe), linked into each
add_library(sh4_um_wmaincrt OBJECT wmaincrt.c)
set_target_properties(sh4_um_wmaincrt PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_wmaincrt psdk xdk)
