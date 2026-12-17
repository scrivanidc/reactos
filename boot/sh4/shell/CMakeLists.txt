#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the shell: kernelbase_ros, shcore, shlwapi, shell32,
#              shdocvw, browseui, userenv, setupapi, psapi and explorer.exe
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# The unchanged sources, definitions and imports of the upstream
# CMakeLists.txt files. The static libraries upstream links (evalcmd,
# kernelbase_static) are object libraries in LIBRARIES, so
# only what is used is linked; crtheap is msvcrt's heap and _recalloc. The
# C++ files are built with the runtime of boot/sh4/cpprt. The image bases
# are those of sdk/cmake/baseaddress.cmake.
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

set(WIN32_DIR ${REACTOS_SOURCE_DIR}/dll/win32)
set(WINE_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/wine)
set(WINE_BINARY_INCLUDE ${REACTOS_BINARY_DIR}/sdk/include/wine)
set(PSEH_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/lib/pseh/include)
set(ATL_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/atl)
set(CPP_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/c++)
set(KERNELBASE_DIR ${WIN32_DIR}/kernelbase)
set(SHCORE_DIR ${WIN32_DIR}/shcore)
set(SHLWAPI_DIR ${WIN32_DIR}/shlwapi)
set(SHELL32_DIR ${WIN32_DIR}/shell32)

# Delay-loaded, not built yet: calling them fails (delayimp raises
# ERROR_MOD_NOT_FOUND). shlwapi imports wininet (URL and cache helpers)
# directly upstream; here it is delay-loaded too, as Winsock and the
# network stack are not built.
sh4_pe_declare_import(comdlg32 comdlg32.dll ${WIN32_DIR}/comdlg32/comdlg32.spec)
sh4_pe_declare_import(mpr mpr.dll ${WIN32_DIR}/mpr/mpr.spec)
sh4_pe_declare_import(mlang mlang.dll ${WIN32_DIR}/mlang/mlang.spec)
sh4_pe_declare_import(shell32 shell32.dll ${SHELL32_DIR}/shell32.spec)

