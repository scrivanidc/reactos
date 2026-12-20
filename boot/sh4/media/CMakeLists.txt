#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the sound: winmm, msacm32, the wave mapper and the AICA
#              wave driver
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# The unchanged sources, definitions and imports of the upstream
# CMakeLists.txt files (ROADMAP-SH4.md stage 6). winmm loads the MME drivers
# the registry names (HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\
# Drivers32): "wave" = dcaica.drv (dcwin32 sets it), "wavemapper" =
# msacm32.drv (the LiveCD's), which PlaySound and every WAVE_MAPPER open go
# through. dcaica.drv talks to dcaica.sys (boot/sh4/drivers) through
# \\.\WaveOut0. The ACM codecs (ADPCM, GSM, MP3) are not built yet.
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

set(WIN32_DIR ${REACTOS_SOURCE_DIR}/dll/win32)
set(WINE_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/wine)
set(WINE_BINARY_INCLUDE ${REACTOS_BINARY_DIR}/sdk/include/wine)
set(PSEH_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/lib/pseh/include)
set(SOUND_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/reactos/libs/sound)
set(SOUND_LIB_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/drivers/sound)

#
# winmm.dll (wave, MIDI, mixer and timer APIs, PlaySound, MCI, mmio)
#
set(WINMM_DIR ${WIN32_DIR}/winmm)
sh4_sources_from(WINMM_SOURCE ${WINMM_DIR}/CMakeLists.txt)
add_library(sh4_winmm_objs OBJECT ${WINMM_SOURCE})
target_compile_definitions(sh4_winmm_objs PRIVATE _WINE)
target_compile_options(sh4_winmm_objs PRIVATE -Wno-unused-but-set-variable)
target_include_directories(sh4_winmm_objs BEFORE PRIVATE ${WINE_INCLUDE})
target_include_directories(sh4_winmm_objs PRIVATE ${WINMM_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_winmm_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_winmm_objs psdk xdk)

sh4_pe_module(winmm
    DLL
    FILE winmm.dll
    BASE 0x76b40000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${WINMM_DIR}/winmm.spec
    OBJECTS sh4_winmm_objs
    LIBRARIES sh4_um_wine sh4_um_pseh
    IMPORTS userenv advapi32 user32 msvcrt kernel32 ntdll
    OLDNAMES
    RESOURCES ${WINMM_DIR}/winmm_res.rc)

#
# msacm32.dll (the Audio Compression Manager: format and stream
# conversion; its own PCM converter changes rate, size and channels)
#
set(MSACM32_DIR ${WIN32_DIR}/msacm32)
sh4_sources_from(MSACM32_SOURCE ${MSACM32_DIR}/CMakeLists.txt)
add_library(sh4_msacm32_objs OBJECT ${MSACM32_SOURCE})
target_compile_definitions(sh4_msacm32_objs PRIVATE UNICODE _UNICODE _CRT_NON_CONFORMING_SWPRINTFS __WINESRC__)
target_include_directories(sh4_msacm32_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
target_include_directories(sh4_msacm32_objs PRIVATE ${MSACM32_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_msacm32_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_msacm32_objs psdk xdk wineheaders)

sh4_pe_module(msacm32
    DLL
    FILE msacm32.dll
    BASE 0x77be0000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${MSACM32_DIR}/msacm32.spec
    OBJECTS sh4_msacm32_objs
    LIBRARIES sh4_um_wine
    IMPORTS advapi32 user32 winmm msvcrt kernel32 ntdll
    OLDNAMES
    RESOURCES ${MSACM32_DIR}/msacm.rc)

#
# msacm32.drv (the wave mapper: opens the device for a format, through an
# ACM conversion when the device does not take the format itself)
#
set(WAVEMAP_DIR ${WIN32_DIR}/msacm32.drv)
add_library(sh4_wavemap_objs OBJECT ${WAVEMAP_DIR}/wavemap.c)
target_compile_definitions(sh4_wavemap_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_wavemap_objs BEFORE PRIVATE ${WINE_INCLUDE})
target_include_directories(sh4_wavemap_objs PRIVATE ${WAVEMAP_DIR})
set_target_properties(sh4_wavemap_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_wavemap_objs psdk xdk)

sh4_pe_module(wavemap
    DLL
    FILE msacm32.drv
    BASE 0x76a00000
    ENTRY 0
    SUBSYSTEM console
    SPEC ${WAVEMAP_DIR}/msacm32.drv.spec
    OBJECTS sh4_wavemap_objs
    LIBRARIES sh4_um_wine
    IMPORTS msacm32 user32 winmm advapi32 msvcrt kernel32 ntdll
    RESOURCES ${WAVEMAP_DIR}/wavemap.rc)

#
# dcaica.drv (the wave output driver of the AICA, on MME-Buddy, as
# sndblst.dll). MME-Buddy is built as upstream with DBG: NDEBUG, so its
# asserts do not pop up message boxes.
#
sh4_sources_from(MMEBUDDY_SOURCE ${SOUND_LIB_DIR}/mmebuddy/CMakeLists.txt)
add_library(sh4_um_mmebuddy OBJECT ${MMEBUDDY_SOURCE})
target_compile_definitions(sh4_um_mmebuddy PRIVATE UNICODE _UNICODE NDEBUG)
target_include_directories(sh4_um_mmebuddy PRIVATE ${SOUND_INCLUDE} ${SOUND_LIB_DIR}/mmebuddy)
set_target_properties(sh4_um_mmebuddy PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_mmebuddy psdk xdk)

set(DCAICA_DIR ${WIN32_DIR}/dcaica)
add_library(sh4_dcaica_drv_objs OBJECT ${DCAICA_DIR}/dcaica.c)
target_compile_definitions(sh4_dcaica_drv_objs PRIVATE UNICODE _UNICODE NDEBUG)
target_include_directories(sh4_dcaica_drv_objs PRIVATE ${SOUND_INCLUDE}
    ${REACTOS_SOURCE_DIR}/sdk/include/ddk)
set_target_properties(sh4_dcaica_drv_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_dcaica_drv_objs psdk xdk)

sh4_pe_module(dcaica_drv
    DLL
    FILE dcaica.drv
    BASE 0x769c0000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${DCAICA_DIR}/dcaica.spec
    OBJECTS sh4_dcaica_drv_objs
    LIBRARIES sh4_um_mmebuddy
    IMPORTS user32 winmm advapi32 msvcrt kernel32 ntdll)
