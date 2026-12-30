#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the command-line utilities of base/applications/cmdutils
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# The unchanged sources, definitions and imports of the upstream
# CMakeLists.txt files, with the conutils objects of boot/sh4/cmd and the
# entry points of boot/sh4/msvcrt. They live on the card and load only when
# cmd runs them. Not built: the ones that need services, scripting or WMI
# (at, schtasks, eventcreate, lodctr, cscript, wscript, wmic, mofcomp,
# certutil, fsutil, dbgprint). After them, the console programs of the
# ReactOS classics (stage 8) from other directories.
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

set(CMDUTILS_DIR ${REACTOS_SOURCE_DIR}/base/applications/cmdutils)
set(CONUTILS_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/conutils)
set(PSEH_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/lib/pseh/include)
set(WINE_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/wine)
set(WINE_BINARY_INCLUDE ${REACTOS_BINARY_DIR}/sdk/include/wine)

#
# sh4_cmdutil(<name> SOURCES <files...> IMPORTS <dlls...>
#             [FILE <file name>] [DIR <directory>] [DEFINITIONS <defs...>]
#             [LIBRARIES <targets...>] [ANSI] [WINE] [OLDNAMES])
# A console program of cmdutils/<name> (or DIR), <name>.exe unless FILE
# says otherwise. SOURCES relative to that directory, or absolute. RC: its
# resource script (<name>.rc), NONE for a program without one. ANSI: a
# main program, not a Unicode wmain one. WINE: the Wine headers first
# (set_wine_module_FIXME). LIBRARIES: more OBJECT libraries, linked as an
# archive (sh4_um_uuid).
#
function(sh4_cmdutil NAME)
    cmake_parse_arguments(U "ANSI;WINE;OLDNAMES" "FILE;DIR;RC" "SOURCES;DEFINITIONS;IMPORTS;LIBRARIES" ${ARGN})
    if(NOT U_FILE)
        set(U_FILE ${NAME}.exe)
    endif()
    if(NOT U_DIR)
        set(U_DIR ${CMDUTILS_DIR}/${NAME})
    endif()
    if(NOT U_RC)
        set(U_RC ${NAME}.rc)
    endif()
    set(_sources)
    foreach(_source ${U_SOURCES})
        if(IS_ABSOLUTE ${_source})
            list(APPEND _sources ${_source})
        else()
            list(APPEND _sources ${U_DIR}/${_source})
        endif()
    endforeach()
    add_library(sh4_${NAME}_objs OBJECT ${_sources})
    if(U_ANSI)
        set(_entry _mainCRTStartup)
        set(_crt sh4_um_maincrt)
    else()
        set(_entry _wmainCRTStartup)
        set(_crt sh4_um_wmaincrt)
        target_compile_definitions(sh4_${NAME}_objs PRIVATE UNICODE _UNICODE)
    endif()
    target_compile_definitions(sh4_${NAME}_objs PRIVATE ${U_DEFINITIONS})
    if(U_WINE)
        target_compile_definitions(sh4_${NAME}_objs PRIVATE __WINESRC__)
        target_include_directories(sh4_${NAME}_objs BEFORE PRIVATE ${WINE_INCLUDE}
            ${WINE_BINARY_INCLUDE})
    endif()
    target_include_directories(sh4_${NAME}_objs PRIVATE ${U_DIR} ${CONUTILS_DIR} ${PSEH_INCLUDE})
    set_target_properties(sh4_${NAME}_objs PROPERTIES SH4_USER_MODE TRUE)
    add_dependencies(sh4_${NAME}_objs psdk xdk)
    if(U_OLDNAMES)
        set(_oldnames OLDNAMES)
    endif()
    set(_resources RESOURCES ${U_DIR}/${U_RC})
    if(U_RC STREQUAL "NONE")
        set(_resources)
    endif()
    sh4_pe_module(${NAME}
        FILE ${U_FILE}
        BASE 0x01000000
        ENTRY ${_entry}
        SUBSYSTEM console
        OBJECTS sh4_${NAME}_objs ${_crt}
        LIBRARIES sh4_conutils_objs ${U_LIBRARIES} sh4_um_wine sh4_um_pseh
        IMPORTS ${U_IMPORTS}
        ${_oldnames}
        ${_resources})
