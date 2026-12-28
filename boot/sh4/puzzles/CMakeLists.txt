#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build Simon Tatham's Portable Puzzle Collection, one program
#              per puzzle (ROADMAP-SH4.md stage 8)
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# The collection (MIT licence) is not in the repository: prepare.sh fetches
# its pinned snapshot into the external tree (REACTOS_DC_EXT, default
# ~/reactos-dc-ext). Without that tree nothing here is built.
#
# As the collection's own CMake build for Windows: its native front end
# (windows.c, printing.c) and the shared code go into one library, linked
# into each puzzle as an archive (a puzzle takes only the members it
# needs); each puzzle is <name>.exe (Net is netgame.exe), with its icon
# (mkicon.py, from the XPMs of icons/<name>-icon.c) and the version
# resource of puzzles.rc. The programs go to \SystemRoot\Puzzles on the
# card (not System32: map, range or solo are no commands for the console's
# path); media/inf/shortcuts.inf puts them in Games\Puzzles.
#
include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

if(DEFINED ENV{REACTOS_DC_EXT})
    set(PUZZLES_EXT $ENV{REACTOS_DC_EXT})
else()
    set(PUZZLES_EXT $ENV{HOME}/reactos-dc-ext)
endif()
set(PUZZLES_DIR ${PUZZLES_EXT}/puzzles-20261129.8291b01)
if(NOT EXISTS ${PUZZLES_DIR}/windows.c)
    message(STATUS "Puzzles: ${PUZZLES_EXT} is not prepared (boot/sh4/puzzles/prepare.sh), not built")
    return()
endif()

# <name>[:<program>] <description>: the collection's CMakeLists.txt
set(PUZZLES_LIST
    "blackbox|Ball-finding puzzle"
    "bridges|Bridge-placing puzzle"
    "cube|Rolling cube puzzle"
    "dominosa|Domino tiling puzzle"
    "fifteen|Sliding block puzzle"
    "filling|Polyomino puzzle"
    "flip|Tile inversion puzzle"
    "flood|Flood-filling puzzle"
    "galaxies|Symmetric polyomino puzzle"
    "guess|Combination-guessing puzzle"
    "inertia|Gem-collecting puzzle"
    "keen|Arithmetic Latin square puzzle"
    "lightup|Light-bulb placing puzzle"
    "loopy|Loop-drawing puzzle"
    "magnets|Magnet-placing puzzle"
    "map|Map-colouring puzzle"
    "mines|Mine-finding puzzle"
    "mosaic|Grid-filling puzzle"
    "net:netgame|Network jigsaw puzzle"
    "netslide|Toroidal sliding network puzzle"
    "palisade|Grid-division puzzle"
    "pattern|Pattern puzzle"
    "pearl|Loop-drawing puzzle"
    "pegs|Peg solitaire puzzle"
    "range|Visible-distance puzzle"
    "rect|Rectangles puzzle"
    "samegame|Block-clearing puzzle"
    "signpost|Square-connecting puzzle"
    "singles|Number-removing puzzle"
    "sixteen|Toroidal sliding block puzzle"
    "slant|Maze-drawing puzzle"
    "solo|Number placement puzzle"
    "tents|Tent-placing puzzle"
    "towers|Tower-placing Latin square puzzle"
    "tracks|Path-finding railway track puzzle"
    "twiddle|Rotational sliding block puzzle"
    "undead|Monster-placing puzzle"
    "unequal|Latin square puzzle"
    "unruly|Black and white grid puzzle"
    "untangle|Planar graph layout puzzle")

# Compiled as C11 (_Generic, compat/tgmath.h) with the collection's
# warnings left alone (-w)
function(sh4_puzzles_options TARGET)
    target_include_directories(${TARGET} BEFORE PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/compat ${PUZZLES_DIR})
    target_compile_definitions(${TARGET} PRIVATE _CRT_SECURE_NO_WARNINGS NO_HTMLHELP)
    target_compile_options(${TARGET} PRIVATE -w -std=gnu11 -O2)
    set_target_properties(${TARGET} PROPERTIES SH4_USER_MODE TRUE)
    add_dependencies(${TARGET} psdk xdk)
endfunction()

