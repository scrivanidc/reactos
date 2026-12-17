#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the imaging stack, Paint and the image viewer
#              (ROADMAP-SH4.md stage 3)
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# zlib, libpng, libjpeg and libtiff; propsys and mlang (what windowscodecs
# and gdiplus import); windowscodecs (WIC, the codecs); gdiplus; shimgvw
# (the image viewer) and mspaint. The unchanged sources, definitions and
# imports of the upstream CMakeLists.txt files, as boot/sh4/apps does. The
# image bases are those of sdk/cmake/baseaddress.cmake. All of it lives on
# the card and loads only with Paint or the viewer.
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

set(WIN32_DIR ${REACTOS_SOURCE_DIR}/dll/win32)
set(THIRDPARTY_DIR ${REACTOS_SOURCE_DIR}/dll/3rdparty)
set(LIBS_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/reactos/libs)
set(WINE_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/wine)
set(WINE_BINARY_INCLUDE ${REACTOS_BINARY_DIR}/sdk/include/wine)
set(PSEH_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/lib/pseh/include)
set(ATL_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/atl)
set(CPP_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/c++)
set(IDL_DIR ${REACTOS_SOURCE_DIR}/sdk/include/reactos/idl)
include_directories(${IDL_DIR})   # widl takes the directory's include paths

#
# zlib (static, for libpng and libtiff)
#
set(ZLIB_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/3rdparty/zlib)
sh4_sources_from(ZLIB_SOURCE ${ZLIB_DIR}/CMakeLists.txt)
sh4_sources_from(ZLIB_SOLO_SOURCE ${ZLIB_DIR}/CMakeLists.txt LIST SOLO_SOURCE)
add_library(sh4_um_zlib OBJECT ${ZLIB_SOURCE} ${ZLIB_SOLO_SOURCE})
target_compile_definitions(sh4_um_zlib PRIVATE NO_VIZ
    _CRT_DECLARE_NONSTDC_NAMES=1 _CRT_NONSTDC_NO_DEPRECATE)
target_include_directories(sh4_um_zlib PRIVATE ${LIBS_INCLUDE}/zlib)
set_target_properties(sh4_um_zlib PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_zlib psdk xdk)

#
# libpng.dll, libjpeg.dll, libtiff.dll
#
set(LIBPNG_DIR ${THIRDPARTY_DIR}/libpng)
sh4_sources_from(LIBPNG_SOURCE ${LIBPNG_DIR}/CMakeLists.txt)
add_library(sh4_libpng_objs OBJECT ${LIBPNG_SOURCE})
target_compile_definitions(sh4_libpng_objs PRIVATE WIN32 NDEBUG= _WINDOWS PNG_BUILD_DLL)
target_include_directories(sh4_libpng_objs PRIVATE ${LIBS_INCLUDE}/libpng ${LIBS_INCLUDE}/zlib)
set_target_properties(sh4_libpng_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_libpng_objs psdk xdk)

sh4_pe_module(libpng
    DLL
    FILE libpng.dll
    BASE 0x74520000
    ENTRY 0
    SUBSYSTEM windows
    SPEC ${LIBPNG_DIR}/libpng.spec
    OBJECTS sh4_libpng_objs
    LIBRARIES sh4_um_zlib sh4_um_pseh
    IMPORTS msvcrt kernel32 ntdll
    OLDNAMES)

set(LIBJPEG_DIR ${THIRDPARTY_DIR}/libjpeg)
sh4_sources_from(LIBJPEG_SOURCE ${LIBJPEG_DIR}/CMakeLists.txt)
add_library(sh4_libjpeg_objs OBJECT ${LIBJPEG_SOURCE})
target_compile_definitions(sh4_libjpeg_objs PRIVATE WIN32 _WINDOWS _MBCS JPEG_DLL main=mainptr)
target_include_directories(sh4_libjpeg_objs PRIVATE ${LIBS_INCLUDE}/libjpeg ${LIBJPEG_DIR})
set_target_properties(sh4_libjpeg_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_libjpeg_objs psdk xdk)

sh4_pe_module(libjpeg
    DLL
    FILE libjpeg.dll
    BASE 0x745c0000
    ENTRY 0
    SUBSYSTEM windows
    SPEC ${LIBJPEG_DIR}/libjpeg.spec
    OBJECTS sh4_libjpeg_objs
    IMPORTS msvcrt kernel32
    OLDNAMES)

set(LIBTIFF_DIR ${THIRDPARTY_DIR}/libtiff)
sh4_sources_from(LIBTIFF_SOURCE ${LIBTIFF_DIR}/CMakeLists.txt)
add_library(sh4_libtiff_objs OBJECT ${LIBTIFF_SOURCE})
target_compile_definitions(sh4_libtiff_objs PRIVATE WIN32 NDEBUG= USE_WIN32_FILEIO TIF_PLATFORM_CONSOLE)
target_compile_options(sh4_libtiff_objs PRIVATE -Wno-unused-but-set-variable -Wno-array-parameter)
target_include_directories(sh4_libtiff_objs PRIVATE ${LIBS_INCLUDE}/libtiff ${LIBS_INCLUDE}/libjpeg
    ${LIBS_INCLUDE}/zlib ${LIBTIFF_DIR})