endfunction()

sh4_cmdutil(attrib SOURCES attrib.c IMPORTS msvcrt kernel32)
sh4_cmdutil(chcp FILE chcp.com SOURCES chcp.c IMPORTS msvcrt kernel32)
sh4_cmdutil(clip SOURCES clip.c IMPORTS advapi32 user32 msvcrt kernel32)
sh4_cmdutil(comp SOURCES comp.c IMPORTS msvcrt kernel32)
sh4_cmdutil(doskey SOURCES doskey.c IMPORTS user32 msvcrt kernel32)
sh4_cmdutil(fc SOURCES fc.c texta.c textw.c IMPORTS shlwapi msvcrt kernel32)
sh4_cmdutil(find SOURCES find.c IMPORTS msvcrt kernel32)
sh4_cmdutil(cmd_help FILE help.exe DIR ${CMDUTILS_DIR}/help RC help.rc SOURCES help.c
    IMPORTS msvcrt kernel32)
sh4_cmdutil(hostname SOURCES hostname.c IMPORTS msvcrt kernel32)
sh4_cmdutil(mode FILE mode.com SOURCES mode.c IMPORTS user32 msvcrt kernel32)
sh4_cmdutil(more FILE more.com SOURCES more.c IMPORTS advapi32 msvcrt kernel32)
sh4_cmdutil(reg SOURCES add.c copy.c delete.c export.c import.c query.c reg.c WINE OLDNAMES
    DEFINITIONS _CRT_NON_CONFORMING_SWPRINTFS
    IMPORTS advapi32 advapi32_vista user32 msvcrt kernel32 ntdll)
target_compile_options(sh4_reg_objs PRIVATE -U_WIN32_WINNT -D_WIN32_WINNT=0x600)
sh4_cmdutil(replace SOURCES replace.c util.c IMPORTS msvcrt kernel32)
sh4_cmdutil(sort SOURCES sort.c ANSI IMPORTS msvcrt kernel32)
sh4_cmdutil(taskkill SOURCES taskkill.c WINE IMPORTS user32 msvcrt kernel32 ntdll)
sh4_cmdutil(tasklist SOURCES tasklist.c IMPORTS msvcrt kernel32 ntdll)
sh4_cmdutil(timeout SOURCES timeout.c IMPORTS msvcrt kernel32)
sh4_cmdutil(tree FILE tree.com SOURCES tree.c IMPORTS msvcrt kernel32)
sh4_cmdutil(where SOURCES where.c IMPORTS msvcrt kernel32)
sh4_cmdutil(xcopy SOURCES xcopy.c WINE IMPORTS shell32 user32 msvcrt kernel32 ntdll)

#
# The ReactOS classics (ROADMAP-SH4.md stage 8): the console programs of
# base/applications, base/system and rosapps (modules/rosapps/
# applications), with the sources, definitions and imports of their
# upstream CMakeLists.txt. The network ones (net, whois, finger) are in
# boot/sh4/network, after netapi32.
#
set(APPS_DIR ${REACTOS_SOURCE_DIR}/base/applications)
set(SYSTEM_DIR ${REACTOS_SOURCE_DIR}/base/system)
set(ROSAPPS_DIR ${REACTOS_SOURCE_DIR}/modules/rosapps/applications)

sh4_cmdutil(whoami SOURCES whoami.c IMPORTS advapi32 secur32 msvcrt kernel32)
# label sets the volume label of a drive, the card's too
sh4_cmdutil(label SOURCES label.c IMPORTS msvcrt kernel32)
sh4_cmdutil(sc DIR ${APPS_DIR}/sc
    SOURCES config.c control.c create.c delete.c depend.c description.c failure.c
        misc.c name.c print.c query.c sc.c sdset.c sdshow.c start.c usage.c
    DEFINITIONS DEFINE_GUID
    IMPORTS advapi32 msvcrt kernel32 ntdll)
