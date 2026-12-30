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

#
# winejoystick.drv: the joystick driver that winmm opens for joyGetPos(Ex)
# and joyGetDevCaps (by that name, as Wine's), our own: the Dreamcast
# controllers, through dcmaple.sys (\\.\DcJoystick, drivers/sh4/dcjoy.h)
#
set(DCJOYSTICK_DIR ${WIN32_DIR}/dcjoystick)
add_library(sh4_winejoystick_drv_objs OBJECT ${DCJOYSTICK_DIR}/dcjoystick.c)
target_compile_definitions(sh4_winejoystick_drv_objs PRIVATE UNICODE _UNICODE)
set_target_properties(sh4_winejoystick_drv_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_winejoystick_drv_objs psdk xdk)

sh4_pe_module(winejoystick_drv
    DLL
    FILE winejoystick.drv
    BASE 0x79fe0000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${DCJOYSTICK_DIR}/dcjoystick.spec
    OBJECTS sh4_winejoystick_drv_objs
    IMPORTS winmm user32 kernel32 ntdll)

#
# The multimedia programs and their DLLs: the sound control panel, the
# volume control, the sound recorder (playback only: the Dreamcast has no
# audio input), the media player through MCI (mciwave for WAV, mciavi32 on
# msvfw32 for AVI, with the Cinepak, RLE and Video 1 codecs the registry's
# Drivers32 vidc.* values name), and two programs that play sounds.
# The registry already names the MCI drivers (MCI32: WaveAudio, AVIVideo).
#
set(CPL_DIR ${REACTOS_SOURCE_DIR}/dll/cpl)
set(APPS_DIR ${REACTOS_SOURCE_DIR}/base/applications)

