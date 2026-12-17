#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the system tools: the user-mode Plug and Play manager
#              and its host, the Device Manager, the services, event and
#              configuration tools, the power and hardware applets
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# The unchanged sources, definitions and imports of the upstream
# CMakeLists.txt files (ROADMAP-SH4.md stage 4). svchost.exe hosts the
# DcomLaunch group (DcomLaunch, PlugPlay); dcwin32 makes PlugPlay start
# with the system, as setup does (syssetup, EnableUserModePnpManager). The
# image bases are those of sdk/cmake/baseaddress.cmake; programs load at
# 0x01000000.
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

set(WIN32_DIR ${REACTOS_SOURCE_DIR}/dll/win32)
set(CPL_DIR ${REACTOS_SOURCE_DIR}/dll/cpl)
set(APPS_DIR ${REACTOS_SOURCE_DIR}/base/applications)
set(SERVICES_DIR ${REACTOS_SOURCE_DIR}/base/services)
set(PSEH_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/lib/pseh/include)
set(IDL_DIR ${REACTOS_SOURCE_DIR}/sdk/include/reactos/idl)
set(ATL_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/atl)
set(CPP_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/c++)
set(DEVMGR_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/reactos/dll/devmgr)
include_directories(${IDL_DIR})   # widl takes the directory's include paths

add_rpc_files(server ${IDL_DIR}/pnp.idl)
set(GEN ${CMAKE_CURRENT_BINARY_DIR})

#
# svchost.exe (the host of the services that are DLLs: the groups of
# HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\SvcHost). It has its
# own entry point and no C runtime; netapi32 (NetBIOS) and ole32 (COM
# security of a group that asks for it) are delay-loaded.
#
set(SVCHOST_DIR ${SERVICES_DIR}/svchost)
add_library(sh4_svchost_objs OBJECT
    ${SVCHOST_DIR}/globals.c ${SVCHOST_DIR}/registry.c ${SVCHOST_DIR}/rpcsrv.c
    ${SVCHOST_DIR}/netbios.c ${SVCHOST_DIR}/svchost.c ${SVCHOST_DIR}/security.cxx)
target_compile_definitions(sh4_svchost_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_svchost_objs PRIVATE ${SVCHOST_DIR} ${CPP_INCLUDE} ${PSEH_INCLUDE})
set_target_properties(sh4_svchost_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_svchost_objs psdk xdk)

sh4_pe_module(svchost
    FILE svchost.exe
    BASE 0x01000000
    ENTRY _wmainCRTStartup
    SUBSYSTEM console
    OBJECTS sh4_svchost_objs
    LIBRARIES sh4_um_uuid
    IMPORTS advapi32 rpcrt4 kernel32 ntdll
    DELAY_IMPORTS netapi32 ole32
    RESOURCES ${SVCHOST_DIR}/svchost.rc)

