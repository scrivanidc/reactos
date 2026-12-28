#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the user-mode side of the GUI: gdi32.dll, user32.dll
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# The sources of win32ss (read from its CMakeLists.txt files), built for
# user mode with the SH-4 helpers of boot/sh4/pe.
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

set(W32SS_DIR ${REACTOS_SOURCE_DIR}/win32ss)
set(GUI_INCLUDES
    ${W32SS_DIR}/include
    ${REACTOS_SOURCE_DIR}/sdk/include/reactos/subsys
    ${REACTOS_SOURCE_DIR}/sdk/lib/pseh/include)

# Modules importing from each other, or not built here yet
sh4_pe_declare_import(gdi32 gdi32.dll ${W32SS_DIR}/gdi/gdi32/gdi32.spec)
sh4_pe_declare_import(user32 user32.dll ${W32SS_DIR}/user/user32/user32.spec)
# advapi32 from upstream; it imports from advapi32_vista and rpcrt4, which
# import from it (rpcrt4 is built in boot/sh4/com)
set(ADVAPI32_DIR ${REACTOS_SOURCE_DIR}/dll/win32/advapi32)
sh4_pe_declare_import(advapi32 advapi32.dll ${ADVAPI32_DIR}/advapi32.spec)
sh4_pe_declare_import(advapi32_vista advapi32_vista.dll
    ${REACTOS_SOURCE_DIR}/dll/win32/advapi32_vista/advapi32_vista.spec)
sh4_pe_declare_import(rpcrt4 rpcrt4.dll ${REACTOS_SOURCE_DIR}/dll/win32/rpcrt4/rpcrt4.spec)
sh4_pe_declare_import(secur32 secur32.dll ${REACTOS_SOURCE_DIR}/dll/win32/secur32/secur32.spec)
# usp10 (Uniscribe, built in boot/sh4/desktop): user32 delay-loads it for
# the edit control
sh4_pe_declare_import(usp10 usp10.dll ${REACTOS_SOURCE_DIR}/dll/win32/usp10/usp10.spec)

# win32k system call stubs
add_library(sh4_win32ksys_objs OBJECT win32ksys.S)
target_include_directories(sh4_win32ksys_objs PRIVATE ${W32SS_DIR})
set_target_properties(sh4_win32ksys_objs PROPERTIES SH4_USER_MODE TRUE)

# Small libraries
add_library(sh4_um_dxguid OBJECT ${REACTOS_SOURCE_DIR}/sdk/lib/dxguid/dxguid-mingw.c)
set_target_properties(sh4_um_dxguid PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_dxguid psdk xdk)

set(CRT_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/crt)
add_library(sh4_um_atan2 OBJECT ${CRT_DIR}/math/sh4/atan2.c)
set_target_properties(sh4_um_atan2 PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_atan2 psdk xdk)

add_library(sh4_um_user32_wsprintf OBJECT
    ${CRT_DIR}/printf/streamout.c
    ${CRT_DIR}/printf/wstreamout.c
    ${CRT_DIR}/printf/wsprintfA.c
    ${CRT_DIR}/printf/wsprintfW.c
    ${CRT_DIR}/printf/wvsprintfA.c
    ${CRT_DIR}/printf/wvsprintfW.c
    ${CRT_DIR}/printf/wvsnprintfA.c
    ${CRT_DIR}/printf/wvsnprintfW.c)
target_compile_definitions(sh4_um_user32_wsprintf PRIVATE _USER32_WSPRINTF)
target_include_directories(sh4_um_user32_wsprintf PRIVATE ${CRT_DIR}/include)
set_target_properties(sh4_um_user32_wsprintf PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_user32_wsprintf psdk xdk)

# gdi32
set(GDI32_DIR ${W32SS_DIR}/gdi/gdi32)
sh4_sources_from(GDI32_SOURCE ${GDI32_DIR}/CMakeLists.txt EXCLUDE objects/efloat.c)
add_library(sh4_gdi32_objs OBJECT ${GDI32_SOURCE})
target_compile_definitions(sh4_gdi32_objs PRIVATE LANGPACK UNICODE _UNICODE)
target_include_directories(sh4_gdi32_objs PRIVATE ${GDI32_DIR}/include ${GUI_INCLUDES})
set_target_properties(sh4_gdi32_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_gdi32_objs psdk xdk)