# The object library of a DLL as upstream builds it; WINE: as
# set_wine_module(_FIXME), the Wine headers first and __WINESRC__
function(sh4_media_objs NAME DIR)
    cmake_parse_arguments(M "WINE" "" "SOURCES;DEFINITIONS;OPTIONS" ${ARGN})
    if(M_SOURCES)
        set(_source ${M_SOURCES})
    else()
        sh4_sources_from(_source ${DIR}/CMakeLists.txt)
    endif()
    add_library(sh4_${NAME}_objs OBJECT ${_source})
    target_compile_definitions(sh4_${NAME}_objs PRIVATE ${M_DEFINITIONS})
    if(M_OPTIONS)
        target_compile_options(sh4_${NAME}_objs PRIVATE ${M_OPTIONS})
    endif()
    if(M_WINE)
        target_compile_definitions(sh4_${NAME}_objs PRIVATE __WINESRC__)
        target_include_directories(sh4_${NAME}_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
        add_dependencies(sh4_${NAME}_objs wineheaders)
    endif()
    target_include_directories(sh4_${NAME}_objs PRIVATE ${DIR} ${PSEH_INCLUDE})
    set_target_properties(sh4_${NAME}_objs PROPERTIES SH4_USER_MODE TRUE)
    add_dependencies(sh4_${NAME}_objs psdk xdk)
endfunction()

#
# mmsys.cpl (Sounds and Audio Devices). The device manager (its Hardware
# page) is delay-loaded: only that page loads it.
#
set(MMSYS_DIR ${CPL_DIR}/mmsys)
sh4_media_objs(mmsys ${MMSYS_DIR} DEFINITIONS UNICODE _UNICODE)
sh4_pe_module(mmsys
    DLL
    FILE mmsys.cpl
    BASE 0x75ff0000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${MMSYS_DIR}/mmsys.spec
    OBJECTS sh4_mmsys_objs
    IMPORTS user32 comctl32 gdi32 winmm advapi32 shell32 setupapi shlwapi comdlg32 msvcrt kernel32 ntdll
    DELAY_IMPORTS devmgr
    RESOURCES ${MMSYS_DIR}/mmsys.rc)

#
# joy.cpl (Game Controllers): the controllers that winmm has, and a test
# page of each one (axes, triggers, point of view, buttons)
#
set(JOY_DIR ${CPL_DIR}/joy)
sh4_media_objs(joy ${JOY_DIR} SOURCES ${JOY_DIR}/joy.c DEFINITIONS UNICODE _UNICODE)
sh4_pe_module(joy
    DLL
    FILE joy.cpl
    BASE 0x79fc0000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${JOY_DIR}/joy.spec
    OBJECTS sh4_joy_objs
    LIBRARIES sh4_um_uuid
    IMPORTS user32 comctl32 gdi32 winmm ole32 shell32 msvcrt kernel32 ntdll
    RESOURCES ${JOY_DIR}/joy.rc)

#
# MCI: mciwave.dll (WAV), msvfw32.dll (Video for Windows: codecs, DrawDib,
# MCIWnd), mciavi32.dll (AVI) and the video codecs
#
set(MCIWAVE_DIR ${WIN32_DIR}/mciwave)
# (mciwave.c calls malloc without stdlib.h, an error for this compiler)
sh4_media_objs(mciwave ${MCIWAVE_DIR} WINE DEFINITIONS _WINE OPTIONS -Wno-overflow -include stdlib.h)
sh4_pe_module(mciwave
    DLL
    FILE mciwave.dll
    BASE 0x76920000
    ENTRY 0
    SUBSYSTEM console
    SPEC ${MCIWAVE_DIR}/mciwave.spec
    OBJECTS sh4_mciwave_objs
    LIBRARIES sh4_um_wine
    IMPORTS user32 winmm msvcrt kernel32 ntdll
    OLDNAMES)

set(MSVFW32_DIR ${WIN32_DIR}/msvfw32)
sh4_media_objs(msvfw32 ${MSVFW32_DIR} WINE DEFINITIONS _WINE)
sh4_pe_module(msvfw32
    DLL
    FILE msvfw32.dll
    BASE 0x75a30000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${MSVFW32_DIR}/msvfw32.spec
    OBJECTS sh4_msvfw32_objs
    LIBRARIES sh4_um_wine
    IMPORTS winmm comctl32 user32 gdi32 advapi32 msvcrt kernel32 ntdll
    OLDNAMES
    RESOURCES ${MSVFW32_DIR}/rsrc.rc)

set(MCIAVI32_DIR ${WIN32_DIR}/mciavi32)
sh4_media_objs(mciavi32 ${MCIAVI32_DIR} WINE)
sh4_pe_module(mciavi32
    DLL
    FILE mciavi32.dll
    BASE 0x76930000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${MCIAVI32_DIR}/mciavi32.spec
    OBJECTS sh4_mciavi32_objs
    LIBRARIES sh4_um_wine
    IMPORTS msvfw32 winmm user32 gdi32 msvcrt kernel32_vista kernel32 ntdll
    OLDNAMES
    RESOURCES ${MCIAVI32_DIR}/mciavi_res.rc)

foreach(CODEC iccvid msrle32 msvidc32)
    string(TOUPPER ${CODEC} _upper)
    set(${_upper}_DIR ${WIN32_DIR}/${CODEC})
    if(CODEC STREQUAL msvidc32)
        sh4_media_objs(${CODEC} ${WIN32_DIR}/${CODEC} WINE DEFINITIONS _WINE)
    else()
        sh4_media_objs(${CODEC} ${WIN32_DIR}/${CODEC} WINE)
    endif()
    if(CODEC STREQUAL msrle32)
        set(_codec_imports winmm user32 msvcrt kernel32 ntdll)
    else()
        set(_codec_imports user32 msvcrt kernel32 ntdll)
    endif()
    sh4_pe_module(${CODEC}
        DLL
        FILE ${CODEC}.dll
        BASE 0x73c00000
        ENTRY _DllMain
        SUBSYSTEM console
        SPEC ${WIN32_DIR}/${CODEC}/${CODEC}.spec
        OBJECTS sh4_${CODEC}_objs
        LIBRARIES sh4_um_wine
        IMPORTS ${_codec_imports}
        RESOURCES ${WIN32_DIR}/${CODEC}/rsrc.rc)
endforeach()

#
# The programs (sh4_accessory, boot/sh4/apps)
#
sh4_accessory(sndvol32 ${APPS_DIR}/sndvol32 _wWinMainCRTStartup
    DEFINITIONS UNICODE _UNICODE
    IMPORTS user32 advapi32 gdi32 comctl32 shell32 winmm msvcrt kernel32 ntdll
    RC ${APPS_DIR}/sndvol32/sndvol32.rc)

sh4_accessory(sndrec32 ${APPS_DIR}/sndrec32 _wWinMainCRTStartup CXX
    DEFINITIONS UNICODE _UNICODE
    LIBRARIES sh4_um_cpprt
    IMPORTS winmm user32 msacm32 comctl32 comdlg32 gdi32 shell32 msvcrt kernel32)

sh4_accessory(mplay32 ${APPS_DIR}/mplay32 _wWinMainCRTStartup
    SOURCES ${APPS_DIR}/mplay32/mplay32.c
    DEFINITIONS UNICODE _UNICODE
    IMPORTS advapi32 comctl32 comdlg32 user32 gdi32 winmm shell32 msvcrt kernel32
    RC ${APPS_DIR}/mplay32/mplay32.rc)

sh4_accessory(winmine ${APPS_DIR}/games/winmine _wWinMainCRTStartup
    DEFINITIONS UNICODE _UNICODE
    LIBRARIES sh4_um_wine
    IMPORTS user32 gdi32 advapi32 shell32 winmm msvcrt kernel32 ntdll)

sh4_accessory(osk ${APPS_DIR}/osk _wWinMainCRTStartup
    DEFINITIONS UNICODE _UNICODE
    IMPORTS comdlg32 winmm shell32 user32 gdi32 advapi32 comctl32 msvcrt kernel32 ntdll
    RC ${APPS_DIR}/osk/osk.rc)
