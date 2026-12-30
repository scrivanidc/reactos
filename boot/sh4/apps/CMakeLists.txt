#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the Control Panel, its applets and the accessories
#              (ROADMAP-SH4.md stage 1 on)
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# The unchanged sources, definitions and imports of the upstream
# CMakeLists.txt files, as boot/sh4/shell does. The image bases are those
# of sdk/cmake/baseaddress.cmake; programs load at 0x01000000.
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

set(WIN32_DIR ${REACTOS_SOURCE_DIR}/dll/win32)
set(CPL_DIR ${REACTOS_SOURCE_DIR}/dll/cpl)
set(APPS_DIR ${REACTOS_SOURCE_DIR}/base/applications)
set(WINE_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/wine)
set(WINE_BINARY_INCLUDE ${REACTOS_BINARY_DIR}/sdk/include/wine)
set(PSEH_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/lib/pseh/include)
set(ATL_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/atl)
set(CPP_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/c++)
set(IDL_DIR ${REACTOS_SOURCE_DIR}/sdk/include/reactos/idl)
include_directories(${IDL_DIR})   # widl takes the directory's include paths

#
# powrprof.dll (power schemes; sysdm and powercfg import it)
#
set(POWRPROF_DIR ${WIN32_DIR}/powrprof)
add_library(sh4_powrprof_objs OBJECT ${POWRPROF_DIR}/powrprof.c)
target_compile_definitions(sh4_powrprof_objs PRIVATE UNICODE _UNICODE _CRT_NON_CONFORMING_SWPRINTFS)
target_include_directories(sh4_powrprof_objs PRIVATE ${PSEH_INCLUDE})
set_target_properties(sh4_powrprof_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_powrprof_objs psdk xdk)

sh4_pe_module(powrprof
    DLL
    FILE powrprof.dll
    BASE 0x7a1b0000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${POWRPROF_DIR}/powrprof.spec
    OBJECTS sh4_powrprof_objs
    LIBRARIES sh4_um_wine
    IMPORTS advapi32 user32 comctl32 msvcrt kernel32 ntdll
    RESOURCES ${POWRPROF_DIR}/powrprof.rc)

#
# winspool.drv: the spooler client. comdlg32 imports it; without the
# spooler service its RPC calls fail, so there are no printers.
#
set(WINSPOOL_DIR ${REACTOS_SOURCE_DIR}/win32ss/printing/base/winspool)
add_rpc_files(client ${IDL_DIR}/winspool.idl)
sh4_sources_from(WINSPOOL_SOURCE ${WINSPOOL_DIR}/CMakeLists.txt)
add_library(sh4_winspool_objs OBJECT ${WINSPOOL_SOURCE} ${CMAKE_CURRENT_BINARY_DIR}/winspool_c.c)
target_compile_definitions(sh4_winspool_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_winspool_objs PRIVATE ${WINSPOOL_DIR}
    ${REACTOS_SOURCE_DIR}/win32ss/printing/include ${CMAKE_CURRENT_BINARY_DIR} ${IDL_DIR}
    ${PSEH_INCLUDE})
set_target_properties(sh4_winspool_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_winspool_objs psdk xdk)

sh4_pe_module(winspool
    DLL
    FILE winspool.drv
    BASE 0x7b850000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${WINSPOOL_DIR}/winspool.spec
    OBJECTS sh4_winspool_objs
    LIBRARIES sh4_um_wine sh4_um_pseh
    IMPORTS advapi32 gdi32 user32 rpcrt4 msvcrt kernel32 ntdll
    RESOURCES ${WINSPOOL_DIR}/winspool.rc)