sh4_sources_from(GDI32_WINE_SOURCE ${GDI32_DIR}/wine/CMakeLists.txt)
add_library(sh4_gdi32_wine_objs OBJECT ${GDI32_WINE_SOURCE})
target_compile_definitions(sh4_gdi32_wine_objs PRIVATE LANGPACK UNICODE _UNICODE)
target_include_directories(sh4_gdi32_wine_objs PRIVATE
    ${REACTOS_SOURCE_DIR}/sdk/include/wine ${GDI32_DIR}/include ${GUI_INCLUDES})
set_target_properties(sh4_gdi32_wine_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_gdi32_wine_objs psdk xdk)

add_library(sh4_gdi32_vista_objs OBJECT
    ${W32SS_DIR}/gdi/gdi32_vista/dc.c
    ${W32SS_DIR}/gdi/gdi32_vista/d3dkmt.c)
target_include_directories(sh4_gdi32_vista_objs PRIVATE
    ${W32SS_DIR}/gdi/gdi32_vista ${GUI_INCLUDES})
set_target_properties(sh4_gdi32_vista_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_gdi32_vista_objs psdk xdk)

# What user32 delay-loads but cannot have yet (libpng) and missing C runtime
# routines
add_library(sh4_um_gui_stubs OBJECT um_stubs.c)
target_compile_options(sh4_um_gui_stubs PRIVATE -Wno-unused-parameter)
set_target_properties(sh4_um_gui_stubs PROPERTIES SH4_USER_MODE TRUE)

# user32
set(USER32_DIR ${W32SS_DIR}/user/user32)
sh4_sources_from(USER32_SOURCE ${USER32_DIR}/CMakeLists.txt)
list(APPEND USER32_SOURCE
    ${W32SS_DIR}/user/rtl/image.c
    ${W32SS_DIR}/user/rtl/text.c)
add_library(sh4_user32_objs OBJECT ${USER32_SOURCE})
target_compile_definitions(sh4_user32_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_user32_objs PRIVATE
    ${USER32_DIR}/include ${REACTOS_SOURCE_DIR}/sdk/include/wine
    ${REACTOS_SOURCE_DIR}/sdk/include/reactos/libs/libpng ${GUI_INCLUDES})
set_target_properties(sh4_user32_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_user32_objs psdk xdk)

set(USER32_VISTA_DIR ${W32SS_DIR}/user/user32_vista)
add_library(sh4_user32_vista_objs OBJECT
    ${USER32_VISTA_DIR}/dpi.c
    ${USER32_VISTA_DIR}/wine/input.c
    ${USER32_VISTA_DIR}/wine/misc.c
    ${USER32_VISTA_DIR}/wine/sysparams.c
    ${USER32_VISTA_DIR}/wine/win.c)
target_include_directories(sh4_user32_vista_objs PRIVATE
    ${USER32_VISTA_DIR}/include ${REACTOS_SOURCE_DIR}/sdk/include/wine ${GUI_INCLUDES})
set_target_properties(sh4_user32_vista_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_user32_vista_objs psdk xdk)

sh4_pe_module(gdi32
    DLL
    FILE gdi32.dll
    BASE 0x77F00000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${GDI32_DIR}/gdi32.spec
    OBJECTS sh4_gdi32_objs sh4_um_dxguid
    LIBRARIES sh4_gdi32_wine_objs sh4_gdi32_vista_objs sh4_um_wine
              sh4_win32ksys_objs sh4_um_atan2 sh4_um_pseh
    IMPORTS user32 advapi32 kernel32 ntdll)

# The C runtime comes from ntdll, and from um_stubs.c (not from msvcrt.dll)
sh4_pe_module(user32
    DLL
    FILE user32.dll
    BASE 0x77D00000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${USER32_DIR}/user32.spec
    OBJECTS sh4_user32_objs
    LIBRARIES sh4_user32_vista_objs sh4_um_user32_wsprintf sh4_um_wine
              sh4_win32ksys_objs sh4_um_pseh sh4_um_gui_stubs
    IMPORTS gdi32 advapi32 kernel32 ntdll
    DELAY_IMPORTS usp10
    # Cursors, window button bitmaps, dialogs, menus, strings
    RESOURCES ${USER32_DIR}/user32.rc)

# kbdus.dll: the US keyboard layout. user32 (LoadKeyboardLayout) loads it to
# find its tables, win32k reads them from the file's .data section.
set(KBDUS_DIR ${REACTOS_SOURCE_DIR}/dll/keyboard/kbdus)
add_library(sh4_kbdus_objs OBJECT ${KBDUS_DIR}/kbdus.c)
set_target_properties(sh4_kbdus_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_kbdus_objs psdk xdk)

