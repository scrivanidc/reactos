#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build Display Properties (desk.cpl) and the shell extensions
#              fontext (the Fonts folder) and zipfldr (ZIP folders)
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# The unchanged sources, definitions and imports of the upstream
# CMakeLists.txt files, as boot/sh4/apps does. After boot/sh4/imaging:
# desk.cpl imports gdiplus, zipfldr links its zlib. The image bases are
# those of sdk/cmake/baseaddress.cmake. The C++ modules are built as the
# other C++ modules (no exceptions); their ATL module objects are
# constructed by the CRT entry point of boot/sh4/cpprt.
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

set(LIBS_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/reactos/libs)
set(PSEH_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/lib/pseh/include)
set(ATL_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/atl)
set(CPP_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/c++)
set(SHELLEXT_DIR ${REACTOS_SOURCE_DIR}/dll/shellext)

#
# desk.cpl (Display Properties: background, screen saver, appearance,
# settings)
#
set(DESK_DIR ${REACTOS_SOURCE_DIR}/dll/cpl/desk)
sh4_sources_from(DESK_SOURCE ${DESK_DIR}/CMakeLists.txt)
sh4_sources_from(DESK_SKIP_SOURCE ${DESK_DIR}/CMakeLists.txt LIST PCH_SKIP_SOURCE)
add_library(sh4_desk_objs OBJECT ${DESK_SOURCE} ${DESK_SKIP_SOURCE})
target_compile_definitions(sh4_desk_objs PRIVATE _WIN32 UNICODE _UNICODE)
target_include_directories(sh4_desk_objs PRIVATE ${DESK_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_desk_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_desk_objs psdk xdk)

sh4_pe_module(desk
    DLL
    FILE desk.cpl
    BASE 0x75a20000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${DESK_DIR}/desk.spec
    OBJECTS sh4_desk_objs
    LIBRARIES sh4_um_uuid sh4_um_pseh
    IMPORTS user32 advapi32 gdi32 comctl32 comdlg32 ole32 setupapi shell32 shlwapi uxtheme
            gdiplus msvcrt kernel32 ntdll
    RESOURCES ${DESK_DIR}/desk.rc)

#
# fontext.dll (the Fonts folder: C:\ReactOS\Fonts with the font list)
#
set(FONTEXT_DIR ${SHELLEXT_DIR}/fontext)
sh4_sources_from(FONTEXT_SOURCE ${FONTEXT_DIR}/CMakeLists.txt CXX)
add_library(sh4_fontext_objs OBJECT ${FONTEXT_SOURCE})
target_compile_definitions(sh4_fontext_objs PRIVATE UNICODE _UNICODE _ATL_NO_EXCEPTIONS)
target_compile_options(sh4_fontext_objs PRIVATE -U_WIN32_WINNT -D_WIN32_WINNT=0x601
    -UWINVER -DWINVER=0x601 $<$<COMPILE_LANGUAGE:CXX>:-Wno-aligned-new>)
target_include_directories(sh4_fontext_objs PRIVATE ${FONTEXT_DIR} ${ATL_DIR} ${CPP_INCLUDE}
    ${PSEH_INCLUDE})
set_target_properties(sh4_fontext_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_fontext_objs psdk xdk)

sh4_pe_module(fontext
    DLL
    FILE fontext.dll
    BASE 0x752f0000
    ENTRY __DllMainCRTStartup
    SUBSYSTEM console
    SPEC ${FONTEXT_DIR}/fontext.spec
    OBJECTS sh4_fontext_objs
    LIBRARIES sh4_um_crtinit sh4_um_cpprt sh4_um_wine sh4_um_uuid sh4_um_pseh
    IMPORTS shell32 advapi32 user32 msvcrt kernel32 ntdll
    DELAY_IMPORTS ole32 oleaut32 shlwapi gdi32
    RESOURCES ${FONTEXT_DIR}/fontext.rc)

#
# zipfldr.dll (ZIP files as folders, extraction, Send To > Compressed
# folder), with minizip and the zlib of boot/sh4/imaging
#
set(ZLIB_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/3rdparty/zlib)
set(ZIPFLDR_DIR ${SHELLEXT_DIR}/zipfldr)
sh4_sources_from(MINIZIP_SOURCE ${ZLIB_DIR}/CMakeLists.txt LIST MINIZIP_SOURCE)
add_library(sh4_um_minizip OBJECT ${MINIZIP_SOURCE})
target_compile_definitions(sh4_um_minizip PRIVATE NO_VIZ
    _CRT_DECLARE_NONSTDC_NAMES=1 _CRT_NONSTDC_NO_DEPRECATE)
target_include_directories(sh4_um_minizip PRIVATE ${LIBS_INCLUDE}/zlib)
set_target_properties(sh4_um_minizip PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_minizip psdk xdk)

sh4_sources_from(ZIPFLDR_SOURCE ${ZIPFLDR_DIR}/CMakeLists.txt CXX)
add_library(sh4_zipfldr_objs OBJECT ${ZIPFLDR_SOURCE})
target_compile_definitions(sh4_zipfldr_objs PRIVATE UNICODE _UNICODE _ATL_NO_EXCEPTIONS)
target_compile_options(sh4_zipfldr_objs PRIVATE -U_WIN32_WINNT -D_WIN32_WINNT=0x600
    $<$<COMPILE_LANGUAGE:CXX>:-Wno-aligned-new>)
target_include_directories(sh4_zipfldr_objs PRIVATE ${ZIPFLDR_DIR} ${ATL_DIR} ${CPP_INCLUDE}
    ${PSEH_INCLUDE} ${LIBS_INCLUDE}/zlib ${ZLIB_DIR}/contrib ${ZLIB_DIR}/contrib/minizip)
set_target_properties(sh4_zipfldr_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_zipfldr_objs psdk xdk)

sh4_pe_module(zipfldr
    DLL
    FILE zipfldr.dll
    BASE 0x6f6a0000
    ENTRY __DllMainCRTStartup
    SUBSYSTEM console
    SPEC ${ZIPFLDR_DIR}/zipfldr.spec
    OBJECTS sh4_zipfldr_objs sh4_um_minizip sh4_um_zlib
    LIBRARIES sh4_um_crtinit sh4_um_cpprt sh4_um_uuid sh4_um_pseh
    IMPORTS oleaut32 ole32 shlwapi comctl32 shell32 user32 advapi32 msvcrt kernel32 ntdll
    OLDNAMES
    RESOURCES ${ZIPFLDR_DIR}/zipfldr.rc)

#
# stobject.dll (SysTray: the notification area icons explorer loads; dcwin32
# registers it and leaves only its volume icon on, see DcSetTrayIcons). The
# imports of the power and hotplug icons are delayed: with those icons off,
# powrprof and setupapi stay out of explorer.
#
set(STOBJECT_DIR ${SHELLEXT_DIR}/stobject)
sh4_sources_from(STOBJECT_SOURCE ${STOBJECT_DIR}/CMakeLists.txt CXX)
add_library(sh4_stobject_objs OBJECT ${STOBJECT_SOURCE})
target_compile_definitions(sh4_stobject_objs PRIVATE UNICODE _UNICODE _ATL_NO_EXCEPTIONS)
target_compile_options(sh4_stobject_objs PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wno-aligned-new>)
target_include_directories(sh4_stobject_objs PRIVATE ${STOBJECT_DIR} ${ATL_DIR} ${CPP_INCLUDE}
    ${PSEH_INCLUDE})
set_target_properties(sh4_stobject_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_stobject_objs psdk xdk)

sh4_pe_module(stobject
    DLL
    FILE stobject.dll
    BASE 0x70bd0000
    ENTRY __DllMainCRTStartup
    SUBSYSTEM console
    SPEC ${STOBJECT_DIR}/stobject.spec
    OBJECTS sh4_stobject_objs
    LIBRARIES sh4_um_crtinit sh4_um_cpprt sh4_um_wine sh4_um_uuid sh4_um_pseh
    IMPORTS advapi32 winmm ole32 shell32 comctl32 gdi32 user32 msvcrt kernel32 ntdll
    DELAY_IMPORTS setupapi powrprof oleaut32 shlwapi
    RESOURCES ${STOBJECT_DIR}/stobject.rc)
