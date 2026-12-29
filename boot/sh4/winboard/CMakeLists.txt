#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build WinBoard (the chess board) and Fairy-Max (its engine)
#              (ROADMAP-SH4.md stage 8)
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# XBoard 4.9.1 and Fairy-Max 5.0b are not in the repository: prepare.sh
# fetches them into the external tree (REACTOS_DC_EXT, default
# ~/reactos-dc-ext). Without those trees nothing here is built.
#
# winboard.exe: the files of winboard/makefile.gcc (the Win32 front end and
# the shared back end of the release), its resources (winboard.rc, with
# the piece bitmaps; its manifest is winboard-sh4.exe.manifest, the
# release's with any processor architecture). fmax.exe: Fairy-Max, a console program that reads
# its piece definitions from fmax.ini in its folder. They go to the card as
# WinBoard's own installer puts them: \SystemRoot\WinBoard\winboard.exe and
# \SystemRoot\WinBoard\Fairy-Max\fmax.exe with fmax.ini, the place of
# Fairy-Max in WinBoard's list of engines ("fmax /fd=Fairy-Max").
#
include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

if(DEFINED ENV{REACTOS_DC_EXT})
    set(WINBOARD_EXT $ENV{REACTOS_DC_EXT})
else()
    set(WINBOARD_EXT $ENV{HOME}/reactos-dc-ext)
endif()
set(XBOARD_DIR ${WINBOARD_EXT}/xboard-4.9.1)
set(FAIRYMAX_DIR ${WINBOARD_EXT}/fairymax-5.0b)
if(NOT EXISTS ${XBOARD_DIR}/winboard/winboard.c OR NOT EXISTS ${FAIRYMAX_DIR}/fairymax.c)
    message(STATUS "WinBoard: ${WINBOARD_EXT} is not prepared (boot/sh4/winboard/prepare.sh), not built")
    return()
endif()

# WinBoard -------------------------------------------------------------------

set(WINBOARD_SOURCE)
foreach(_file backend book gamelist lists moves pgntags uci zippy parser history
        engineoutput evalgraph)
    list(APPEND WINBOARD_SOURCE ${XBOARD_DIR}/${_file}.c)
endforeach()
foreach(_file winboard wclipbrd wedittags wengineoutput wevalgraph wgamelist
        whistory wlayout woptions wsnap wsockerr help wsettings wchat)
    list(APPEND WINBOARD_SOURCE ${XBOARD_DIR}/winboard/${_file}.c)
endforeach()

add_library(sh4_winboard_objs OBJECT ${WINBOARD_SOURCE}
    ${CMAKE_CURRENT_SOURCE_DIR}/wbcompat.c)
# winboard/ first: its config.h is the one of the Windows build
target_include_directories(sh4_winboard_objs BEFORE PRIVATE
    ${XBOARD_DIR}/winboard ${XBOARD_DIR})
# winboard-sh4.exe.manifest (patches/xboard.patch names it in winboard.rc)
target_include_directories(sh4_winboard_objs PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sh4_winboard_objs PRIVATE
    _WIN32_IE=0x0300 WIN32 NDEBUG USE_I64)
# Code of its time: -fpermissive for functions used undeclared and implicit
# int, which GCC 14 and later refuse; -fcommon for the variables its
# headers define (ics_type, currPvInfo), which GCC 10 and later no longer
# merge
target_compile_options(sh4_winboard_objs PRIVATE -w -fpermissive -fcommon -std=gnu99 -O2)
set_target_properties(sh4_winboard_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_winboard_objs psdk xdk)

sh4_pe_module(winboard
    FILE winboard.exe
    BASE 0x01000000
    ENTRY _WinMainCRTStartup
    SUBSYSTEM windows
    OBJECTS sh4_winboard_objs
    LIBRARIES sh4_um_crtinit sh4_um_winmaincrt
    IMPORTS wsock32 winmm comctl32 comdlg32 shell32 advapi32 gdi32 user32
            msvcrt kernel32
    OLDNAMES
    RESOURCES ${XBOARD_DIR}/winboard/winboard.rc)

# Fairy-Max ------------------------------------------------------------------
# patches/fairymax.patch: its hash table 2^17 entries by default (1.5 MB)
# instead of 2^23 (96 MB); WinBoard's "memory" command, which can make it
# larger, is 2 MB from the Start menu shortcut (media/inf/shortcuts.inf)

add_library(sh4_fmax_objs OBJECT ${FAIRYMAX_DIR}/fairymax.c)
# fmax.ini from the current folder, which WinBoard sets to the engine's
target_compile_definitions(sh4_fmax_objs PRIVATE WIN32 INI_FILE="fmax.ini")
target_compile_options(sh4_fmax_objs PRIVATE -w -fpermissive -std=gnu99 -O2)
set_target_properties(sh4_fmax_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_fmax_objs psdk xdk)

sh4_pe_module(fmax
    FILE fmax.exe
    BASE 0x01000000
    ENTRY _mainCRTStartup
    SUBSYSTEM console
    OBJECTS sh4_fmax_objs
    LIBRARIES sh4_um_crtinit sh4_um_maincrt
    IMPORTS msvcrt kernel32
    OLDNAMES
    RESOURCES ${FAIRYMAX_DIR}/windows/fmax.rc)

# For boot/sh4/CMakeLists.txt: what goes to \SystemRoot\WinBoard
set(DC_WINBOARD_FMAX_INI ${FAIRYMAX_DIR}/data/fmax.ini PARENT_SCOPE)