sh4_pe_module(kbdus
    DLL
    FILE kbdus.dll
    BASE 0x5FFF0000
    ENTRY 0
    SUBSYSTEM windows
    SPEC ${KBDUS_DIR}/kbdus.spec
    OBJECTS sh4_kbdus_objs
    LDSCRIPT ${SH4_PE_LDSCRIPT_KBDLAYOUT})

# advapi32.dll: the registry, security, service manager, event log and
# LSA clients (their RPC calls fail until services run), cryptography
set(IDL_DIR ${REACTOS_SOURCE_DIR}/sdk/include/reactos/idl)
include_directories(${IDL_DIR})   # widl takes the directory's include paths
add_rpc_files(client ${IDL_DIR}/eventlogrpc.idl ${IDL_DIR}/lsa.idl ${IDL_DIR}/seclogon.idl
    ${IDL_DIR}/svcctl.idl ${IDL_DIR}/winreg.idl)
add_custom_target(sh4_advapi32_rpc_headers DEPENDS
    ${CMAKE_CURRENT_BINARY_DIR}/eventlogrpc_c.h
    ${CMAKE_CURRENT_BINARY_DIR}/lsa_c.h
    ${CMAKE_CURRENT_BINARY_DIR}/seclogon_c.h
    ${CMAKE_CURRENT_BINARY_DIR}/svcctl_c.h
    ${CMAKE_CURRENT_BINARY_DIR}/winreg_c.h)

set(CRYPTLIB_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/cryptlib)
sh4_sources_from(CRYPTLIB_SOURCE ${CRYPTLIB_DIR}/CMakeLists.txt)
add_library(sh4_um_cryptlib OBJECT ${CRYPTLIB_SOURCE})
set_target_properties(sh4_um_cryptlib PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_cryptlib psdk xdk)

sh4_sources_from(ADVAPI32_SOURCE ${ADVAPI32_DIR}/CMakeLists.txt)
add_library(sh4_advapi32_objs OBJECT ${ADVAPI32_SOURCE}
    ${CMAKE_CURRENT_BINARY_DIR}/eventlogrpc_c.c
    ${CMAKE_CURRENT_BINARY_DIR}/lsa_c.c
    ${CMAKE_CURRENT_BINARY_DIR}/seclogon_c.c
    ${CMAKE_CURRENT_BINARY_DIR}/svcctl_c.c
    ${CMAKE_CURRENT_BINARY_DIR}/winreg_c.c)
target_compile_definitions(sh4_advapi32_objs PRIVATE _ADVAPI32_ UNICODE _UNICODE)
target_include_directories(sh4_advapi32_objs PRIVATE
    ${ADVAPI32_DIR} ${IDL_DIR} ${REACTOS_SOURCE_DIR}/sdk/include/reactos/drivers/ksecdd
    ${CRYPTLIB_DIR} ${CMAKE_CURRENT_BINARY_DIR} ${GUI_INCLUDES})
set_target_properties(sh4_advapi32_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_advapi32_objs psdk xdk sh4_advapi32_rpc_headers)

# The registry (win32_registry upstream: also linked into kernel32)
add_library(sh4_advapi32_registry OBJECT ${ADVAPI32_DIR}/reg/reg.c ${ADVAPI32_DIR}/reg/hkcr.c)
target_compile_definitions(sh4_advapi32_registry PRIVATE _KERNEL32_ UNICODE _UNICODE)
target_include_directories(sh4_advapi32_registry PRIVATE
    ${ADVAPI32_DIR} ${IDL_DIR} ${CMAKE_CURRENT_BINARY_DIR} ${GUI_INCLUDES})
set_target_properties(sh4_advapi32_registry PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_advapi32_registry psdk xdk sh4_advapi32_rpc_headers)

sh4_pe_module(advapi32
    DLL
    FILE advapi32.dll
    BASE 0x77DD0000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${ADVAPI32_DIR}/advapi32.spec
    OBJECTS sh4_advapi32_objs sh4_advapi32_registry
    LIBRARIES sh4_um_cryptlib sh4_um_wine sh4_um_pseh
    IMPORTS advapi32_vista rpcrt4 kernel32 ntdll
    DELAY_IMPORTS secur32
    RESOURCES ${ADVAPI32_DIR}/advapi32.rc)

# advapi32_vista.dll: the NT 6 registry routines of reg/reg.c (rpcrt4 uses
# RegDeleteTreeW), as upstream builds it
set(ADVAPI32_VISTA_DIR ${REACTOS_SOURCE_DIR}/dll/win32/advapi32_vista)
add_library(sh4_advapi32_vista_objs OBJECT
    ${ADVAPI32_VISTA_DIR}/DllMain.c
    ${ADVAPI32_DIR}/reg/reg.c)
