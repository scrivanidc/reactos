#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the command-line utilities of base/applications/cmdutils
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# The unchanged sources, definitions and imports of the upstream
# CMakeLists.txt files, with the conutils objects of boot/sh4/cmd and the
# entry points of boot/sh4/msvcrt. They live on the card and load only when
# cmd runs them. Not built: whoami (secur32 and lsass), label (it renames
# the card's volume), and the ones that need services, scripting or WMI
# (at, schtasks, eventcreate, lodctr, cscript, wscript, wmic, mofcomp,
# certutil, fsutil, dbgprint).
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
# says otherwise. ANSI: a main program, not a Unicode wmain one. WINE: the
# Wine headers first (set_wine_module_FIXME). LIBRARIES: more OBJECT
# libraries, linked as an archive (sh4_um_uuid).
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
        list(APPEND _sources ${U_DIR}/${_source})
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
    sh4_pe_module(${NAME}
        FILE ${U_FILE}
        BASE 0x01000000
        ENTRY ${_entry}
        SUBSYSTEM console
        OBJECTS sh4_${NAME}_objs ${_crt}
        LIBRARIES sh4_conutils_objs ${U_LIBRARIES} sh4_um_wine sh4_um_pseh
        IMPORTS ${U_IMPORTS}
        ${_oldnames}
        RESOURCES ${U_DIR}/${U_RC})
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
