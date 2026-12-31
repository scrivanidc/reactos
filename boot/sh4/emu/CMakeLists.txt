#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the emulators of the 8-bit consoles (ROADMAP-SH4.md
#              stage 8, item 6)
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# Each one is a core from external sources (prepare.sh fetches the pinned
# snapshots) on the Win32 front end of emufront.c: the frame in RGB565
# scaled by the program, the sound on waveOut pacing the emulation, the
# keyboard and the controller (joyGetPosEx). The cores are built with -O2
# and without their own warnings (-w): they are not ours to fix.
#
include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

if(DEFINED ENV{REACTOS_DC_EXT})
    set(EMU_EXT $ENV{REACTOS_DC_EXT})
else()
    set(EMU_EXT $ENV{HOME}/reactos-dc-ext)
endif()

# The front end, shared (an object library linked into each emulator)
add_library(sh4_emufront_objs OBJECT ${CMAKE_CURRENT_SOURCE_DIR}/emufront.c)
target_compile_options(sh4_emufront_objs PRIVATE -O2)
set_target_properties(sh4_emufront_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_emufront_objs psdk xdk)

#
# smsplus.exe: SMS Plus GX (Master System, Game Gear, SG-1000), with the
# PSG of Maxim, the YM2413 FM unit and the games in .zip files
#
set(SMSPLUS_DIR ${EMU_EXT}/smsplus-gx-ebb3fe198834b655162aed6a58cba270ff3de508/source)
if(EXISTS ${SMSPLUS_DIR}/sms.c)
    set(SMSPLUS_SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/smsplus/smsplus_dc.c)
    foreach(_file loadrom memz80 pio render sms state system tms vdp cpu_cores/z80/z80
            sound/fmintf sound/sound sound/ym2413 sound/maxim_sn76489/sn76489
            unzip/fileio unzip/ioapi unzip/miniz unzip/unzip)
        list(APPEND SMSPLUS_SOURCE ${SMSPLUS_DIR}/${_file}.c)
    endforeach()
    # The zip reader's 64-bit file calls are the plain ones here (a game is
    # far below 2 GB)
    set_source_files_properties(${SMSPLUS_DIR}/unzip/ioapi.c PROPERTIES
        COMPILE_DEFINITIONS "fopen64=fopen;ftello64=ftell;fseeko64=fseek")
    add_library(sh4_smsplus_objs OBJECT ${SMSPLUS_SOURCE})
    # smsplus/ first: its smsplus.h is the port header that shared.h takes
    target_include_directories(sh4_smsplus_objs BEFORE PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/smsplus ${CMAKE_CURRENT_SOURCE_DIR}
        ${SMSPLUS_DIR} ${SMSPLUS_DIR}/cpu_cores/z80 ${SMSPLUS_DIR}/sound
        ${SMSPLUS_DIR}/sound/maxim_sn76489 ${SMSPLUS_DIR}/sound_output ${SMSPLUS_DIR}/unzip)
    target_compile_definitions(sh4_smsplus_objs PRIVATE LSB_FIRST ALIGN_DWORD NOYUV
        MAXIM_PSG USE_Z80 _CRT_DECLARE_NONSTDC_NAMES=1 _CRT_NONSTDC_NO_DEPRECATE)
    target_compile_options(sh4_smsplus_objs PRIVATE -w -std=gnu99 -O2)
    set_target_properties(sh4_smsplus_objs PROPERTIES SH4_USER_MODE TRUE)
    add_dependencies(sh4_smsplus_objs psdk xdk)

    sh4_pe_module(smsplus
        FILE smsplus.exe
        BASE 0x01000000
        ENTRY _WinMainCRTStartup
        SUBSYSTEM windows
        OBJECTS sh4_smsplus_objs sh4_emufront_objs
        LIBRARIES sh4_um_crtinit sh4_um_winmaincrt
        IMPORTS comdlg32 gdi32 user32 winmm advapi32 msvcrt kernel32
        OLDNAMES)
else()
    message(STATUS "SMS Plus: ${EMU_EXT} is not prepared (boot/sh4/emu/prepare.sh), not built")
endif()

#
# infones.exe: InfoNES (the NES and the Famicom), in C++ without exceptions
# (InfoNES_Mapper.cpp includes the mappers)
#
set(INFONES_DIR ${EMU_EXT}/InfoNES-372e34307f3df4248a3b1da06795f48000d22482/src)
if(EXISTS ${INFONES_DIR}/InfoNES.cpp)
    add_library(sh4_infones_objs OBJECT
        ${CMAKE_CURRENT_SOURCE_DIR}/infones/infones_dc.cpp
        ${INFONES_DIR}/InfoNES.cpp ${INFONES_DIR}/InfoNES_Mapper.cpp
        ${INFONES_DIR}/InfoNES_pAPU.cpp ${INFONES_DIR}/K6502.cpp)
    target_include_directories(sh4_infones_objs BEFORE PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR} ${INFONES_DIR})
    target_compile_definitions(sh4_infones_objs PRIVATE
        _CRT_DECLARE_NONSTDC_NAMES=1 _CRT_NONSTDC_NO_DEPRECATE)
    target_compile_options(sh4_infones_objs PRIVATE -w -O2 -fno-exceptions -fno-rtti
        -fno-threadsafe-statics)
    # The sound without optimization, as its Makefile builds it ("to avoid
    # the gcc optimization bug"); the last -O wins
    set_source_files_properties(${INFONES_DIR}/InfoNES_pAPU.cpp PROPERTIES COMPILE_OPTIONS -O0)
    set_target_properties(sh4_infones_objs PROPERTIES SH4_USER_MODE TRUE)
    add_dependencies(sh4_infones_objs psdk xdk)

    sh4_pe_module(infones
        FILE infones.exe
        BASE 0x01000000
        ENTRY _WinMainCRTStartup
        SUBSYSTEM windows
        OBJECTS sh4_infones_objs sh4_emufront_objs
        LIBRARIES sh4_um_crtinit sh4_um_winmaincrt
        IMPORTS comdlg32 gdi32 user32 winmm advapi32 msvcrt kernel32
        OLDNAMES)
else()
    message(STATUS "InfoNES: ${EMU_EXT} is not prepared (boot/sh4/emu/prepare.sh), not built")
endif()