set(PUZZLES_CORE_FILES
    combi divvy draw-poly drawing dsf findloop grid latin laydomino loopgen
    malloc matching midend misc penrose penrose-legacy ps random sort tdq
    tree234 version hat spectre windows printing)
set(PUZZLES_CORE_SOURCE)
foreach(_file ${PUZZLES_CORE_FILES})
    list(APPEND PUZZLES_CORE_SOURCE ${PUZZLES_DIR}/${_file}.c)
endforeach()
add_library(sh4_puzzles_core OBJECT ${PUZZLES_CORE_SOURCE})
sh4_puzzles_options(sh4_puzzles_core)

# The LICENCE's first line, for the version resource (as the collection's
# cmake/platforms/windows.cmake)
file(READ ${PUZZLES_DIR}/LICENCE PUZZLES_LICENCE)
string(REGEX MATCH "This software is copyright ([^\n]*[^\n.])\\.?\n" _match "${PUZZLES_LICENCE}")
set(PUZZLES_COPYRIGHT "Copyright ${CMAKE_MATCH_1}")
string(REGEX REPLACE "\\([Cc]\\)" "\\\\251" PUZZLES_COPYRIGHT "${PUZZLES_COPYRIGHT}")

set(PUZZLES_PROGRAMS)
foreach(_entry ${PUZZLES_LIST})
    string(REPLACE "|" ";" _fields "${_entry}")
    list(GET _fields 0 _names)
    list(GET _fields 1 _description)
    string(REPLACE ":" ";" _names "${_names}")
    list(GET _names 0 _name)
    list(LENGTH _names _count)
    if(_count GREATER 1)
        list(GET _names 1 _program)
    else()
        set(_program ${_name})
    endif()

    # Its resources: the icon and puzzles.rc's version information
    set(_res ${CMAKE_CURRENT_BINARY_DIR}/res/${_name})
    file(MAKE_DIRECTORY ${_res})
    file(WRITE ${_res}/gamedetails.h.new
"/* #defines for ${_name}'s VERSIONINFO */
#define VERSIONINFO_GAMENAME \"${_name}\"
#define VERSIONINFO_GAMEDESC \"${_description}\"
#define VERSIONINFO_EXENAME \"${_program}\"
#define VERSIONINFO_COPYRIGHT \"${PUZZLES_COPYRIGHT}\"
")
    configure_file(${_res}/gamedetails.h.new ${_res}/gamedetails.h COPYONLY)
    file(WRITE ${_res}/${_program}.rc.new
"/* ${_name}: its icon and the collection's resources */
#define ICON_FILE \"${_name}.ico\"
#include \"puzzles.rc\"
")
    configure_file(${_res}/${_program}.rc.new ${_res}/${_program}.rc COPYONLY)
    add_custom_command(
        OUTPUT ${_res}/${_name}.ico
        COMMAND python3 -I ${CMAKE_CURRENT_SOURCE_DIR}/mkicon.py
            ${PUZZLES_DIR}/icons/${_name}-icon.c ${_res}/${_name}.ico
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/mkicon.py ${PUZZLES_DIR}/icons/${_name}-icon.c
        COMMENT "Making ${_name}.ico"
        VERBATIM)

    add_library(sh4_puzzle_${_name} OBJECT ${PUZZLES_DIR}/${_name}.c)
    sh4_puzzles_options(sh4_puzzle_${_name})
    # windres sees the include directories of the first OBJECTS target
    target_include_directories(sh4_puzzle_${_name} PRIVATE ${_res})

    sh4_pe_module(puzzle_${_name}
        FILE ${_program}.exe
        BASE 0x01000000
        ENTRY _WinMainCRTStartup
        SUBSYSTEM windows
        OBJECTS sh4_puzzle_${_name}
        LIBRARIES sh4_puzzles_core sh4_um_crtinit sh4_um_winmaincrt
        IMPORTS comdlg32 comctl32 gdi32 user32 msvcrt kernel32
        RESOURCES ${_res}/${_program}.rc
        RC_DEPENDS ${_res}/${_name}.ico)
    list(APPEND PUZZLES_PROGRAMS puzzle_${_name})
endforeach()

# For boot/sh4/CMakeLists.txt: the modules that go to \SystemRoot\Puzzles
set(DC_PUZZLES_MODULES ${PUZZLES_PROGRAMS} PARENT_SCOPE)