# userenv.dll: user profiles (the profile list, a new user's profile made
# from the Default one, the user hive loaded at logon), environment blocks
# and the profile directories shell32 and shlwapi use. winlogon, userinit
# and services.exe import it. dcwin32 points the LocalSystem profile at the
# Default profile, as on the LiveCD (boot/sh4/dcwin32).
set(USERENV_DIR ${WIN32_DIR}/userenv)
sh4_sources_from(USERENV_SOURCE ${USERENV_DIR}/CMakeLists.txt)
add_library(sh4_userenv_objs OBJECT ${USERENV_SOURCE})
target_compile_definitions(sh4_userenv_objs PRIVATE STATIC_PATHCCH)
target_include_directories(sh4_userenv_objs PRIVATE ${USERENV_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_userenv_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_userenv_objs psdk xdk)

sh4_pe_module(userenv
    DLL
    FILE userenv.dll
    BASE 0x79c80000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${USERENV_DIR}/userenv.spec
    OBJECTS sh4_userenv_objs
    LIBRARIES sh4_um_pathcch sh4_um_uuid sh4_um_pseh
    IMPORTS advapi32 advapi32_vista user32 msvcrt kernel32 ntdll
    RESOURCES ${USERENV_DIR}/userenv.rc)

# _recalloc of crtheap (msvcrt.dll has none before NT 6); the rest of
# crtheap is msvcrt's heap functions
add_library(sh4_um_recalloc OBJECT ${REACTOS_SOURCE_DIR}/sdk/lib/crtheap/_recalloc.c)
set_target_properties(sh4_um_recalloc PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_recalloc psdk xdk)

# What msvcrtex (sdk/lib/crt/msvcrtex.cmake) adds to msvcrt.dll before NT 6:
# _CrtDbgReportW (the ATL assertions of the _DEBUG builds) and isblank
set(CRT_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/crt)
add_library(sh4_um_msvcrtex OBJECT
    ${CRT_DIR}/misc/dbgrpt.cpp
    ${CRT_DIR}/misc/isblank.c
    ${CRT_DIR}/misc/iswblank.c)
target_include_directories(sh4_um_msvcrtex PRIVATE ${CPP_INCLUDE} ${CRT_DIR}/include)
set_target_properties(sh4_um_msvcrtex PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_msvcrtex psdk xdk)

#
# kernelbase_ros.dll: the string, path and URL functions of Wine's
# kernelbase (shlwapi forwards to them)
#
add_library(sh4_kernelbase_static OBJECT
    ${KERNELBASE_DIR}/wine/locale.c
    ${KERNELBASE_DIR}/wine/path.c
    ${KERNELBASE_DIR}/wine/string.c)
target_compile_definitions(sh4_kernelbase_static PRIVATE
    __WINESRC__ _WINE _KERNELBASE_ _KERNEL32_
    wcsnicmp=_wcsnicmp wcsicmp=_wcsicmp strnicmp=_strnicmp
    WINSHLWAPI= WINPATHCCHAPI= PATHCCH_NO_DEPRECATE=)
target_compile_options(sh4_kernelbase_static PRIVATE
    -U_WIN32_WINNT -D_WIN32_WINNT=0xA01 -UWINVER -DWINVER=0xA01
    -Wno-unused-function -Wno-unknown-pragmas -Wno-unused-variable -Wno-unused-value)
target_include_directories(sh4_kernelbase_static BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
target_include_directories(sh4_kernelbase_static PRIVATE ${PSEH_INCLUDE})
set_target_properties(sh4_kernelbase_static PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_kernelbase_static psdk xdk wineheaders)

add_library(sh4_kernelbase_ros_objs OBJECT ${KERNELBASE_DIR}/DllMain.c)
target_compile_definitions(sh4_kernelbase_ros_objs PRIVATE __WINESRC__ _WINE _KERNELBASE_)
target_include_directories(sh4_kernelbase_ros_objs BEFORE PRIVATE ${WINE_INCLUDE})
set_target_properties(sh4_kernelbase_ros_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_kernelbase_ros_objs psdk xdk)

sh4_pe_module(kernelbase_ros
    DLL
    FILE kernelbase_ros.dll
    BASE 0x7c530000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${KERNELBASE_DIR}/kernelbase_ros.spec
    OBJECTS sh4_kernelbase_ros_objs
    LIBRARIES sh4_kernelbase_static sh4_um_wine sh4_um_pseh
    IMPORTS msvcrt advapi32 advapi32_vista kernel32 kernel32_vista ntdll ntdll_vista
    OLDNAMES)

#
# shcore.dll
#
add_library(sh4_shcore_objs OBJECT ${SHCORE_DIR}/main.c)
target_compile_definitions(sh4_shcore_objs PRIVATE __WINESRC__ CONST_VTABLE=)
target_compile_options(sh4_shcore_objs PRIVATE -U_WIN32_WINNT -D_WIN32_WINNT=0x600)
target_include_directories(sh4_shcore_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
set_target_properties(sh4_shcore_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_shcore_objs psdk xdk wineheaders)

sh4_pe_module(shcore
    DLL
    FILE shcore.dll
    BASE 0x71160000
    ENTRY 0
    SUBSYSTEM console
    SPEC ${SHCORE_DIR}/shcore.spec
    OBJECTS sh4_shcore_objs
    LIBRARIES sh4_um_wine sh4_um_wine_dll_canunload sh4_um_uuid sh4_um_recalloc
    IMPORTS combase advapi32 advapi32_vista msvcrt kernel32 ntdll)

#
# shlwapi.dll
#
set(SHLWAPI_DEFINITIONS __WINESRC__ _SHLWAPI_ wcsicmp=strcmpiW UNICODE _UNICODE)
set(SHLWAPI_OPTIONS -U_WIN32_WINNT -D_WIN32_WINNT=0x600)

# evalcmd (shell32/evalcmd), linked into shlwapi before NT 6
add_library(sh4_evalcmd OBJECT
    ${SHELL32_DIR}/evalcmd/evalcmd.cpp
    ${SHELL32_DIR}/evalcmd/elements.cpp)
target_compile_definitions(sh4_evalcmd PRIVATE _SHLWAPI_)
target_include_directories(sh4_evalcmd PRIVATE ${CPP_INCLUDE} ${PSEH_INCLUDE})
set_target_properties(sh4_evalcmd PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_evalcmd psdk xdk)

sh4_sources_from(SHLWAPI_SOURCE ${SHLWAPI_DIR}/CMakeLists.txt)
sh4_sources_from(SHLWAPI_SKIP_SOURCE ${SHLWAPI_DIR}/CMakeLists.txt LIST PCH_SKIP_SOURCE)
add_library(sh4_shlwapi_objs OBJECT ${SHLWAPI_SOURCE} ${SHLWAPI_SKIP_SOURCE}
    ${SHLWAPI_DIR}/policy.cpp
    ${SHLWAPI_DIR}/propbag.cpp
    ${SHLWAPI_DIR}/querysrc.cpp
    ${SHLWAPI_DIR}/utils.cpp)
target_compile_definitions(sh4_shlwapi_objs PRIVATE ${SHLWAPI_DEFINITIONS})
target_compile_options(sh4_shlwapi_objs PRIVATE ${SHLWAPI_OPTIONS}
    $<$<COMPILE_LANGUAGE:CXX>:-Wno-overloaded-virtual> $<$<COMPILE_LANGUAGE:CXX>:-Wno-aligned-new>)
target_include_directories(sh4_shlwapi_objs BEFORE PRIVATE ${WINE_INCLUDE} ${ATL_DIR})
target_include_directories(sh4_shlwapi_objs PRIVATE ${SHLWAPI_DIR} ${SHELL32_DIR}/evalcmd
    ${WINE_BINARY_INCLUDE} ${CPP_INCLUDE} ${PSEH_INCLUDE})
set_target_properties(sh4_shlwapi_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_shlwapi_objs psdk xdk wineheaders)

# autocomp.cpp: ATL's atlbase.h, not Wine's
add_library(sh4_shlwapi_autocomp OBJECT ${SHLWAPI_DIR}/autocomp.cpp)
target_compile_definitions(sh4_shlwapi_autocomp PRIVATE ${SHLWAPI_DEFINITIONS} _ATL_NO_EXCEPTIONS)
target_compile_options(sh4_shlwapi_autocomp PRIVATE ${SHLWAPI_OPTIONS} -Wno-overloaded-virtual)
target_include_directories(sh4_shlwapi_autocomp PRIVATE ${SHLWAPI_DIR} ${ATL_DIR}
    ${CPP_INCLUDE} ${PSEH_INCLUDE})
set_target_properties(sh4_shlwapi_autocomp PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_shlwapi_autocomp psdk xdk)

sh4_pe_module(shlwapi
    DLL
    FILE shlwapi.dll
    BASE 0x7bd00000
    ENTRY __DllMainCRTStartup
    SUBSYSTEM console
    SPEC ${SHLWAPI_DIR}/shlwapi.spec
    OBJECTS sh4_shlwapi_objs sh4_shlwapi_autocomp
    LIBRARIES sh4_evalcmd sh4_um_pathcch sh4_um_crtinit sh4_um_cpprt
              sh4_um_wine sh4_um_uuid sh4_um_pseh sh4_um_recalloc
    IMPORTS shcore user32 gdi32 advapi32 msvcrt kernelbase_ros kernel32 kernel32_vista ntdll
    OLDNAMES
    DELAY_IMPORTS wininet userenv oleaut32 ole32 comctl32 comdlg32 mpr mlang urlmon shell32
                  winmm version
    RESOURCES ${SHLWAPI_DIR}/shlwapi.rc)

# dcshell.dll: the shell test DLL of dcwin32 (boot/sh4/dcwin32)
set(DCWIN32_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../dcwin32)
add_library(sh4_dcshell_objs OBJECT ${DCWIN32_DIR}/dcshell.c)
target_compile_definitions(sh4_dcshell_objs PRIVATE UNICODE _UNICODE)
set_target_properties(sh4_dcshell_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_dcshell_objs psdk xdk)

sh4_pe_module(dcshell
    DLL
    FILE dcshell.dll
    BASE 0x10200000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${DCWIN32_DIR}/dcshell.spec
    OBJECTS sh4_dcshell_objs
    LIBRARIES sh4_um_uuid
    IMPORTS shlwapi oleaut32 user32 gdi32 msvcrt kernel32 ntdll)

#
# shell32.dll
#
set(BROWSEUI_DIR ${WIN32_DIR}/browseui)
set(SHDOCVW_DIR ${WIN32_DIR}/shdocvw)

# Delay-loaded, not built: calling them fails (ERROR_MOD_NOT_FOUND).
# comdlg32 (file dialogs) is a direct import upstream.
sh4_pe_declare_import(powrprof powrprof.dll ${WIN32_DIR}/powrprof/powrprof.spec)
sh4_pe_declare_import(devmgr devmgr.dll ${WIN32_DIR}/devmgr/devmgr.spec)
sh4_pe_declare_import(winspool winspool.drv ${REACTOS_SOURCE_DIR}/win32ss/printing/base/winspool/winspool.spec)
sh4_pe_declare_import(fmifs fmifs.dll ${WIN32_DIR}/fmifs/fmifs.spec)
sh4_pe_declare_import(netapi32 netapi32.dll ${WIN32_DIR}/netapi32/netapi32.spec)
sh4_pe_declare_import(ieframe ieframe.dll ${WIN32_DIR}/ieframe/ieframe.spec)
# Built below, importing from each other
sh4_pe_declare_import(shdocvw shdocvw.dll ${SHDOCVW_DIR}/shdocvw.spec)
sh4_pe_declare_import(browseui browseui.dll ${BROWSEUI_DIR}/browseui.spec)

#
# sh4_typelib(<target> <output .tlb> <idl file>)
# A type library for a .rc file (as add_typelib(); they import stdole2.tlb)
#
function(sh4_typelib TARGET OUTPUT IDL)
    get_includes(_includes)
    string(REPLACE "-I" "-L" _libs "${_includes}")
    get_filename_component(_out_dir ${OUTPUT} DIRECTORY)
    add_custom_command(
        OUTPUT ${OUTPUT}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${_out_dir}
        COMMAND native-widl ${_includes} ${_libs}
                -L${REACTOS_BINARY_DIR}/sdk/include/psdk ${IDL_FLAGS} -t -o ${OUTPUT} ${IDL}
        DEPENDS ${IDL} native-widl stdole2)
    add_custom_target(${TARGET} DEPENDS ${OUTPUT})
endfunction()

set(SHELL32_GEN ${CMAKE_CURRENT_BINARY_DIR}/shell32_gen)
sh4_typelib(sh4_shell32_tlb ${SHELL32_GEN}/shell32_shldisp.tlb ${SHELL32_DIR}/shell32_shldisp.idl)

set(SHELL32_DEFINITIONS _SHELL32_ _WINE UNICODE _UNICODE _DEBUG=1 _ATL_NO_EXCEPTIONS)
set(SHELL32_OPTIONS -U_WIN32_WINNT -D_WIN32_WINNT=0x600
    $<$<COMPILE_LANGUAGE:CXX>:-Wno-overloaded-virtual> $<$<COMPILE_LANGUAGE:CXX>:-Wno-aligned-new>)
set(SHELL32_INCLUDES ${SHELL32_DIR} ${SHELL32_GEN} ${ATL_DIR} ${CPP_INCLUDE} ${PSEH_INCLUDE})

sh4_sources_from(SHELL32_SOURCE ${SHELL32_DIR}/CMakeLists.txt CXX)
sh4_sources_from(SHELL32_WINE_SOURCE ${SHELL32_DIR}/CMakeLists.txt LIST WINE_SOURCE)
sh4_sources_from(SHELLMENU_SOURCE ${SHELL32_DIR}/shellmenu/CMakeLists.txt CXX)
sh4_sources_from(SHELLDESKTOP_SOURCE ${SHELL32_DIR}/shelldesktop/CMakeLists.txt CXX)
sh4_sources_from(RECYCLEBIN_SOURCE ${SHELL32_DIR}/shellrecyclebin/CMakeLists.txt CXX)

add_library(sh4_shell32_objs OBJECT ${SHELL32_SOURCE} ${SHELL32_DIR}/vista.c)
add_library(sh4_shell32_wine OBJECT ${SHELL32_WINE_SOURCE})
add_library(sh4_shell32_parts OBJECT ${SHELLMENU_SOURCE} ${SHELLDESKTOP_SOURCE}
    ${RECYCLEBIN_SOURCE} ${SHELL32_DIR}/shellrecyclebin/guid.c)
foreach(_target sh4_shell32_objs sh4_shell32_wine sh4_shell32_parts)
    target_compile_definitions(${_target} PRIVATE ${SHELL32_DEFINITIONS})
    target_compile_options(${_target} PRIVATE ${SHELL32_OPTIONS})
    target_include_directories(${_target} PRIVATE ${SHELL32_INCLUDES})
    set_target_properties(${_target} PROPERTIES SH4_USER_MODE TRUE)
    add_dependencies(${_target} psdk xdk sh4_shell32_tlb)
endforeach()
target_compile_definitions(sh4_shell32_wine PRIVATE CONST_VTABLE=)

sh4_pe_module(shell32
    DLL
    FILE shell32.dll
    BASE 0x7abd0000
    ENTRY __DllMainCRTStartup
    SUBSYSTEM console
    SPEC ${SHELL32_DIR}/shell32.spec
    OBJECTS sh4_shell32_objs sh4_shell32_wine sh4_shell32_parts
    LIBRARIES sh4_um_crtinit sh4_um_cpprt sh4_um_wine sh4_um_uuid sh4_um_pseh sh4_um_recalloc
              sh4_um_msvcrtex
    IMPORTS advapi32 gdi32 user32 comctl32 shlwapi shcore msvcrt kernel32 ntdll
    OLDNAMES
    DELAY_IMPORTS comdlg32 powrprof shdocvw devmgr winspool winmm mpr uxtheme ole32
                  oleaut32 userenv browseui version fmifs netapi32 secur32
    RESOURCES ${SHELL32_DIR}/shell32.rc
    RC_DEPENDS ${SHELL32_GEN}/shell32_shldisp.tlb)

#
# shdocvw.dll
#
set(SHDOCVW_GEN ${CMAKE_CURRENT_BINARY_DIR}/shdocvw_gen)
sh4_typelib(sh4_shdocvw_tlb ${SHDOCVW_GEN}/shdocvw_v1.tlb ${SHDOCVW_DIR}/res/shdocvw_v1.idl)

sh4_sources_from(SHDOCVW_SOURCE ${SHDOCVW_DIR}/CMakeLists.txt)
add_library(sh4_shdocvw_objs OBJECT ${SHDOCVW_SOURCE})
target_include_directories(sh4_shdocvw_objs BEFORE PRIVATE ${WINE_INCLUDE})
add_library(sh4_shdocvw_sublib OBJECT
    ${SHDOCVW_DIR}/CExplorerBand.cpp
    ${SHDOCVW_DIR}/CFavBand.cpp
    ${SHDOCVW_DIR}/CNSCBand.cpp
    ${SHDOCVW_DIR}/mrulist.cpp
    ${SHDOCVW_DIR}/objects.cpp
    ${SHDOCVW_DIR}/utility.cpp
    ${SHDOCVW_DIR}/winlist.cpp)
foreach(_target sh4_shdocvw_objs sh4_shdocvw_sublib)
    target_compile_definitions(${_target} PRIVATE _SHDOCVW_ UNICODE _UNICODE _ATL_NO_EXCEPTIONS)
    target_compile_options(${_target} PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:-Wno-overloaded-virtual> $<$<COMPILE_LANGUAGE:CXX>:-Wno-aligned-new>)
    target_include_directories(${_target} PRIVATE ${SHDOCVW_DIR} ${SHDOCVW_GEN} ${ATL_DIR}
        ${CPP_INCLUDE} ${PSEH_INCLUDE})
    set_target_properties(${_target} PROPERTIES SH4_USER_MODE TRUE)
    add_dependencies(${_target} psdk xdk sh4_shdocvw_tlb)
endforeach()

sh4_pe_module(shdocvw
    DLL
    FILE shdocvw.dll
    BASE 0x71090000
    ENTRY __DllMainCRTStartup
    SUBSYSTEM console
    SPEC ${SHDOCVW_DIR}/shdocvw.spec
    OBJECTS sh4_shdocvw_objs sh4_shdocvw_sublib
    LIBRARIES sh4_um_crtinit sh4_um_cpprt sh4_um_wine sh4_um_uuid sh4_um_pseh sh4_um_recalloc
              sh4_um_msvcrtex
    IMPORTS shlwapi advapi32 msvcrt comctl32 kernel32 ntdll
    OLDNAMES
    DELAY_IMPORTS shell32 user32 gdi32 ole32 oleaut32 ieframe
    RESOURCES ${SHDOCVW_DIR}/shdocvw.rc
    RC_DEPENDS ${SHDOCVW_GEN}/shdocvw_v1.tlb)

#
# browseui.dll (mpr, network drives, is delay-loaded)
#
sh4_sources_from(BROWSEUI_SOURCE ${BROWSEUI_DIR}/CMakeLists.txt CXX)
sh4_sources_from(BROWSEUI_SKIP_SOURCE ${BROWSEUI_DIR}/CMakeLists.txt LIST PCH_SKIP_SOURCE)
sh4_sources_from(SHELLBARS_SOURCE ${BROWSEUI_DIR}/shellbars/CMakeLists.txt CXX)
sh4_sources_from(SHELLFIND_SOURCE ${BROWSEUI_DIR}/shellfind/CMakeLists.txt CXX)
add_library(sh4_browseui_objs OBJECT ${BROWSEUI_SOURCE} ${BROWSEUI_SKIP_SOURCE}
    ${SHELLBARS_SOURCE} ${SHELLFIND_SOURCE})
target_compile_definitions(sh4_browseui_objs PRIVATE UNICODE _UNICODE _ATL_NO_EXCEPTIONS)
target_compile_options(sh4_browseui_objs PRIVATE -Wno-unused-but-set-variable
    $<$<COMPILE_LANGUAGE:CXX>:-Wno-overloaded-virtual> $<$<COMPILE_LANGUAGE:CXX>:-Wno-aligned-new>)
target_include_directories(sh4_browseui_objs PRIVATE ${BROWSEUI_DIR} ${BROWSEUI_DIR}/shellbars
    ${BROWSEUI_DIR}/shellfind ${ATL_DIR} ${CPP_INCLUDE} ${PSEH_INCLUDE})
set_target_properties(sh4_browseui_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_browseui_objs psdk xdk)

sh4_pe_module(browseui
    DLL
    FILE browseui.dll
    BASE 0x78ce0000
    ENTRY __DllMainCRTStartup
    SUBSYSTEM console
    SPEC ${BROWSEUI_DIR}/browseui.spec
    OBJECTS sh4_browseui_objs
    LIBRARIES sh4_um_crtinit sh4_um_cpprt sh4_um_wine sh4_um_uuid sh4_um_pseh sh4_um_recalloc
              sh4_um_msvcrtex
    IMPORTS uxtheme shdocvw shlwapi shell32 comctl32 gdi32 ole32 oleaut32 user32 advapi32
            msvcrt kernel32 ntdll
    OLDNAMES
    DELAY_IMPORTS mpr
    RESOURCES ${BROWSEUI_DIR}/browseui.rc)

#
# setupapi.dll from upstream (device installation, INF files, the Plug and
# Play manager client); its RPC calls to umpnpmgr fail until services run
#
set(SETUPAPI_DIR ${WIN32_DIR}/setupapi)
set(IDL_DIR ${REACTOS_SOURCE_DIR}/sdk/include/reactos/idl)
include_directories(${IDL_DIR})   # widl takes the directory's include paths
add_rpc_files(client ${IDL_DIR}/pnp.idl)
sh4_pe_declare_import(wintrust wintrust.dll ${WIN32_DIR}/wintrust/wintrust.spec)
sh4_sources_from(SETUPAPI_SOURCE ${SETUPAPI_DIR}/CMakeLists.txt)
add_library(sh4_setupapi_objs OBJECT ${SETUPAPI_SOURCE} ${CMAKE_CURRENT_BINARY_DIR}/pnp_c.c)
target_compile_definitions(sh4_setupapi_objs PRIVATE _SETUPAPI_ _CFGMGR32_ UNICODE _UNICODE)
target_include_directories(sh4_setupapi_objs PRIVATE ${SETUPAPI_DIR} ${WINE_INCLUDE} ${IDL_DIR}
    ${CMAKE_CURRENT_BINARY_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_setupapi_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_setupapi_objs psdk xdk)

sh4_pe_module(setupapi
    DLL
    FILE setupapi.dll
    BASE 0x7a8b0000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${SETUPAPI_DIR}/setupapi.spec
    OBJECTS sh4_setupapi_objs
    LIBRARIES sh4_um_wine sh4_um_uuid sh4_um_pseh
    IMPORTS gdi32 comctl32 advapi32 user32 rpcrt4 version msvcrt kernel32 ntdll
    OLDNAMES
    DELAY_IMPORTS comdlg32 shell32 winspool wintrust
    RESOURCES ${SETUPAPI_DIR}/setupapi.rc)

#
# psapi.dll
#
set(PSAPI_DIR ${WIN32_DIR}/psapi)
sh4_pe_declare_import(psapi psapi.dll ${PSAPI_DIR}/psapi.spec)
add_library(sh4_psapi_objs OBJECT ${PSAPI_DIR}/main.c ${PSAPI_DIR}/psapi.c)
target_include_directories(sh4_psapi_objs PRIVATE ${PSEH_INCLUDE})
set_target_properties(sh4_psapi_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_psapi_objs psdk xdk)

sh4_pe_module(psapi
    DLL
    FILE psapi.dll
    BASE 0x7a560000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${PSAPI_DIR}/psapi.spec
    OBJECTS sh4_psapi_objs
    LIBRARIES sh4_um_pseh
    IMPORTS kernel32 ntdll
    RESOURCES ${PSAPI_DIR}/psapi.rc)

#
# explorer.exe, with the wWinMain entry point of boot/sh4/cpprt
#
set(EXPLORER_DIR ${REACTOS_SOURCE_DIR}/base/shell/explorer)
sh4_sources_from(EXPLORER_SOURCE ${EXPLORER_DIR}/CMakeLists.txt CXX)
add_library(sh4_explorer_objs OBJECT ${EXPLORER_SOURCE})
target_compile_definitions(sh4_explorer_objs PRIVATE UNICODE _UNICODE _DEBUG=1 _ATL_NO_EXCEPTIONS)
target_compile_options(sh4_explorer_objs PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:-Wno-overloaded-virtual> $<$<COMPILE_LANGUAGE:CXX>:-Wno-aligned-new>)
target_include_directories(sh4_explorer_objs PRIVATE ${EXPLORER_DIR} ${ATL_DIR} ${CPP_INCLUDE}
    ${PSEH_INCLUDE})
set_target_properties(sh4_explorer_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_explorer_objs psdk xdk)

sh4_pe_module(explorer
    FILE explorer.exe
    BASE 0x01000000
    ENTRY _wWinMainCRTStartup
    SUBSYSTEM windows
    OBJECTS sh4_explorer_objs
    LIBRARIES sh4_um_crtinit sh4_um_cpprt sh4_um_wine sh4_um_uuid sh4_um_pseh sh4_um_recalloc
              sh4_um_msvcrtex
    IMPORTS advapi32 gdi32 user32 comctl32 ole32 oleaut32 shell32 browseui shlwapi shdocvw
            version uxtheme msvcrt kernel32 ntdll
    OLDNAMES
    DELAY_IMPORTS setupapi psapi
    RESOURCES ${EXPLORER_DIR}/explorer.rc)

#
# mpr.dll (WNet: network drives and connections). shlwapi, shell32 and
# browseui delay-load it; without it a call raised an unhandled
# ERROR_MOD_NOT_FOUND and took explorer down. With no network provider
# installed, its functions report that there is no network.
#
set(MPR_DIR ${WIN32_DIR}/mpr)
sh4_sources_from(MPR_SOURCE ${MPR_DIR}/CMakeLists.txt)
add_library(sh4_mpr_objs OBJECT ${MPR_SOURCE})
target_compile_definitions(sh4_mpr_objs PRIVATE _CRT_NON_CONFORMING_SWPRINTFS _WINE __WINESRC__)
target_include_directories(sh4_mpr_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
target_include_directories(sh4_mpr_objs PRIVATE ${MPR_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_mpr_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_mpr_objs psdk xdk wineheaders)

sh4_pe_module(mpr
    DLL
    FILE mpr.dll
    BASE 0x7a860000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${MPR_DIR}/mpr.spec
    OBJECTS sh4_mpr_objs
    LIBRARIES sh4_um_wine
    IMPORTS advapi32 user32 msvcrt kernel32 ntdll
    OLDNAMES
    RESOURCES ${MPR_DIR}/mpr.rc)

#
# atl100.dll: the registrar (AtlCreateRegistrar) that registers the Wine
# modules' WINE_REGISTRY scripts (__wine_register_resources). Only the
# "register" child of dcwin32 loads it. The type library of ATL itself
# is not registered.
#
set(ATL100_DIR ${WIN32_DIR}/atl100)
set(ATLDLL_DIR ${WIN32_DIR}/atl)
add_library(sh4_atl100_objs OBJECT
    ${ATLDLL_DIR}/atl.c ${ATLDLL_DIR}/atl_ax.c ${ATLDLL_DIR}/registrar.c)
target_compile_definitions(sh4_atl100_objs PRIVATE _ATL_VER=_ATL_VER_100 _WINE __WINESRC__)
target_compile_options(sh4_atl100_objs PRIVATE -U_WIN32_WINNT -D_WIN32_WINNT=0x600)
target_include_directories(sh4_atl100_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
target_include_directories(sh4_atl100_objs PRIVATE ${ATL100_DIR} ${ATLDLL_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_atl100_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_atl100_objs psdk xdk wineheaders)

sh4_pe_module(atl100
    DLL
    FILE atl100.dll
    BASE 0x79150000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${ATL100_DIR}/atl100.spec
    OBJECTS sh4_atl100_objs
    LIBRARIES sh4_um_wine sh4_um_uuid
    IMPORTS ole32 oleaut32 user32 gdi32 advapi32 advapi32_vista shlwapi msvcrt kernel32 ntdll
    OLDNAMES)