set_target_properties(sh4_libtiff_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_libtiff_objs psdk xdk)

sh4_pe_module(libtiff
    DLL
    FILE libtiff.dll
    BASE 0x74410000
    ENTRY 0
    SUBSYSTEM windows
    SPEC ${LIBTIFF_DIR}/libtiff.spec
    OBJECTS sh4_libtiff_objs
    LIBRARIES sh4_um_zlib sh4_um_pseh
    IMPORTS libjpeg user32 msvcrt kernel32 ntdll
    OLDNAMES)

#
# propsys.dll (PROPVARIANT helpers windowscodecs imports); no DllMain, so no
# entry point
#
set(PROPSYS_DIR ${WIN32_DIR}/propsys)
sh4_sources_from(PROPSYS_SOURCE ${PROPSYS_DIR}/CMakeLists.txt)
add_library(sh4_propsys_objs OBJECT ${PROPSYS_SOURCE})
target_compile_definitions(sh4_propsys_objs PRIVATE _PROPSYS_ _WINE __WINESRC__)
target_include_directories(sh4_propsys_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
target_include_directories(sh4_propsys_objs PRIVATE ${PROPSYS_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_propsys_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_propsys_objs psdk xdk wineheaders)

sh4_pe_module(propsys
    DLL
    FILE propsys.dll
    BASE 0x71b10000
    ENTRY 0
    SUBSYSTEM windows
    SPEC ${PROPSYS_DIR}/propsys.spec
    OBJECTS sh4_propsys_objs
    LIBRARIES sh4_um_wine sh4_um_wine_dll_register sh4_um_uuid
    IMPORTS ole32 oleaut32 msvcrt kernel32 ntdll
    RESOURCES ${PROPSYS_DIR}/propsys.rc)

#
# mlang.dll (gdiplus links fonts through it); its class registration
# script comes from widl as a .res; no DllMain, so no entry
# point
#
set(MLANG_DIR ${WIN32_DIR}/mlang)
set(MLANG_GEN ${CMAKE_CURRENT_BINARY_DIR}/mlang_gen)
sh4_widl(${MLANG_GEN}/mlang_classes_r.res ${MLANG_DIR}/mlang_classes.idl -Oicf -r)
add_custom_target(sh4_mlang_reg DEPENDS ${MLANG_GEN}/mlang_classes_r.res)

add_library(sh4_mlang_objs OBJECT ${MLANG_DIR}/mlang.c)
target_compile_definitions(sh4_mlang_objs PRIVATE COM_NO_WINDOWS_H _CRT_NON_CONFORMING_SWPRINTFS
    UNICODE _UNICODE _WINE __WINESRC__)
target_include_directories(sh4_mlang_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
target_include_directories(sh4_mlang_objs PRIVATE ${MLANG_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_mlang_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_mlang_objs psdk xdk wineheaders)

sh4_pe_module(mlang
    DLL
    FILE mlang.dll
    BASE 0x73b80000
    ENTRY 0
    SUBSYSTEM windows
    SPEC ${MLANG_DIR}/mlang.spec
    OBJECTS sh4_mlang_objs
    LIBRARIES sh4_um_wine sh4_um_wine_dll_register sh4_um_wine_dll_canunload sh4_um_uuid
    IMPORTS gdi32 advapi32 msvcrt kernel32 kernel32_vista ntdll
    OLDNAMES
    DELAY_IMPORTS oleaut32
    RESOURCES ${MLANG_DIR}/mlang.rc ${MLANG_GEN}/mlang_classes_r.res
    RC_DEPENDS ${MLANG_GEN}/mlang_classes_r.res)

#
# windowscodecs.dll (WIC): the decoders and encoders; its proxies and
# class registration come from widl. dcwin32 registers it (the codec
# lists live in the registry).
#
set(WIC_DIR ${WIN32_DIR}/windowscodecs)
set(WIC_GEN ${CMAKE_CURRENT_BINARY_DIR}/windowscodecs_gen)
sh4_widl_proxies(${WIC_GEN} ${WIC_DIR}/windowscodecs_wincodec.idl)
sh4_widl(${WIC_GEN}/windowscodecs_wincodec_r.res ${WIC_DIR}/windowscodecs_wincodec.idl -Oicf -r)
add_custom_target(sh4_windowscodecs_idl DEPENDS
    ${WIC_GEN}/windowscodecs_wincodec_p.h ${WIC_GEN}/windowscodecs_wincodec_r.res)

sh4_sources_from(WIC_SOURCE ${WIC_DIR}/CMakeLists.txt EXCLUDE msvc-thiscall.c)
add_library(sh4_windowscodecs_objs OBJECT ${WIC_SOURCE} ${WIC_DIR}/guid.c
    ${WIC_GEN}/windowscodecs_wincodec_p.c ${WIC_GEN}/proxy.dlldata.c)
target_compile_definitions(sh4_windowscodecs_objs PRIVATE ENTRY_PREFIX=WIC_ PROXY_DELEGATION
    WINE_REGISTER_DLL _WINE __WINESRC__)
target_compile_options(sh4_windowscodecs_objs PRIVATE -U_WIN32_WINNT -D_WIN32_WINNT=0x600)
target_include_directories(sh4_windowscodecs_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
target_include_directories(sh4_windowscodecs_objs PRIVATE ${WIC_DIR} ${WIC_GEN}
    ${LIBS_INCLUDE}/libpng ${LIBS_INCLUDE}/libjpeg ${LIBS_INCLUDE}/libtiff ${LIBS_INCLUDE}/zlib
    ${PSEH_INCLUDE})
set_target_properties(sh4_windowscodecs_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_windowscodecs_objs psdk xdk wineheaders sh4_windowscodecs_idl)

sh4_pe_module(windowscodecs
    DLL
    FILE windowscodecs.dll
    BASE 0x6fe70000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${WIC_DIR}/windowscodecs.spec
    OBJECTS sh4_windowscodecs_objs
    LIBRARIES sh4_um_wine sh4_um_wine_dll_register sh4_um_uuid sh4_um_pseh
    IMPORTS libjpeg libpng libtiff ole32 oleaut32 rpcrt4 shlwapi user32 gdi32 advapi32
            advapi32_vista propsys msvcrt kernel32 ntdll
    OLDNAMES
    RESOURCES ${WIC_DIR}/version.rc ${WIC_GEN}/windowscodecs_wincodec_r.res
    RC_DEPENDS ${WIC_GEN}/windowscodecs_wincodec_r.res)

#
# gdiplus.dll
#
set(GDIPLUS_DIR ${WIN32_DIR}/gdiplus)
sh4_sources_from(GDIPLUS_SOURCE ${GDIPLUS_DIR}/CMakeLists.txt)
add_library(sh4_gdiplus_objs OBJECT ${GDIPLUS_SOURCE} ${GDIPLUS_DIR}/guid.c)
target_compile_definitions(sh4_gdiplus_objs PRIVATE _WINE __WINESRC__ _USE_MATH_DEFINES)
# SRW locks (kernel32_vista)
target_compile_options(sh4_gdiplus_objs PRIVATE -Wno-incompatible-pointer-types
    -U_WIN32_WINNT -D_WIN32_WINNT=0x601)
target_include_directories(sh4_gdiplus_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
target_include_directories(sh4_gdiplus_objs PRIVATE ${GDIPLUS_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_gdiplus_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_gdiplus_objs psdk xdk wineheaders)

sh4_pe_module(gdiplus
    DLL
    FILE gdiplus.dll
    BASE 0x798a0000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${GDIPLUS_DIR}/gdiplus.spec
    OBJECTS sh4_gdiplus_objs
    LIBRARIES sh4_um_wine sh4_um_uuid
    IMPORTS mlang msvcrt shlwapi oleaut32 ole32 user32 gdi32 kernel32 kernel32_vista ntdll
            ntdll_vista
    OLDNAMES
    DELAY_IMPORTS windowscodecs
    RESOURCES ${GDIPLUS_DIR}/gdiplus.rc)

#
# shimgvw.dll (the image viewer: double click on a picture)
#
set(SHIMGVW_DIR ${WIN32_DIR}/shimgvw)
sh4_sources_from(SHIMGVW_SOURCE ${SHIMGVW_DIR}/CMakeLists.txt CXX)
add_library(sh4_shimgvw_objs OBJECT ${SHIMGVW_SOURCE})
target_compile_definitions(sh4_shimgvw_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_shimgvw_objs PRIVATE ${SHIMGVW_DIR} ${CPP_INCLUDE} ${PSEH_INCLUDE})
set_target_properties(sh4_shimgvw_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_shimgvw_objs psdk xdk)

sh4_pe_module(shimgvw
    DLL
    FILE shimgvw.dll
    BASE 0x70de0000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${SHIMGVW_DIR}/shimgvw.spec
    OBJECTS sh4_shimgvw_objs
    LIBRARIES sh4_um_cpprt sh4_um_wine sh4_um_uuid
    IMPORTS advapi32 comctl32 user32 gdi32 shell32 ole32 gdiplus comdlg32 shlwapi msvcrt
            kernel32 ntdll
    RESOURCES ${SHIMGVW_DIR}/shimgvw.rc)

#
# Paint (C++ and ATL, built as the other C++ modules: no exceptions)
#
set(MSPAINT_DIR ${REACTOS_SOURCE_DIR}/base/applications/mspaint)
sh4_accessory(mspaint ${MSPAINT_DIR} _wWinMainCRTStartup CXX
    DEFINITIONS UNICODE _UNICODE INITGUID _ATL_NO_EXCEPTIONS
    LIBRARIES sh4_um_cpprt sh4_um_uuid sh4_um_pseh
    IMPORTS comdlg32 shell32 user32 gdi32 advapi32 comctl32 msvcrt kernel32 rpcrt4 shlwapi ntdll)
target_include_directories(sh4_mspaint_objs BEFORE PRIVATE ${ATL_DIR})