sh4_cmdutil(shutdown DIR ${APPS_DIR}/shutdown SOURCES gui.c misc.c shutdown.c
    IMPORTS advapi32 powrprof user32 msvcrt kernel32)
sh4_cmdutil(logoff DIR ${APPS_DIR}/logoff SOURCES logoff.c IMPORTS user32 msvcrt kernel32)
sh4_cmdutil(runas DIR ${APPS_DIR}/runas SOURCES runas.c IMPORTS advapi32 msvcrt kernel32)
# findstr: msvcrt's _findfirst fills a _finddata_t of 32-bit times (Wine's
# headers), the SDK's io.h declares it with a 64-bit time_t
sh4_cmdutil(findstr DIR ${APPS_DIR}/findstr SOURCES findstr.c ANSI
    DEFINITIONS _USE_32BIT_TIME_T
    IMPORTS user32 msvcrt kernel32)
sh4_cmdutil(cacls DIR ${APPS_DIR}/cacls SOURCES cacls.c IMPORTS advapi32 msvcrt kernel32)
sh4_cmdutil(subst DIR ${SYSTEM_DIR}/subst SOURCES subst.c IMPORTS msvcrt kernel32)
# systeminfo, with udmihelp and dmilib (SMBIOS), as sysdm.cpl
sh4_cmdutil(systeminfo DIR ${ROSAPPS_DIR}/sysutils/systeminfo
    SOURCES systeminfo.c ${REACTOS_SOURCE_DIR}/sdk/lib/udmihelp/udmihelp.c
        ${REACTOS_SOURCE_DIR}/sdk/lib/dmilib/dmilib.c
    IMPORTS advapi32 netapi32 shlwapi iphlpapi ws2_32 msvcrt kernel32)
target_include_directories(sh4_systeminfo_objs PRIVATE
    ${REACTOS_SOURCE_DIR}/sdk/lib/udmihelp ${REACTOS_SOURCE_DIR}/sdk/lib/dmilib)
sh4_cmdutil(uptime DIR ${ROSAPPS_DIR}/cmdutils/uptime SOURCES uptime.c ANSI
    IMPORTS msvcrt kernel32)
sh4_cmdutil(cat DIR ${ROSAPPS_DIR}/cmdutils/cat SOURCES cat.c ANSI RC NONE
    IMPORTS msvcrt kernel32)
sh4_cmdutil(tee DIR ${ROSAPPS_DIR}/cmdutils/tee SOURCES tee.c ANSI IMPORTS msvcrt kernel32)
# touch, with the getopt of the C runtime library (sdk/lib/crt/misc)
sh4_cmdutil(touch DIR ${ROSAPPS_DIR}/cmdutils/touch
    SOURCES err.c touch.c ${REACTOS_SOURCE_DIR}/sdk/lib/crt/misc/getopt.c ANSI OLDNAMES
    IMPORTS msvcrt kernel32)
# Its BSD code has an "if" whose indentation GCC takes for a mistake
target_compile_options(sh4_touch_objs PRIVATE -Wno-misleading-indentation)

# lz32.dll, the LZ expansion of kernel32 under its Windows 3.1 name (only
# forwarders), and expand, which takes files out of .cab and LZ files
set(LZ32_DIR ${REACTOS_SOURCE_DIR}/dll/win32/lz32)
sh4_pe_module(lz32
    DLL
    FILE lz32.dll
    BASE 0x7a1e0000
    ENTRY 0
    SUBSYSTEM console
    SPEC ${LZ32_DIR}/lz32.spec
    IMPORTS kernel32)
sh4_cmdutil(expand DIR ${SYSTEM_DIR}/expand SOURCES expand.c ANSI
    IMPORTS lz32 setupapi user32 msvcrt kernel32 ntdll)
