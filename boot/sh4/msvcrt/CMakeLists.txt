#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build msvcrt.dll and the wmain entry point
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# msvcrt.dll is the Wine-based one of dll/win32/msvcrt (full/). It replaces
# the reduced msvcrt.dll the port started with (what cmd.exe imports, most
# of it forwarded to ntdll): explorer and its DLLs need the whole C runtime,
# and the pagefile makes room for it.
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

# msvcrt.dll
add_subdirectory(full)

# The entry point of the wmain programs (cmd.exe), linked into each
add_library(sh4_um_wmaincrt OBJECT wmaincrt.c)
set_target_properties(sh4_um_wmaincrt PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_wmaincrt psdk xdk)

# The entry point of the ANSI main programs (sort.exe)
add_library(sh4_um_maincrt OBJECT maincrt.c)
set_target_properties(sh4_um_maincrt PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_maincrt psdk xdk)