#
# dcomlaunch.dll (the DcomLaunch service: a stub that answers device
# events with a node identifier for the UUIDs)
#
set(DCOMLAUNCH_DIR ${SERVICES_DIR}/dcomlaunch)
add_library(sh4_dcomlaunch_objs OBJECT ${DCOMLAUNCH_DIR}/dcomlaunch.c ${DCOMLAUNCH_DIR}/network.c)
target_compile_definitions(sh4_dcomlaunch_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_dcomlaunch_objs PRIVATE ${DCOMLAUNCH_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_dcomlaunch_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_dcomlaunch_objs psdk xdk)

sh4_pe_module(dcomlaunch
    DLL
    FILE dcomlaunch.dll
    BASE 0x75c00000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${DCOMLAUNCH_DIR}/dcomlaunch.spec
    OBJECTS sh4_dcomlaunch_objs
    IMPORTS advapi32 msvcrt kernel32 ntdll
    RESOURCES ${DCOMLAUNCH_DIR}/dcomlaunch.rc)

#
# umpnpmgr.dll (the PlugPlay service: the RPC server of the configuration
# manager calls of setupapi, device events, device installation)
#
set(UMPNPMGR_DIR ${SERVICES_DIR}/umpnpmgr)
add_library(sh4_umpnpmgr_objs OBJECT
    ${UMPNPMGR_DIR}/event.c ${UMPNPMGR_DIR}/install.c ${UMPNPMGR_DIR}/rpcserver.c
    ${UMPNPMGR_DIR}/umpnpmgr.c ${GEN}/pnp_s.c
    ${REACTOS_SOURCE_DIR}/sdk/lib/wdmguid/wdmguid.c)
target_compile_definitions(sh4_umpnpmgr_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_umpnpmgr_objs PRIVATE ${UMPNPMGR_DIR} ${GEN} ${PSEH_INCLUDE})
set_target_properties(sh4_umpnpmgr_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_umpnpmgr_objs psdk xdk)

sh4_pe_module(umpnpmgr
    DLL
    FILE umpnpmgr.dll
    BASE 0x70480000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${UMPNPMGR_DIR}/umpnpmgr.spec
    OBJECTS sh4_umpnpmgr_objs
    LIBRARIES sh4_um_wine sh4_um_pseh
    IMPORTS advapi32 rpcrt4 userenv shlwapi msvcrt user32 kernel32 ntdll
    RESOURCES ${UMPNPMGR_DIR}/umpnpmgr.rc)

#
# newdev.dll (the Found New Hardware and Update Driver wizards;
# umpnpmgr runs it for a device without a driver)
#
set(NEWDEV_DIR ${WIN32_DIR}/newdev)
add_library(sh4_newdev_objs OBJECT
    ${NEWDEV_DIR}/newdev.c ${NEWDEV_DIR}/stubs.c ${NEWDEV_DIR}/wizard.c)
target_compile_definitions(sh4_newdev_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_newdev_objs PRIVATE ${NEWDEV_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_newdev_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_newdev_objs psdk xdk)

sh4_pe_module(newdev
    DLL
    FILE newdev.dll
    BASE 0x72180000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${NEWDEV_DIR}/newdev.spec
    OBJECTS sh4_newdev_objs
    LIBRARIES sh4_um_wine sh4_um_uuid
    IMPORTS gdi32 comctl32 setupapi advapi32 user32 shell32 shlwapi ole32 msvcrt kernel32 ntdll
    RESOURCES ${NEWDEV_DIR}/newdev.rc)

#
# devmgr.dll (the Device Manager, the device property sheets and the
# Hardware pages). Upstream builds it with RTTI (dynamic_cast between its
# tree nodes) and exceptions, which it does not use: RTTI only, with the
# runtime of boot/sh4/cpprt.
#
set(DEVMGR_DIR ${WIN32_DIR}/devmgr)
sh4_sources_from(DEVMGR_SOURCE ${DEVMGR_DIR}/CMakeLists.txt CXX)
add_library(sh4_devmgr_objs OBJECT ${DEVMGR_SOURCE})
target_compile_definitions(sh4_devmgr_objs PRIVATE UNICODE _UNICODE _ATL_NO_EXCEPTIONS)
target_compile_options(sh4_devmgr_objs PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wno-aligned-new>)
target_include_directories(sh4_devmgr_objs PRIVATE ${DEVMGR_DIR} ${DEVMGR_DIR}/includes
    ${REACTOS_SOURCE_DIR}/sdk/include/reactos/dll ${ATL_DIR} ${CPP_INCLUDE} ${PSEH_INCLUDE})
set_target_properties(sh4_devmgr_objs PROPERTIES SH4_USER_MODE TRUE WITH_CXX_RTTI TRUE)
add_dependencies(sh4_devmgr_objs psdk xdk)

sh4_pe_module(devmgr
    DLL
    FILE devmgr.dll
    BASE 0x7a2d0000
    ENTRY __DllMainCRTStartup
    SUBSYSTEM windows
    SPEC ${DEVMGR_DIR}/devmgr.spec
    OBJECTS sh4_devmgr_objs
    LIBRARIES sh4_um_crtinit sh4_um_cpprt sh4_um_rtti sh4_um_wine sh4_um_uuid sh4_um_pseh
    IMPORTS setupapi advapi32 shell32 newdev user32 gdi32 comctl32 version msvcrt kernel32
            ole32 oleaut32 uxtheme ntdll
    RESOURCES ${DEVMGR_DIR}/devmgr.rc)

#
# iernonce.dll (RunOnceEx: explorer runs "rundll32 iernonce.dll
# RunOnceExProcess" at logon). Upstream builds it with exceptions only for
# the ATL classes it uses, which throw nothing with _ATL_NO_EXCEPTIONS (as
# devmgr): no C++ exception runtime needed.
#
set(IERNONCE_DIR ${WIN32_DIR}/iernonce)
add_library(sh4_iernonce_objs OBJECT
    ${IERNONCE_DIR}/dialog.cpp ${IERNONCE_DIR}/iernonce.cpp ${IERNONCE_DIR}/registry.cpp
    iernonce_sh4.c)
target_compile_definitions(sh4_iernonce_objs PRIVATE UNICODE _UNICODE _ATL_NO_EXCEPTIONS)
target_include_directories(sh4_iernonce_objs PRIVATE ${IERNONCE_DIR} ${IERNONCE_DIR}/include
    ${ATL_DIR} ${CPP_INCLUDE} ${PSEH_INCLUDE})
set_target_properties(sh4_iernonce_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_iernonce_objs psdk xdk)

sh4_pe_module(iernonce
    DLL
    FILE iernonce.dll
    BASE 0x74d10000
    ENTRY __DllMainCRTStartup
    SUBSYSTEM windows
    SPEC ${IERNONCE_DIR}/iernonce.spec
    OBJECTS sh4_iernonce_objs
    LIBRARIES sh4_um_crtinit sh4_um_cpprt sh4_um_wine sh4_um_uuid sh4_um_pseh
    IMPORTS advapi32 msvcrt gdi32 ole32 shell32 shlwapi kernel32 user32 ntdll
    RESOURCES ${IERNONCE_DIR}/iernonce.rc)

#
# The programs: sh4_system_program(<name> <directory> <entry> SOURCES ...
# [DEFINITIONS ...] [LIBRARIES ...] IMPORTS ... [DELAY_IMPORTS ...]
# [SUBSYSTEM <subsystem>] RC <.rc file>), the startup of boot/sh4/cpprt
#
function(sh4_system_program NAME DIR ENTRY)
    cmake_parse_arguments(P "" "SUBSYSTEM;RC" "SOURCES;DEFINITIONS;LIBRARIES;IMPORTS;DELAY_IMPORTS"
                          ${ARGN})
    add_library(sh4_${NAME}_objs OBJECT ${P_SOURCES})
    target_compile_definitions(sh4_${NAME}_objs PRIVATE UNICODE _UNICODE ${P_DEFINITIONS})
    target_include_directories(sh4_${NAME}_objs PRIVATE ${DIR} ${PSEH_INCLUDE})
    set_target_properties(sh4_${NAME}_objs PROPERTIES SH4_USER_MODE TRUE)
    add_dependencies(sh4_${NAME}_objs psdk xdk)
    if(NOT P_SUBSYSTEM)
        set(P_SUBSYSTEM windows)
    endif()
    if(P_DELAY_IMPORTS)
        set(_delay DELAY_IMPORTS ${P_DELAY_IMPORTS})
    endif()
    sh4_pe_module(${NAME}
        FILE ${NAME}.exe
        BASE 0x01000000
        ENTRY ${ENTRY}
        SUBSYSTEM ${P_SUBSYSTEM}
        OBJECTS sh4_${NAME}_objs
        LIBRARIES sh4_um_crtinit ${P_LIBRARIES}
        IMPORTS ${P_IMPORTS}
        ${_delay}
        RESOURCES ${P_RC})
endfunction()

# devmgmt.exe: the Device Manager window (devmgr, DeviceManager_ExecuteW)
set(DEVMGMT_DIR ${APPS_DIR}/mscutils/devmgmt)
sh4_system_program(devmgmt ${DEVMGMT_DIR} _wWinMainCRTStartup
    SOURCES ${DEVMGMT_DIR}/devmgmt.c
    IMPORTS devmgr msvcrt kernel32
    RC ${DEVMGMT_DIR}/devmgmt.rc)
target_include_directories(sh4_devmgmt_objs PRIVATE ${DEVMGR_INCLUDE})

# servman.exe: Services
set(SERVMAN_DIR ${APPS_DIR}/mscutils/servman)
sh4_sources_from(SERVMAN_SOURCE ${SERVMAN_DIR}/CMakeLists.txt)
sh4_system_program(servman ${SERVMAN_DIR} _wWinMainCRTStartup
    SOURCES ${SERVMAN_SOURCE}
    IMPORTS user32 gdi32 advapi32 version comctl32 shell32 comdlg32 msvcrt kernel32 ntdll
    RC ${SERVMAN_DIR}/servman.rc)

# eventvwr.exe: Event Viewer (the logs of the eventlog service)
set(EVENTVWR_DIR ${APPS_DIR}/mscutils/eventvwr)
sh4_sources_from(EVENTVWR_SOURCE ${EVENTVWR_DIR}/CMakeLists.txt)
sh4_system_program(eventvwr ${EVENTVWR_DIR} _wWinMainCRTStartup
    SOURCES ${EVENTVWR_SOURCE}
    LIBRARIES sh4_um_pseh
    IMPORTS user32 gdi32 comctl32 comdlg32 advapi32 shell32 shlwapi msvcrt kernel32 ntdll
    RC ${EVENTVWR_DIR}/eventvwr.rc)

# msconfig.exe: System Configuration (services and startup programs)
set(MSCONFIG_DIR ${APPS_DIR}/msconfig)
sh4_sources_from(MSCONFIG_SOURCE ${MSCONFIG_DIR}/CMakeLists.txt)
sh4_system_program(msconfig ${MSCONFIG_DIR} _wWinMainCRTStartup
    SOURCES ${MSCONFIG_SOURCE}
    IMPORTS user32 advapi32 version comctl32 shell32 shlwapi msvcrt kernel32
    RC ${MSCONFIG_DIR}/msconfig.rc)

# runonce.exe: the RunOnce programs of HKLM
set(RUNONCE_DIR ${REACTOS_SOURCE_DIR}/base/system/runonce)
sh4_system_program(runonce ${RUNONCE_DIR} _wWinMainCRTStartup
    SOURCES ${RUNONCE_DIR}/runonce.c
    IMPORTS advapi32 user32 msvcrt kernel32 ntdll
    RC ${RUNONCE_DIR}/runonce.rc)

#
# The Control Panel applets
#

# powercfg.cpl: Power Options (power schemes; no battery, no hibernation)
set(POWERCFG_DIR ${CPL_DIR}/powercfg)
sh4_sources_from(POWERCFG_SOURCE ${POWERCFG_DIR}/CMakeLists.txt)
add_library(sh4_powercfg_objs OBJECT ${POWERCFG_SOURCE})
target_compile_definitions(sh4_powercfg_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_powercfg_objs PRIVATE ${POWERCFG_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_powercfg_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_powercfg_objs psdk xdk)

sh4_pe_module(powercfg
    DLL
    FILE powercfg.cpl
    BASE 0x71bc0000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${POWERCFG_DIR}/powercfg.spec
    OBJECTS sh4_powercfg_objs
    IMPORTS shlwapi user32 powrprof comctl32 shell32 advapi32 msvcrt setupapi kernel32 ntdll
    RESOURCES ${POWERCFG_DIR}/powercfg.rc)

# hdwwiz.cpl: Add Hardware
set(HDWWIZ_DIR ${CPL_DIR}/hdwwiz)
add_library(sh4_hdwwiz_objs OBJECT ${HDWWIZ_DIR}/hdwwiz.c)
target_compile_definitions(sh4_hdwwiz_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_hdwwiz_objs PRIVATE ${HDWWIZ_DIR} ${DEVMGR_INCLUDE} ${PSEH_INCLUDE})
set_target_properties(sh4_hdwwiz_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_hdwwiz_objs psdk xdk)

sh4_pe_module(hdwwiz
    DLL
    FILE hdwwiz.cpl
    BASE 0x75030000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${HDWWIZ_DIR}/hdwwiz.spec
    OBJECTS sh4_hdwwiz_objs
    LIBRARIES sh4_um_wine
    IMPORTS setupapi advapi32 comctl32 rpcrt4 user32 gdi32 devmgr msvcrt kernel32 ntdll
    RESOURCES ${HDWWIZ_DIR}/hdwwiz.rc)
