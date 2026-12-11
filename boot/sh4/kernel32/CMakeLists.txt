#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build kernel32.dll for SH-4
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# The sources and static libraries of dll/win32/kernel32/CMakeLists.txt
# (kernel32_shared, kernel32_vista_static, psapi_static, wine), with the
# SH-4 fiber stubs (client/sh4) and the kernel32.rc resources (version,
# system message texts, locale tables; English strings only).
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

set(K32_DIR ${REACTOS_SOURCE_DIR}/dll/win32/kernel32)
set(SUBSYS_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/reactos/subsys)
set(PSEH_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/lib/pseh/include)

# kernel32 proper, kernel32_shared and psapi_static
set(K32_SOURCES
    client/actctx.c client/appcache.c client/atom.c client/atomansi.c
    client/compname.c client/debugger.c client/dep.c client/dosdev.c
    client/dllmain.c client/environ.c client/except.c client/fiber.c
    client/handle.c client/heapmem.c client/job.c client/loader.c
    client/path.c client/pathansi.c client/perfcnt.c client/power.c
    client/proc.c client/procansi.c client/resntfy.c client/session.c
    client/synch.c client/synchansi.c client/sysinfo.c client/sysinfoansi.c
    client/time.c client/timerqueue.c client/toolhelp.c client/utils.c
    client/thread.c client/vdm.c client/version.c client/versionansi.c
    client/virtmem.c
    client/console/alias.c client/console/console.c client/console/history.c
    client/console/init.c client/console/readwrite.c
    client/file/backup.c client/file/cnotify.c client/file/copy.c
    client/file/copyansi.c client/file/create.c client/file/delete.c
    client/file/deviceio.c client/file/dir.c client/file/diransi.c
    client/file/disk.c client/file/fileinfo.c client/file/fileinfoansi.c
    client/file/filemap.c client/file/filename.c client/file/find.c
    client/file/hardlink.c client/file/iocompl.c client/file/lfile.c
    client/file/lock.c client/file/mailslot.c client/file/move.c
    client/file/moveansi.c client/file/mntpoint.c client/file/mntpointansi.c
    client/file/npipe.c client/file/rw.c client/file/tape.c
    client/file/volume.c client/file/volumeansi.c
    wine/actctx.c wine/comm.c wine/lzexpand.c wine/muldiv.c wine/profile.c
    wine/res.c wine/timezone.c
    winnls/string/casemap.c winnls/string/collation.c
    winnls/string/digitmap.c winnls/string/fold.c
    winnls/string/format_msg.c winnls/string/japanese.c
    winnls/string/locale.c winnls/string/localeansi.c
    winnls/string/lcformat.c winnls/string/lcformatansi.c
    winnls/string/lstring.c winnls/string/nls.c winnls/string/sortkey.c
    client/shared_utils.c client/file/fileutils.c
    client/sh4/fiber.c)
set(K32_FILES)
foreach(SOURCE ${K32_SOURCES})
    list(APPEND K32_FILES ${K32_DIR}/${SOURCE})
endforeach()
list(APPEND K32_FILES ${REACTOS_SOURCE_DIR}/dll/win32/psapi/psapi.c)

add_library(sh4_kernel32_objs OBJECT ${K32_FILES})
target_compile_definitions(sh4_kernel32_objs PRIVATE _KERNEL32_)
target_include_directories(sh4_kernel32_objs PRIVATE
    ${K32_DIR} ${K32_DIR}/include ${SUBSYS_INCLUDE} ${PSEH_INCLUDE})
set_source_files_properties(${K32_DIR}/winnls/string/locale.c
    PROPERTIES COMPILE_OPTIONS "-Wno-unused-variable")
set_target_properties(sh4_kernel32_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_kernel32_objs psdk xdk bugcodes)

# kernel32_vista_static: the NT 6 functions, built for _WIN32_WINNT 0x600
set(K32_VISTA_SOURCES
    EnumSystemLocalesEx.c firmware.c GetLocaleInfoEx.c
    GetFileInformationByHandleEx.c GetFinalPathNameByHandle.c
    GetNamedPipeClientProcessId.c GetSystemDefaultLocaleName.c
    GetTickCount64.c GetUserDefaultLocaleName.c InitOnce.c
    IsValidLocaleName.c LCIDToLocaleName.c LocaleNameToLCID.c sync.c
    ThreadDescription.c threadpool.c vista.c)
