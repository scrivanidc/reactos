#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build dcwin32.exe (the initial command) and dccon.exe (a test)
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# No C runtime: the entry points are DcWin32Startup and DcConStartup
# themselves, and the few CRT functions they call come from ntdll.
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

add_library(sh4_dcwin32_objs OBJECT dcwin32.c)
set_target_properties(sh4_dcwin32_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_dcwin32_objs psdk xdk)

sh4_pe_module(dcwin32
    FILE dcwin32.exe
    BASE 0x00400000
    ENTRY _DcWin32Startup
    SUBSYSTEM windows
    OBJECTS sh4_dcwin32_objs
    IMPORTS user32 gdi32 advapi32 kernel32 ntdll)

# Console test program, started by dcwin32 with a new console
add_library(sh4_dccon_objs OBJECT dccon.c)
set_target_properties(sh4_dccon_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_dccon_objs psdk xdk)

sh4_pe_module(dccon
    FILE dccon.exe
    BASE 0x00400000
    ENTRY _DcConStartup
    SUBSYSTEM console
    OBJECTS sh4_dccon_objs
    IMPORTS kernel32 ntdll)