target_compile_definitions(sh4_advapi32_vista_objs PRIVATE _ADVAPI32_ _ADVAPI32_VISTA_)
target_compile_options(sh4_advapi32_vista_objs PRIVATE
    -U_WIN32_WINNT -D_WIN32_WINNT=0x600 -UWINVER -DWINVER=0x600)
target_include_directories(sh4_advapi32_vista_objs PRIVATE
    ${ADVAPI32_VISTA_DIR} ${ADVAPI32_DIR} ${IDL_DIR} ${CMAKE_CURRENT_BINARY_DIR} ${GUI_INCLUDES})
set_target_properties(sh4_advapi32_vista_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_advapi32_vista_objs psdk xdk sh4_advapi32_rpc_headers)

sh4_pe_module(advapi32_vista
    DLL
    FILE advapi32_vista.dll
    BASE 0x7c090000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${ADVAPI32_VISTA_DIR}/advapi32_vista.spec
    OBJECTS sh4_advapi32_vista_objs
    LIBRARIES sh4_um_wine sh4_um_pseh
    IMPORTS advapi32 kernel32 ntdll
    RESOURCES ${ADVAPI32_VISTA_DIR}/advapi32_vista.rc)

# winsrv.dll: the USER server (usersrv) and the console server (consrv,
# with its GUI terminal and the concfg settings library). What consrv
# delay-loads from shell32/ole32 (console shortcuts) and psapi is in
# winsrv_stubs.c.
set(WINSRV_DIR ${W32SS_DIR}/user/winsrv)

add_library(sh4_winsrv_objs OBJECT
    winsrv_stubs.c
    ${WINSRV_DIR}/init.c
    ${WINSRV_DIR}/usersrv/harderror.c
    ${WINSRV_DIR}/usersrv/init.c
    ${WINSRV_DIR}/usersrv/register.c
    ${WINSRV_DIR}/usersrv/shutdown.c)
target_compile_definitions(sh4_winsrv_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_winsrv_objs PRIVATE
    ${WINSRV_DIR} ${WINSRV_DIR}/usersrv ${WINSRV_DIR}/consrv ${WINSRV_DIR}/concfg
    ${GUI_INCLUDES})
target_compile_options(sh4_winsrv_objs PRIVATE -Wno-unused-parameter)
set_target_properties(sh4_winsrv_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_winsrv_objs psdk xdk bugcodes)

sh4_sources_from(CONSRV_SOURCE ${WINSRV_DIR}/consrv.cmake LIST CONSRV_SOURCE)
add_library(sh4_consrv_objs OBJECT
    ${CONSRV_SOURCE}
    ${WINSRV_DIR}/concfg/font.c
    ${WINSRV_DIR}/concfg/settings.c)
target_compile_definitions(sh4_consrv_objs PRIVATE UNICODE _UNICODE)
# consrv.cmake: built for NT6 (the options come after the global -D)
target_compile_options(sh4_consrv_objs PRIVATE -Wno-unused-parameter
    -U_WIN32_WINNT -D_WIN32_WINNT=0x600)
target_include_directories(sh4_consrv_objs PRIVATE
    ${WINSRV_DIR} ${WINSRV_DIR}/consrv ${WINSRV_DIR}/concfg ${GUI_INCLUDES})
set_target_properties(sh4_consrv_objs PROPERTIES SH4_USER_MODE TRUE)
# GCC 15 (SH) fails on GetSelectionBeginEnd: "unable to find a register to
# spill in class R0_REGS". The inlined gUSA sequence of
# _InterlockedExchange16 clobbers R0/R1 while the 16-bit stores with a
# displacement next to it need R0. Without temporary expression
# replacement the allocation succeeds (-O1, -O2 fail as well).
set_source_files_properties(${WINSRV_DIR}/consrv/frontends/gui/conwnd.c
    PROPERTIES COMPILE_OPTIONS "-fno-tree-ter")
add_dependencies(sh4_consrv_objs psdk xdk bugcodes)

sh4_pe_module(winsrv
    DLL
    FILE winsrv.dll
    BASE 0x75B00000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${WINSRV_DIR}/winsrv.spec
    OBJECTS sh4_winsrv_objs sh4_consrv_objs
    LIBRARIES sh4_win32ksys_objs sh4_um_pseh
    IMPORTS basesrv csrsrv user32 gdi32 advapi32 kernel32 ntdll
    # Console window menus, dialogs and strings
    RESOURCES ${WINSRV_DIR}/winsrv.rc)