#
# comdlg32.dll (common dialogs: open, save, color, font, find, print)
#
set(COMDLG32_DIR ${WIN32_DIR}/comdlg32)
sh4_sources_from(COMDLG32_SOURCE ${COMDLG32_DIR}/CMakeLists.txt)
add_library(sh4_comdlg32_objs OBJECT ${COMDLG32_SOURCE})
target_compile_definitions(sh4_comdlg32_objs PRIVATE _WINE __WINESRC__)
target_include_directories(sh4_comdlg32_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
target_include_directories(sh4_comdlg32_objs PRIVATE ${COMDLG32_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_comdlg32_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_comdlg32_objs psdk xdk wineheaders)

# autocomp.cpp: ATL's atlbase.h, not Wine's
add_library(sh4_comdlg32_autocomp OBJECT ${COMDLG32_DIR}/autocomp.cpp)
target_compile_definitions(sh4_comdlg32_autocomp PRIVATE _WINE _ATL_NO_EXCEPTIONS)
target_compile_options(sh4_comdlg32_autocomp PRIVATE -Wno-overloaded-virtual)
target_include_directories(sh4_comdlg32_autocomp BEFORE PRIVATE ${ATL_DIR} ${WINE_INCLUDE})
target_include_directories(sh4_comdlg32_autocomp PRIVATE ${COMDLG32_DIR} ${CPP_INCLUDE} ${PSEH_INCLUDE})
set_target_properties(sh4_comdlg32_autocomp PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_comdlg32_autocomp psdk xdk)

sh4_pe_module(comdlg32
    DLL
    FILE comdlg32.dll
    BASE 0x7b670000
    ENTRY __DllMainCRTStartup
    SUBSYSTEM console
    SPEC ${COMDLG32_DIR}/comdlg32.spec
    OBJECTS sh4_comdlg32_objs sh4_comdlg32_autocomp
    LIBRARIES sh4_um_crtinit sh4_um_cpprt sh4_um_wine sh4_um_wine_dll_register sh4_um_uuid
              sh4_um_pseh sh4_um_recalloc
    IMPORTS shell32 shlwapi comctl32 winspool user32 gdi32 advapi32 msvcrt kernel32 ntdll
    OLDNAMES
    DELAY_IMPORTS ole32
    RESOURCES ${COMDLG32_DIR}/rsrc.rc)

#
# rundll32.exe and control.exe
#
set(RUNDLL32_DIR ${REACTOS_SOURCE_DIR}/base/system/rundll32)
add_library(sh4_rundll32_objs OBJECT ${RUNDLL32_DIR}/rundll32.c)
target_compile_definitions(sh4_rundll32_objs PRIVATE UNICODE _UNICODE)
set_target_properties(sh4_rundll32_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_rundll32_objs psdk xdk)

sh4_pe_module(rundll32
    FILE rundll32.exe
    BASE 0x01000000
    ENTRY _wWinMainCRTStartup
    SUBSYSTEM windows
    OBJECTS sh4_rundll32_objs
    LIBRARIES sh4_um_crtinit
    IMPORTS user32 msvcrt kernel32 ntdll
    RESOURCES ${RUNDLL32_DIR}/rundll32.rc)

set(CONTROL_DIR ${APPS_DIR}/control)
add_library(sh4_control_objs OBJECT ${CONTROL_DIR}/control.c)
target_compile_definitions(sh4_control_objs PRIVATE UNICODE _UNICODE)
set_target_properties(sh4_control_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_control_objs psdk xdk)

sh4_pe_module(control
    FILE control.exe
    BASE 0x01000000
    ENTRY _wWinMainCRTStartup
    SUBSYSTEM windows
    OBJECTS sh4_control_objs
    LIBRARIES sh4_um_crtinit sh4_um_uuid
    IMPORTS advapi32 shell32 shlwapi user32 msvcrt kernel32
    DELAY_IMPORTS ole32
    RESOURCES ${CONTROL_DIR}/control.rc)

#
# sysdm.cpl (System Properties), with udmihelp and dmilib (SMBIOS)
#
set(SYSDM_DIR ${CPL_DIR}/sysdm)
sh4_sources_from(SYSDM_SOURCE ${SYSDM_DIR}/CMakeLists.txt)
add_library(sh4_sysdm_objs OBJECT ${SYSDM_SOURCE}
    ${REACTOS_SOURCE_DIR}/sdk/lib/udmihelp/udmihelp.c
    ${REACTOS_SOURCE_DIR}/sdk/lib/dmilib/dmilib.c)
target_compile_definitions(sh4_sysdm_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_sysdm_objs PRIVATE ${SYSDM_DIR}
    ${REACTOS_SOURCE_DIR}/sdk/lib/udmihelp ${REACTOS_SOURCE_DIR}/sdk/lib/dmilib ${PSEH_INCLUDE})
set_target_properties(sh4_sysdm_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_sysdm_objs psdk xdk)

sh4_pe_module(sysdm
    DLL
    FILE sysdm.cpl
    BASE 0x70a30000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${SYSDM_DIR}/sysdm.spec
    OBJECTS sh4_sysdm_objs
    LIBRARIES sh4_um_uuid sh4_um_pseh
    IMPORTS advapi32 setupapi user32 gdi32 comctl32 comdlg32 msimg32 shell32 shlwapi ole32
            powrprof msvcrt kernel32 ntdll
    RESOURCES ${SYSDM_DIR}/sysdm.rc)

#
# console.dll (console window properties: options, font, layout,
# colors), with the concfg settings library of consrv. It is listed under
# the Control Panel's Cpls key, and a console window's Properties loads it
# into the console program.
#
set(CONSOLE_DIR ${CPL_DIR}/console)
set(CONCFG_DIR ${REACTOS_SOURCE_DIR}/win32ss/user/winsrv/concfg)
sh4_sources_from(CONSOLE_SOURCE ${CONSOLE_DIR}/CMakeLists.txt)
add_library(sh4_console_objs OBJECT ${CONSOLE_SOURCE} ${CONCFG_DIR}/font.c ${CONCFG_DIR}/settings.c)
target_compile_definitions(sh4_console_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_console_objs PRIVATE ${CONSOLE_DIR} ${CONCFG_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_console_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_console_objs psdk xdk)

sh4_pe_module(console
    DLL
    FILE console.dll
    BASE 0x78900000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${CONSOLE_DIR}/console.spec
    OBJECTS sh4_console_objs
    LIBRARIES sh4_um_pseh
    IMPORTS advapi32 user32 gdi32 comctl32 msvcrt kernel32 ntdll
    RESOURCES ${CONSOLE_DIR}/console.rc)

#
# access.cpl (Accessibility Options)
#
set(ACCESS_DIR ${CPL_DIR}/access)
sh4_sources_from(ACCESS_SOURCE ${ACCESS_DIR}/CMakeLists.txt)
add_library(sh4_access_objs OBJECT ${ACCESS_SOURCE})
target_compile_definitions(sh4_access_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_access_objs PRIVATE ${ACCESS_DIR})
set_target_properties(sh4_access_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_access_objs psdk xdk)

sh4_pe_module(access
    DLL
    FILE access.cpl
    BASE 0x79500000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${ACCESS_DIR}/access.spec
    OBJECTS sh4_access_objs
    IMPORTS user32 gdi32 advapi32 comctl32 msvcrt kernel32
    RESOURCES ${ACCESS_DIR}/access.rc)

#
# intl.cpl (Regional and Language Options)
#
set(INTL_DIR ${CPL_DIR}/intl)
sh4_sources_from(INTL_SOURCE ${INTL_DIR}/CMakeLists.txt)
add_library(sh4_intl_objs OBJECT ${INTL_SOURCE})
target_compile_definitions(sh4_intl_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_intl_objs PRIVATE ${INTL_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_intl_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_intl_objs psdk xdk)

sh4_pe_module(intl
    DLL
    FILE intl.cpl
    BASE 0x749d0000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${INTL_DIR}/intl.spec
    OBJECTS sh4_intl_objs
    IMPORTS user32 comctl32 advapi32 setupapi shlwapi shell32 msvcrt kernel32 ntdll
    RESOURCES ${INTL_DIR}/intl.rc)

#
# input.dll (Text Services and Input Languages: keyboard layouts; the
# Languages page of intl.cpl opens it)
#
set(INPUT_DIR ${CPL_DIR}/input)
sh4_sources_from(INPUT_SOURCE ${INPUT_DIR}/CMakeLists.txt)
add_library(sh4_input_objs OBJECT ${INPUT_SOURCE})
target_compile_definitions(sh4_input_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_input_objs PRIVATE ${INPUT_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_input_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_input_objs psdk xdk)

sh4_pe_module(input
    DLL
    FILE input.dll
    BASE 0x74a90000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${INPUT_DIR}/input.spec
    OBJECTS sh4_input_objs
    IMPORTS advapi32 user32 comctl32 gdi32 msvcrt kernel32 setupapi
    RESOURCES ${INPUT_DIR}/input.rc)

#
# getuname.dll (Unicode character names: Character Map)
#
set(GETUNAME_DIR ${WIN32_DIR}/getuname)
add_library(sh4_getuname_objs OBJECT ${GETUNAME_DIR}/getuname.c)
target_compile_definitions(sh4_getuname_objs PRIVATE UNICODE _UNICODE)
set_target_properties(sh4_getuname_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_getuname_objs psdk xdk)

sh4_pe_module(getuname
    DLL
    FILE getuname.dll
    BASE 0x750b0000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${GETUNAME_DIR}/getuname.spec
    OBJECTS sh4_getuname_objs
    IMPORTS user32 msvcrt kernel32 ntdll
    RESOURCES ${GETUNAME_DIR}/getuname.rc)

#
# Accessories (ROADMAP-SH4.md stage 2). Each program is an upstream
# directory of base/applications built unchanged: sh4_accessory(<name>
# <directory> <entry> [CXX] [SOURCES ...] [DEFINITIONS ...] [LIBRARIES ...]
# IMPORTS ... [DELAY_IMPORTS ...] [RC <.rc files>] [FILE <file name>]).
# SOURCES replaces the source list of the upstream CMakeLists.txt, for one
# that names its files in add_executable; RC defaults to rsrc.rc, FILE to
# <name>.exe. The entry point is the GUI
# startup of boot/sh4/cpprt (_wWinMainCRTStartup or _WinMainCRTStartup).
#
function(sh4_accessory NAME DIR ENTRY)
    cmake_parse_arguments(ACC "CXX;EXCEPTIONS;OLDNAMES" "FILE" "SOURCES;DEFINITIONS;LIBRARIES;IMPORTS;DELAY_IMPORTS;RC" ${ARGN})
    # EXCEPTIONS: C++ with exceptions and RTTI (boot/sh4/cpprt)
    # OLDNAMES: the old C runtime names (isatty), as sh4_pe_module has them
    set(_cxx_objects)
    set(_cxx_libraries sh4_um_crtinit)
    set(_cxx_archives)
    if(ACC_EXCEPTIONS)
        set(ACC_CXX TRUE)
        set(_cxx_objects ${SH4_CXX_EH_OBJECTS})
        set(_cxx_libraries ${SH4_CXX_EH_LIBRARIES})
        set(_cxx_archives ARCHIVES ${SH4_CXX_EH_ARCHIVES})
    endif()
    if(ACC_SOURCES)
        set(_source ${ACC_SOURCES})
    elseif(ACC_CXX)
        sh4_sources_from(_source ${DIR}/CMakeLists.txt CXX)
    else()
        sh4_sources_from(_source ${DIR}/CMakeLists.txt)
    endif()
    add_library(sh4_${NAME}_objs OBJECT ${_source})
    target_compile_definitions(sh4_${NAME}_objs PRIVATE ${ACC_DEFINITIONS})
    target_include_directories(sh4_${NAME}_objs PRIVATE ${DIR} ${PSEH_INCLUDE})
    if(ACC_EXCEPTIONS)
        sh4_cxx_exceptions(sh4_${NAME}_objs)
    elseif(ACC_CXX)
        target_include_directories(sh4_${NAME}_objs PRIVATE ${CPP_INCLUDE})
    endif()
    set_target_properties(sh4_${NAME}_objs PROPERTIES SH4_USER_MODE TRUE)
    add_dependencies(sh4_${NAME}_objs psdk xdk)
    if(NOT ACC_RC)
        set(ACC_RC ${DIR}/rsrc.rc)
    endif()
    if(ACC_DELAY_IMPORTS)
        set(_delay DELAY_IMPORTS ${ACC_DELAY_IMPORTS})
    endif()
    set(_oldnames)
    if(ACC_OLDNAMES)
        set(_oldnames OLDNAMES)
    endif()
    if(NOT ACC_FILE)
        set(ACC_FILE ${NAME}.exe)
    endif()
    sh4_pe_module(${NAME}
        FILE ${ACC_FILE}
        BASE 0x01000000
        ENTRY ${ENTRY}
        SUBSYSTEM windows
        OBJECTS sh4_${NAME}_objs ${_cxx_objects}
        LIBRARIES ${_cxx_libraries} ${ACC_LIBRARIES}
        ${_cxx_archives}
        IMPORTS ${ACC_IMPORTS}
        ${_delay}
        ${_oldnames}
        RESOURCES ${ACC_RC})
endfunction()

# hhctrl.ocx (HTML Help) is not built: the Clipboard Viewer delay-loads
# it, so only its Help menu fails. Calculator loads it by name.
sh4_pe_declare_import(hhctrl hhctrl.ocx ${WIN32_DIR}/hhctrl.ocx/hhctrl.ocx.spec)

sh4_accessory(notepad ${APPS_DIR}/notepad _wWinMainCRTStartup
    DEFINITIONS UNICODE _UNICODE _DEBUG=1
    IMPORTS user32 gdi32 comctl32 comdlg32 advapi32 shell32 msvcrt kernel32)

sh4_accessory(calc ${APPS_DIR}/calc _wWinMainCRTStartup
    DEFINITIONS UNICODE _UNICODE
    IMPORTS advapi32 comctl32 user32 shell32 gdi32 msvcrt kernel32
    RC ${APPS_DIR}/calc/resource.rc)

sh4_accessory(charmap ${APPS_DIR}/charmap _wWinMainCRTStartup
    DEFINITIONS UNICODE _UNICODE
    IMPORTS getuname advapi32 user32 gdi32 comctl32 msvcrt kernel32
    RC ${APPS_DIR}/charmap/charmap.rc)

sh4_accessory(winver ${APPS_DIR}/winver _wWinMainCRTStartup
    DEFINITIONS UNICODE _UNICODE
    IMPORTS advapi32 user32 shell32 comctl32 msvcrt kernel32
    RC ${APPS_DIR}/winver/winver.rc)

sh4_accessory(regedit ${APPS_DIR}/regedit _wWinMainCRTStartup
    DEFINITIONS UNICODE _UNICODE _DEBUG=1 _CRT_NON_CONFORMING_SWPRINTFS
    LIBRARIES sh4_um_uuid sh4_um_wine
    IMPORTS user32 gdi32 advapi32 ole32 shell32 comctl32 comdlg32 shlwapi msvcrt kernel32 ntdll
    RC ${APPS_DIR}/regedit/regedit.rc)

sh4_accessory(taskmgr ${APPS_DIR}/taskmgr _wWinMainCRTStartup
    DEFINITIONS UNICODE _UNICODE
    IMPORTS advapi32 user32 gdi32 shell32 shlwapi comctl32 msvcrt kernel32 ntdll
    RC ${APPS_DIR}/taskmgr/taskmgr.rc)

# write.exe starts WordPad (stage 3)
sh4_accessory(write ${APPS_DIR}/write _wWinMainCRTStartup
    SOURCES ${APPS_DIR}/write/write.c
    DEFINITIONS UNICODE _UNICODE
    IMPORTS user32 gdi32 msvcrt kernel32)

sh4_accessory(magnify ${APPS_DIR}/magnify _WinMainCRTStartup
    LIBRARIES sh4_um_winmaincrt
    IMPORTS user32 gdi32 comctl32 advapi32 shell32 msvcrt kernel32
    RC ${APPS_DIR}/magnify/magnify.rc)

sh4_accessory(fontview ${APPS_DIR}/fontview _wWinMainCRTStartup
    DEFINITIONS UNICODE _UNICODE
    IMPORTS comdlg32 gdi32 shell32 user32 msvcrt kernel32 advapi32
    RC ${APPS_DIR}/fontview/fontview.rc)

sh4_accessory(clipbrd ${APPS_DIR}/clipbrd _wWinMainCRTStartup
    DEFINITIONS UNICODE _UNICODE
    IMPORTS user32 gdi32 comdlg32 shell32 msvcrt kernel32
    DELAY_IMPORTS hhctrl
    RC ${APPS_DIR}/clipbrd/clipbrd.rc)

#
# cards.dll and cardlib (the card games' bitmaps and engine), Solitaire
# and Spider
#
set(CARDS_DIR ${WIN32_DIR}/cards)
add_library(sh4_cards_objs OBJECT ${CARDS_DIR}/cards.c)
target_compile_definitions(sh4_cards_objs PRIVATE UNICODE _UNICODE CARDSTYLE_DEFAULT)
set_target_properties(sh4_cards_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_cards_objs psdk xdk)

sh4_pe_module(cards
    DLL
    FILE cards.dll
    BASE 0x78b60000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${CARDS_DIR}/cards.spec
    OBJECTS sh4_cards_objs
    IMPORTS user32 gdi32 msvcrt kernel32
    RESOURCES ${CARDS_DIR}/cards.rc)

set(CARDLIB_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/3rdparty/cardlib)
sh4_sources_from(CARDLIB_SOURCE ${CARDLIB_DIR}/CMakeLists.txt CXX)
add_library(sh4_cardlib OBJECT ${CARDLIB_SOURCE})
target_compile_definitions(sh4_cardlib PRIVATE UNICODE _UNICODE)
target_compile_options(sh4_cardlib PRIVATE -Wno-unused-but-set-variable)
target_include_directories(sh4_cardlib PRIVATE ${CARDLIB_DIR} ${CPP_INCLUDE})
set_target_properties(sh4_cardlib PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_cardlib psdk xdk)

foreach(GAME sol spider)
    if(GAME STREQUAL sol)
        set(GAME_DIR ${APPS_DIR}/games/solitaire)
    else()
        set(GAME_DIR ${APPS_DIR}/games/spider)
    endif()
    sh4_accessory(${GAME} ${GAME_DIR} _wWinMainCRTStartup CXX
        DEFINITIONS UNICODE _UNICODE
        LIBRARIES sh4_cardlib sh4_um_cpprt
        IMPORTS advapi32 comctl32 shell32 user32 gdi32 msvcrt kernel32)
    target_include_directories(sh4_${GAME}_objs PRIVATE ${CARDLIB_DIR})
endforeach()

#
# riched20.dll (Rich Edit 2.0; ROADMAP-SH4.md stage 3, built early for the
# Character Map, whose dialog holds a RichEdit20W control). Its type
# library goes in the resources (sh4_typelib of boot/sh4/shell).
#
set(RICHED20_DIR ${WIN32_DIR}/riched20)
set(RICHED20_GEN ${CMAKE_CURRENT_BINARY_DIR}/riched20_gen)
sh4_typelib(sh4_riched20_tlb ${RICHED20_GEN}/riched_tom.tlb ${RICHED20_DIR}/riched_tom.idl)

sh4_sources_from(RICHED20_SOURCE ${RICHED20_DIR}/CMakeLists.txt)
add_library(sh4_riched20_objs OBJECT ${RICHED20_SOURCE})
target_compile_definitions(sh4_riched20_objs PRIVATE _WINE __WINESRC__)
target_include_directories(sh4_riched20_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
target_include_directories(sh4_riched20_objs PRIVATE ${RICHED20_DIR} ${RICHED20_GEN} ${PSEH_INCLUDE})
set_target_properties(sh4_riched20_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_riched20_objs psdk xdk wineheaders sh4_riched20_tlb)

sh4_pe_module(riched20
    DLL
    FILE riched20.dll
    BASE 0x79ce0000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${RICHED20_DIR}/riched20.spec
    OBJECTS sh4_riched20_objs
    LIBRARIES sh4_um_wine sh4_um_uuid
    IMPORTS ole32 oleaut32 usp10 imm32 user32 gdi32 msvcrt kernel32 ntdll
    OLDNAMES
    RESOURCES ${RICHED20_DIR}/version.rc
    RC_DEPENDS ${RICHED20_GEN}/riched_tom.tlb)

#
# riched32.dll (Rich Edit 1.0) and msftedit.dll (Rich Edit 4.1): thin
# layers over riched20 (ROADMAP-SH4.md stage 3)
#
foreach(_richedit riched32 msftedit)
    if(_richedit STREQUAL riched32)
        set(_dir ${WIN32_DIR}/riched32)
        set(_source ${_dir}/richedit.c)
        set(_base 0x71580000)
        set(_imports riched20 user32 msvcrt kernel32 ntdll)
    else()
        set(_dir ${WIN32_DIR}/msftedit)
        set(_source ${_dir}/msftedit_main.c)
        set(_base 0x73690000)
        set(_imports riched20 msvcrt kernel32 ntdll)
    endif()
    add_library(sh4_${_richedit}_objs OBJECT ${_source})
    target_compile_definitions(sh4_${_richedit}_objs PRIVATE _WINE __WINESRC__)
    target_include_directories(sh4_${_richedit}_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
    target_include_directories(sh4_${_richedit}_objs PRIVATE ${_dir} ${PSEH_INCLUDE})
    set_target_properties(sh4_${_richedit}_objs PROPERTIES SH4_USER_MODE TRUE)
    add_dependencies(sh4_${_richedit}_objs psdk xdk wineheaders)

    sh4_pe_module(${_richedit}
        DLL
        FILE ${_richedit}.dll
        BASE ${_base}
        ENTRY _DllMain
        SUBSYSTEM windows
        SPEC ${_dir}/${_richedit}.spec
        OBJECTS sh4_${_richedit}_objs
        LIBRARIES sh4_um_wine sh4_um_uuid
        IMPORTS ${_imports}
        RESOURCES ${_dir}/version.rc)
endforeach()

#
# WordPad (an ANSI WinMain; loads riched20 by name)
#
sh4_accessory(wordpad ${APPS_DIR}/wordpad _WinMainCRTStartup
    LIBRARIES sh4_um_winmaincrt sh4_um_wine sh4_um_uuid
    IMPORTS comdlg32 ole32 shell32 user32 gdi32 advapi32 comctl32 msvcrt kernel32 ntdll)
target_include_directories(sh4_wordpad_objs PRIVATE ${REACTOS_SOURCE_DIR}/sdk/include)

#
# main.cpl (Mouse, Keyboard). Its Hardware tabs are devmgr's (built in
# boot/sh4/system), delay-loaded: only opening a tab loads it.
#
set(MAIN_DIR ${CPL_DIR}/main)
sh4_sources_from(MAIN_SOURCE ${MAIN_DIR}/CMakeLists.txt)
add_library(sh4_main_objs OBJECT ${MAIN_SOURCE})
target_compile_definitions(sh4_main_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_main_objs PRIVATE ${MAIN_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_main_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_main_objs psdk xdk)

sh4_pe_module(main
    DLL
    FILE main.cpl
    BASE 0x73e40000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${MAIN_DIR}/main.spec
    OBJECTS sh4_main_objs
    LIBRARIES sh4_um_uuid
    IMPORTS advapi32 user32 comctl32 comdlg32 shell32 gdi32 msvcrt kernel32
    DELAY_IMPORTS devmgr
    RESOURCES ${MAIN_DIR}/main.rc)

#
# regsvr32.exe (registers and unregisters COM DLLs)
#
set(REGSVR32_DIR ${REACTOS_SOURCE_DIR}/base/system/regsvr32)
sh4_accessory(regsvr32 ${REGSVR32_DIR} _wWinMainCRTStartup
    SOURCES ${REGSVR32_DIR}/regsvr32.c
    DEFINITIONS UNICODE _UNICODE
    IMPORTS user32 shell32 ole32 msvcrt kernel32 ntdll
    RC ${REGSVR32_DIR}/regsvr32.rc)

#
# logon.scr, the ReactOS logo screen saver, with the scrnsave library
# (Display Properties > Screen Saver lists and previews it; 3dtext needs
# OpenGL)
#
set(LOGON_DIR ${APPS_DIR}/screensavers/logon)
add_library(sh4_logon_objs OBJECT ${LOGON_DIR}/logon.c
    ${REACTOS_SOURCE_DIR}/sdk/lib/scrnsave/scrnsave.c)
target_compile_definitions(sh4_logon_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_logon_objs PRIVATE ${LOGON_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_logon_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_logon_objs psdk xdk)

sh4_pe_module(logon
    FILE logon.scr
    BASE 0x01000000
    ENTRY _wWinMainCRTStartup
    SUBSYSTEM windows
    OBJECTS sh4_logon_objs
    LIBRARIES sh4_um_crtinit
    IMPORTS user32 gdi32 msvcrt kernel32
    RESOURCES ${LOGON_DIR}/logon.rc)

#
# The GDI screen savers of rosapps (stage 8): mazescr, starfield, circles
# and blankscr with the scrnsave library, matrix with its own window code;
# Display Properties > Screen Saver lists them as logon.scr.
# sh4_screensaver(<name> SOURCES <files...> RC <.rc file> IMPORTS <dlls...>
# [SCRNSAVE]): modules/rosapps/applications/screensavers/<name> as
# <name>.scr, a Unicode program.
#
set(SCREENSAVERS_DIR ${REACTOS_SOURCE_DIR}/modules/rosapps/applications/screensavers)
function(sh4_screensaver NAME)
    cmake_parse_arguments(S "SCRNSAVE" "RC" "SOURCES;IMPORTS" ${ARGN})
    set(_dir ${SCREENSAVERS_DIR}/${NAME})
    set(_sources)
    foreach(_source ${S_SOURCES})
        list(APPEND _sources ${_dir}/${_source})
    endforeach()
    if(S_SCRNSAVE)
        list(APPEND _sources ${REACTOS_SOURCE_DIR}/sdk/lib/scrnsave/scrnsave.c)
    endif()
    add_library(sh4_${NAME}_objs OBJECT ${_sources})
    target_compile_definitions(sh4_${NAME}_objs PRIVATE UNICODE _UNICODE)
    target_include_directories(sh4_${NAME}_objs PRIVATE ${_dir} ${PSEH_INCLUDE})
    set_target_properties(sh4_${NAME}_objs PROPERTIES SH4_USER_MODE TRUE)
    add_dependencies(sh4_${NAME}_objs psdk xdk)
    sh4_pe_module(${NAME}
        FILE ${NAME}.scr
        BASE 0x01000000
        ENTRY _wWinMainCRTStartup
        SUBSYSTEM windows
        OBJECTS sh4_${NAME}_objs
        LIBRARIES sh4_um_crtinit
        IMPORTS ${S_IMPORTS}
        RESOURCES ${_dir}/${S_RC})
endfunction()

sh4_screensaver(mazescr SOURCES maze.c RC maze.rc SCRNSAVE
    IMPORTS user32 gdi32 advapi32 msvcrt kernel32)
sh4_screensaver(starfield SOURCES screensaver.c RC starfield.rc SCRNSAVE
    IMPORTS user32 gdi32 msvcrt kernel32)
sh4_screensaver(circles SOURCES circles.c RC circles.rc SCRNSAVE
    IMPORTS user32 gdi32 msvcrt kernel32)
sh4_screensaver(blankscr SOURCES scrnsave.c RC scrnsave.rc SCRNSAVE
    IMPORTS user32 gdi32 msvcrt kernel32)
sh4_screensaver(matrix
    SOURCES config.c matrix.c message.c password.c screensave.c settings.c RC rsrc.rc
    IMPORTS user32 gdi32 winspool advapi32 comctl32 comdlg32 shell32 msvcrt kernel32)

#
# extrac32 (it takes files out of .cab archives, as Windows' Setup and
# Explorer call it) and screenshot (rosapps: the screen or a window to a
# .bmp file), the GUI programs of the ReactOS classics (stage 8)
#
set(EXTRAC32_DIR ${APPS_DIR}/extrac32)
add_library(sh4_extrac32_objs OBJECT ${EXTRAC32_DIR}/extrac32.c)
target_compile_definitions(sh4_extrac32_objs PRIVATE UNICODE _UNICODE __WINESRC__)
target_include_directories(sh4_extrac32_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
target_include_directories(sh4_extrac32_objs PRIVATE ${EXTRAC32_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_extrac32_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_extrac32_objs psdk xdk)

sh4_pe_module(extrac32
    FILE extrac32.exe
    BASE 0x01000000
    ENTRY _wWinMainCRTStartup
    SUBSYSTEM windows
    OBJECTS sh4_extrac32_objs
    LIBRARIES sh4_um_crtinit sh4_um_wine
    IMPORTS shell32 setupapi shlwapi user32 msvcrt kernel32 ntdll)

set(SCREENSHOT_DIR ${REACTOS_SOURCE_DIR}/modules/rosapps/applications/sysutils/screenshot)
add_library(sh4_screenshot_objs OBJECT ${SCREENSHOT_DIR}/screenshot.c)
target_compile_definitions(sh4_screenshot_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_screenshot_objs PRIVATE ${SCREENSHOT_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_screenshot_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_screenshot_objs psdk xdk)

sh4_pe_module(screenshot
    FILE screenshot.exe
    BASE 0x01000000
    ENTRY _wWinMainCRTStartup
    SUBSYSTEM windows
    OBJECTS sh4_screenshot_objs
    LIBRARIES sh4_um_crtinit
    IMPORTS user32 gdi32 comdlg32 msvcrt kernel32
    RESOURCES ${SCREENSHOT_DIR}/screenshot.rc)
