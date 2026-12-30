#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build Notepad++ (ROADMAP-SH4.md stage 8)
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# Notepad++ 5.9.8 is not in the repository: prepare.sh fetches it into the
# external tree (REACTOS_DC_EXT, default ~/reactos-dc-ext). Without that
# tree nothing here is built.
#
# notepad++.exe as its Visual Studio project (PowerEditor/visual.net)
# builds it, Unicode Release: mknppsrc.py lists its C++ files, resource
# scripts and include directories from that project. MSVC builds each C++
# file with the precompiled precompiledHeaders.h, so it is included in each
# one here. C++ with exceptions (boot/sh4/cpprt).
#
# Scintilla 2.27, the editing component, comes with it as SciLexer.dll,
# which the program loads from its folder. Here it is linked into the
# program (STATIC_BUILD, SCI_LEXER: the component with all its lexers, as
# in SciLexer.dll), one image on the card in place of a C++ DLL:
# patches/npp-5.9.8.patch registers its window classes on the first
# editing view (NPP_STATIC_SCINTILLA). Its own OBJECT library: its
# headers (UniConversion.h) have the names of some of Notepad++'s; in its
# namespace (SCI_NAMESPACE), for its functions with the names of some of
# Notepad++'s; UTF8Length, which is not in it, by another name.
#
# The program and its configuration files go to \SystemRoot\Notepad++
# (boot/sh4/CMakeLists.txt, DC_NPP_FILES), with doLocalConf.xml: the
# settings Notepad++ writes (config.xml, langs.xml, stylers.xml, the
# session) stay in that folder, as in its zip package.
#
include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

if(DEFINED ENV{REACTOS_DC_EXT})
    set(NPP_EXT $ENV{REACTOS_DC_EXT})
else()
    set(NPP_EXT $ENV{HOME}/reactos-dc-ext)
endif()
set(NPP_DIR ${NPP_EXT}/npp-5.9.8)
set(NPP_SRC ${NPP_DIR}/PowerEditor/src)
set(NPP_PROJECT_DIR ${NPP_DIR}/PowerEditor/visual.net)
set(SCI_DIR ${NPP_DIR}/scintilla)
if(NOT EXISTS ${NPP_PROJECT_DIR}/notepadPlus.vcproj)
    message(STATUS "Notepad++: ${NPP_EXT} is not prepared (boot/sh4/notepadpp/prepare.sh), not built")
    return()
endif()

execute_process(
    COMMAND python3 -I ${CMAKE_CURRENT_SOURCE_DIR}/mknppsrc.py notepadPlus.vcproj
    WORKING_DIRECTORY ${NPP_PROJECT_DIR}
    OUTPUT_VARIABLE _list
    RESULT_VARIABLE _result)
if(NOT _result EQUAL 0)
    message(FATAL_ERROR "Notepad++: mknppsrc.py failed on ${NPP_PROJECT_DIR}/notepadPlus.vcproj")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${NPP_PROJECT_DIR}/notepadPlus.vcproj ${CMAKE_CURRENT_SOURCE_DIR}/mknppsrc.py)
string(REPLACE "\n" ";" _list "${_list}")
set(NPP_SOURCE)
set(NPP_RC)
set(NPP_INCLUDE)
foreach(_line ${_list})
    if(_line MATCHES "^(cpp|rc|inc) (.+)$")
        get_filename_component(_path ${NPP_PROJECT_DIR}/${CMAKE_MATCH_2} ABSOLUTE)
        if(CMAKE_MATCH_1 STREQUAL "cpp")
            list(APPEND NPP_SOURCE ${_path})
        elseif(CMAKE_MATCH_1 STREQUAL "rc")
            list(APPEND NPP_RC ${_path})
        else()
            list(APPEND NPP_INCLUDE ${_path})
        endif()
    endif()
endforeach()

# Scintilla ------------------------------------------------------------------
# The files of its win32/makefile for SciLexer.dll: the component, its
# lexer library and every lexer. -O2 for the component (it draws the text
# and holds the document), -Os for the lexers, as -Os for Notepad++

file(GLOB SCI_SOURCE ${SCI_DIR}/src/*.cxx ${SCI_DIR}/lexlib/*.cxx)
list(APPEND SCI_SOURCE ${SCI_DIR}/win32/PlatWin.cxx ${SCI_DIR}/win32/ScintillaWin.cxx)
file(GLOB SCI_LEXERS ${SCI_DIR}/lexers/*.cxx)
add_library(sh4_npp_scintilla OBJECT ${SCI_SOURCE} ${SCI_LEXERS})
target_include_directories(sh4_npp_scintilla PRIVATE
    ${SCI_DIR}/include ${SCI_DIR}/src ${SCI_DIR}/lexlib ${SCI_DIR}/win32)
target_compile_definitions(sh4_npp_scintilla PRIVATE
    STATIC_BUILD SCI_LEXER SCI_NAMESPACE NDEBUG UTF8Length=Sci_UTF8Length)
target_compile_options(sh4_npp_scintilla PRIVATE -w -Wno-error)
set_source_files_properties(${SCI_SOURCE} PROPERTIES COMPILE_OPTIONS -O2)
sh4_cxx_exceptions(sh4_npp_scintilla)
set_target_properties(sh4_npp_scintilla PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_npp_scintilla psdk xdk)

# Notepad++ ------------------------------------------------------------------

# Its WinMain is the ANSI one, in a Unicode build
sh4_accessory(npp ${NPP_SRC} _WinMainCRTStartup EXCEPTIONS OLDNAMES
    FILE notepad++.exe
    SOURCES ${NPP_SOURCE} ${CMAKE_CURRENT_SOURCE_DIR}/nppcompat.c
    DEFINITIONS UNICODE _UNICODE WIN32 NDEBUG _WINDOWS TIXML_USE_STL
        TIXMLA_USE_STL _CRT_NON_CONFORMING_SWPRINTFS=1 NPP_STATIC_SCINTILLA
    LIBRARIES sh4_npp_scintilla sh4_um_winmaincrt sh4_um_uuid
    IMPORTS user32 gdi32 comctl32 comdlg32 shell32 shlwapi ole32 oleaut32
        imm32 advapi32 msvcrt kernel32
    RC ${NPP_SRC}/Notepad_plus.rc ${NPP_RC})
# include/ first: the headers of Visual C++ it names (eh.h), those it
# names in another case than they have (babygrid.h, window.h)
target_include_directories(sh4_npp_objs BEFORE PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_include_directories(sh4_npp_objs PRIVATE ${NPP_INCLUDE})
# Code of its time, for Visual C++: -fpermissive for what GCC refuses in
# it (names of a template base used unqualified). include/nppsdk.h before
# the precompiled header
target_compile_options(sh4_npp_objs PRIVATE -w -Wno-error
    "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/include/nppsdk.h>"
    "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include ${NPP_SRC}/MISC/Common/precompiledHeaders.h>"
    "$<$<COMPILE_LANGUAGE:CXX>:-fpermissive>")

# For boot/sh4/CMakeLists.txt: what goes to \SystemRoot\Notepad++ besides
# the program (the files of its zip package, without plugins, themes,
# translations and the API files)
set(DC_NPP_FILES
    ${NPP_SRC}/langs.model.xml
    ${NPP_SRC}/stylers.model.xml
    ${NPP_SRC}/config.model.xml
    ${NPP_SRC}/contextMenu.xml
    ${NPP_SRC}/shortcuts.xml
    ${NPP_DIR}/PowerEditor/bin/doLocalConf.xml
    ${NPP_DIR}/PowerEditor/bin/license.txt
    PARENT_SCOPE)
