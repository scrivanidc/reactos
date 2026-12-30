#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the 7-Zip File Manager (ROADMAP-SH4.md stage 8)
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# 7-Zip 9.20 is not in the repository: prepare.sh fetches it into the
# external tree (REACTOS_DC_EXT, default ~/reactos-dc-ext). Without that
# tree nothing here is built.
#
# 7zFM.exe as CPP/7zip/Bundles/Fm builds it: the File Manager with the
# archive formats, the codecs and the Add and Extract dialogs built in,
# one program of System32. mk7zsrc.py lists its sources from that
# makefile. C++ with exceptions (boot/sh4/cpprt: 7-Zip throws its own
# error objects and catches them in the UI); a Unicode build, as for
# Windows NT. 7zcompat.c: what the program links from libraries of the
# Windows SDK that the SH-4 build does not have (htmlhelp.lib).
#
include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

if(DEFINED ENV{REACTOS_DC_EXT})
    set(SZ_EXT $ENV{REACTOS_DC_EXT})
else()
    set(SZ_EXT $ENV{HOME}/reactos-dc-ext)
endif()
set(SZ_DIR ${SZ_EXT}/7z920)
set(SZ_FM ${SZ_DIR}/CPP/7zip/Bundles/Fm)
if(NOT EXISTS ${SZ_FM}/makefile)
    message(STATUS "7-Zip: ${SZ_EXT} is not prepared (boot/sh4/7zip/prepare.sh), not built")
    return()
endif()

execute_process(
    COMMAND python3 -I ${CMAKE_CURRENT_SOURCE_DIR}/mk7zsrc.py makefile
    WORKING_DIRECTORY ${SZ_FM}
    OUTPUT_VARIABLE _list
    RESULT_VARIABLE _result)
if(NOT _result EQUAL 0)
    message(FATAL_ERROR "7-Zip: mk7zsrc.py failed on ${SZ_FM}/makefile")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${SZ_FM}/makefile ${CMAKE_CURRENT_SOURCE_DIR}/mk7zsrc.py)
string(REPLACE "\n" ";" _list "${_list}")
set(SZ_FM_SOURCE)
foreach(_file ${_list})
    if(_file)
        get_filename_component(_path ${SZ_FM}/${_file} ABSOLUTE)
        list(APPEND SZ_FM_SOURCE ${_path})
    endif()
endforeach()
list(APPEND SZ_FM_SOURCE ${SZ_FM}/StdAfx.cpp ${CMAKE_CURRENT_SOURCE_DIR}/7zcompat.c)

sh4_accessory(7zFM ${SZ_FM} _WinMainCRTStartup EXCEPTIONS OLDNAMES
    SOURCES ${SZ_FM_SOURCE}
    DEFINITIONS UNICODE _UNICODE LANG NEW_FOLDER_INTERFACE EXTERNAL_CODECS
        WIN_LONG_PATH SUPPORT_DEVICE_FILE
    LIBRARIES sh4_um_winmaincrt sh4_um_uuid
    IMPORTS user32 gdi32 comctl32 comdlg32 shell32 shlwapi ole32 oleaut32
        advapi32 mpr msvcrt kernel32
    RC ${SZ_FM}/resource.rc)
# The makefile compiles every C++ file with the precompiled Bundles/Fm/
# StdAfx.h (-Yu), which the StdAfx.h next to each file does not replace:
# it comes first here. include/ has the headers under the names 7-Zip
# spells them with (ShlObj.h). -fpermissive: names of a template's base
# class used unqualified, as MSVC accepts them.
target_include_directories(sh4_7zFM_objs BEFORE PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_include_directories(sh4_7zFM_objs PRIVATE ${SZ_DIR}/CPP)
target_compile_options(sh4_7zFM_objs PRIVATE -w -Wno-error
    "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include ${SZ_FM}/StdAfx.h>"
    "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/include/7zsdk.h>"
    "$<$<COMPILE_LANGUAGE:CXX>:-fpermissive>")

# As the makefile builds them: the user interface for size (-Os, its -O1),
# the codecs, the ciphers and the C code for speed (COMPL_O2)
foreach(_file ${SZ_FM_SOURCE})
    if(_file MATCHES "/CPP/7zip/(Compress|Crypto)/|/C/[^/]+\\.c$")
        set_source_files_properties(${_file} PROPERTIES COMPILE_OPTIONS -O2)
    endif()
endforeach()

# For boot/sh4/CMakeLists.txt: programs of System32
set(DC_7ZIP_MODULES 7zFM PARENT_SCOPE)