set(K32_VISTA_FILES)
foreach(SOURCE ${K32_VISTA_SOURCES})
    list(APPEND K32_VISTA_FILES ${K32_DIR}/kernel32_vista/${SOURCE})
endforeach()

add_library(sh4_kernel32_vista_objs OBJECT ${K32_VISTA_FILES})
target_compile_definitions(sh4_kernel32_vista_objs PRIVATE _KERNEL32_)
target_compile_options(sh4_kernel32_vista_objs PRIVATE
    -U_WIN32_WINNT -D_WIN32_WINNT=0x600 -UWINVER -DWINVER=0x600)
target_include_directories(sh4_kernel32_vista_objs PRIVATE
    ${K32_DIR}/kernel32_vista ${K32_DIR} ${K32_DIR}/include ${SUBSYS_INCLUDE} ${PSEH_INCLUDE})
set_target_properties(sh4_kernel32_vista_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_kernel32_vista_objs psdk xdk bugcodes)

# libwine (debug channels)
set(WINE_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/3rdparty/libwine)
add_library(sh4_um_wine OBJECT
    ${WINE_DIR}/config.c ${WINE_DIR}/debug_ros.c ${WINE_DIR}/isinf.c
    ${WINE_DIR}/isfinite.c ${WINE_DIR}/isnan.c ${WINE_DIR}/loader.c
    ${REACTOS_SOURCE_DIR}/sdk/lib/crt/string/wctype.c
    ${WINE_DIR}/path.c ${WINE_DIR}/register.c)
target_compile_definitions(sh4_um_wine PRIVATE __WINESRC__ _WINE)
target_include_directories(sh4_um_wine BEFORE PRIVATE ${REACTOS_SOURCE_DIR}/sdk/include/wine)
set_target_properties(sh4_um_wine PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_wine psdk xdk)

# delayimp (__delayLoadHelper2), for the modules with DELAY_IMPORTS
set(DELAYIMP_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/delayimp)
add_library(sh4_um_delayimp OBJECT
    ${DELAYIMP_DIR}/delayimp.c ${DELAYIMP_DIR}/pfnDliFailureHook2.c
    ${DELAYIMP_DIR}/pfnDliNotifyHook2.c)
target_compile_definitions(sh4_um_delayimp PRIVATE UNICODE _UNICODE)
set_target_properties(sh4_um_delayimp PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_delayimp psdk xdk)

sh4_pe_module(kernel32
    DLL
    FILE kernel32.dll
    BASE 0x7c5b0000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${K32_DIR}/kernel32.spec
    OBJECTS sh4_kernel32_objs
    LIBRARIES sh4_kernel32_vista_objs sh4_um_wine sh4_um_pseh
    IMPORTS ntdll
    RESOURCES ${K32_DIR}/kernel32.rc
    RC_DEPENDS errcodes)

# kernel32_vista.dll: the NT 6 functions for the Wine-based DLLs (msvcrt,
# shlwapi, ole32...), as in dll/win32/kernel32/kernel32_vista
add_library(sh4_kernel32_vista_dll_objs OBJECT
    ${K32_DIR}/kernel32_vista/DllMain.c
    ${K32_DIR}/client/shared_utils.c ${K32_DIR}/client/file/fileutils.c)
target_compile_definitions(sh4_kernel32_vista_dll_objs PRIVATE _KERNEL32_)
target_compile_options(sh4_kernel32_vista_dll_objs PRIVATE
    -U_WIN32_WINNT -D_WIN32_WINNT=0x600 -UWINVER -DWINVER=0x600)
target_include_directories(sh4_kernel32_vista_dll_objs PRIVATE
    ${K32_DIR}/kernel32_vista ${K32_DIR} ${K32_DIR}/include ${SUBSYS_INCLUDE} ${PSEH_INCLUDE})
set_target_properties(sh4_kernel32_vista_dll_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_kernel32_vista_dll_objs psdk xdk bugcodes)

sh4_pe_module(kernel32_vista
    DLL
    FILE kernel32_vista.dll
    BASE 0x7c540000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${K32_DIR}/kernel32_vista/kernel32_vista.spec
    OBJECTS sh4_kernel32_vista_dll_objs
    LIBRARIES sh4_kernel32_vista_objs sh4_um_wine sh4_um_pseh
    IMPORTS kernel32 ntdll_vista ntdll)
