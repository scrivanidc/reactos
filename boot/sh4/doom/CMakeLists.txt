#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build Doom (doomgeneric) as doom.exe (ROADMAP-SH4.md stage 8)
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# doomgeneric is not in the repository: prepare.sh fetches its pinned
# snapshot into the external tree (REACTOS_DC_EXT, default
# ~/reactos-dc-ext). Without that tree nothing here is built. The engine
# files are the ones of its Makefile.win; doomgeneric_dc.c replaces its
# doomgeneric_win.c, i_dcsound.c is the sound: the effects and the OPL
# music, whose player and emulator come from Chocolate Doom 2.2.1 (also
# fetched by prepare.sh; its files are copied next to the build, so that
# they see the headers of doomgeneric, not their own). Built with -O2:
# the renderer is the hot path. The icon (doom.rc) is made from
# doomgeneric's icon.c by mkicon.py.
#
include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

if(DEFINED ENV{REACTOS_DC_EXT})
    set(DOOM_EXT $ENV{REACTOS_DC_EXT})
else()
    set(DOOM_EXT $ENV{HOME}/reactos-dc-ext)
endif()
set(DOOM_DIR ${DOOM_EXT}/doomgeneric-e257a09527062bfb986b6e5e0780839b6cbd5b71/doomgeneric)
set(DOOM_CHOCOLATE_DIR ${DOOM_EXT}/chocolate-doom-chocolate-doom-2.2.1)
if(NOT EXISTS ${DOOM_DIR}/doomgeneric.c OR NOT EXISTS ${DOOM_CHOCOLATE_DIR}/opl/dbopl.c)
    message(STATUS "Doom: ${DOOM_EXT} is not prepared (boot/sh4/doom/prepare.sh), not built")
    return()
endif()

set(DOOM_FILES
    dummy am_map doomdef doomstat dstrings d_event d_items d_iwad d_loop
    d_main d_mode d_net f_finale f_wipe g_game hu_lib hu_stuff info i_cdmus
    i_endoom i_joystick i_scale i_sound i_system i_timer memio m_argv m_bbox
    m_cheat m_config m_controls m_fixed m_menu m_misc m_random p_ceilng
    p_doors p_enemy p_floor p_inter p_lights p_map p_maputl p_mobj p_plats
    p_pspr p_saveg p_setup p_sight p_spec p_switch p_telept p_tick p_user
    r_bsp r_data r_draw r_main r_plane r_segs r_sky r_things sha1 sounds
    statdump st_lib st_stuff s_sound tables v_video wi_stuff w_checksum
    w_file w_main w_wad z_zone w_file_stdc i_input i_video doomgeneric
    mus2mid)
set(DOOM_SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/doomgeneric_dc.c
    ${CMAKE_CURRENT_SOURCE_DIR}/i_dcsound.c)
foreach(_file ${DOOM_FILES})
    list(APPEND DOOM_SOURCE ${DOOM_DIR}/${_file}.c)
endforeach()

# Chocolate Doom's OPL library and music player, copied (configure_file
# copies again when they change)
set(DOOM_OPL_DIR ${CMAKE_CURRENT_BINARY_DIR}/opl)
foreach(_file opl/opl.c opl/opl.h opl/opl_internal.h opl/opl_queue.c
        opl/opl_queue.h opl/dbopl.c opl/dbopl.h src/i_oplmusic.c
        src/midifile.c src/midifile.h)
    get_filename_component(_name ${_file} NAME)
    configure_file(${DOOM_CHOCOLATE_DIR}/${_file} ${DOOM_OPL_DIR}/${_name} COPYONLY)
    if(_name MATCHES "\\.c$")
        list(APPEND DOOM_SOURCE ${DOOM_OPL_DIR}/${_name})
    endif()
endforeach()
set_source_files_properties(${DOOM_OPL_DIR}/i_oplmusic.c ${DOOM_OPL_DIR}/midifile.c
    PROPERTIES COMPILE_OPTIONS "-include;${CMAKE_CURRENT_SOURCE_DIR}/oplcompat.h")

add_library(sh4_doom_objs OBJECT ${DOOM_SOURCE})
target_include_directories(sh4_doom_objs BEFORE PRIVATE ${DOOM_DIR} ${DOOM_OPL_DIR})
# Its own warnings are not ours to fix (-w); the POSIX names of the C
# runtime (oldnames, doomcompat.h)
target_compile_definitions(sh4_doom_objs PRIVATE _DEFAULT_SOURCE
    _CRT_DECLARE_NONSTDC_NAMES=1 _CRT_NONSTDC_NO_DEPRECATE
    FEATURE_SOUND OPL_DC_DRIVER)
target_compile_options(sh4_doom_objs PRIVATE -w -std=gnu99 -O2
    "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/doomcompat.h")
set_target_properties(sh4_doom_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_doom_objs psdk xdk)

# doom.rc finds the generated doom.ico through this include directory
set(DOOM_ICON ${CMAKE_CURRENT_BINARY_DIR}/doom.ico)
add_custom_command(
    OUTPUT ${DOOM_ICON}
    COMMAND python3 -I ${CMAKE_CURRENT_SOURCE_DIR}/mkicon.py
        ${DOOM_DIR}/icon.c ${DOOM_ICON}
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/mkicon.py ${DOOM_DIR}/icon.c
    COMMENT "Making doom.ico"
    VERBATIM)
target_include_directories(sh4_doom_objs PRIVATE ${CMAKE_CURRENT_BINARY_DIR})

sh4_pe_module(doom
    FILE doom.exe
    BASE 0x01000000
    ENTRY _WinMainCRTStartup
    SUBSYSTEM windows
    OBJECTS sh4_doom_objs
    LIBRARIES sh4_um_crtinit sh4_um_winmaincrt
    IMPORTS gdi32 user32 winmm msvcrt kernel32
    OLDNAMES
    RESOURCES ${CMAKE_CURRENT_SOURCE_DIR}/doom.rc
    RC_DEPENDS ${DOOM_ICON})
