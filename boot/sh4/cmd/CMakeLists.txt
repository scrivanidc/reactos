#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build cmd.exe, the ReactOS command processor
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# The unchanged sources of base/shell/cmd and sdk/lib/conutils, with the
# reduced msvcrt.dll and its wmain entry point (boot/sh4/msvcrt).
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

set(CMD_DIR ${REACTOS_SOURCE_DIR}/base/shell/cmd)
set(CONUTILS_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/conutils)

sh4_sources_from(CONUTILS_SOURCE ${CONUTILS_DIR}/CMakeLists.txt)
add_library(sh4_conutils_objs OBJECT ${CONUTILS_SOURCE})
set_target_properties(sh4_conutils_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_conutils_objs psdk xdk)

sh4_sources_from(CMD_SOURCE ${CMD_DIR}/CMakeLists.txt)
add_library(sh4_cmd_objs OBJECT ${CMD_SOURCE})
target_compile_definitions(sh4_cmd_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_cmd_objs PRIVATE ${CMD_DIR} ${CONUTILS_DIR})
set_target_properties(sh4_cmd_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_cmd_objs psdk xdk)

sh4_pe_module(cmd
    FILE cmd.exe
    BASE 0x4AD00000
    ENTRY _wmainCRTStartup
    SUBSYSTEM console
    OBJECTS sh4_cmd_objs sh4_conutils_objs sh4_um_wmaincrt
    LIBRARIES sh4_um_wine sh4_um_pseh
    IMPORTS msvcrt user32 advapi32 kernel32 ntdll
    RESOURCES ${CMD_DIR}/cmd.rc)
