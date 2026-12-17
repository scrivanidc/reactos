#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the security and service processes: lsass (lsasrv,
#              samsrv, msv1_0), services.exe, rpcss and eventlog
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# The unchanged sources, definitions and imports of the upstream
# CMakeLists.txt files (ROADMAP-SH4.md stage 4). The RPC server stubs are
# made by widl for i386, as the client ones (boot/sh4/com): rpcrt4's
# call_server_func passes the i386 argument block to the SH-4 server
# routines. dcwin32 starts lsass and services.exe as winlogon does; the
# service control manager starts rpcss and eventlog. The image bases are
# those of sdk/cmake/baseaddress.cmake; programs load at 0x01000000.
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

set(WIN32_DIR ${REACTOS_SOURCE_DIR}/dll/win32)
set(PSEH_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/lib/pseh/include)
set(IDL_DIR ${REACTOS_SOURCE_DIR}/sdk/include/reactos/idl)
set(SUBSYS_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/reactos/subsys)
set(WINE_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/wine)
set(WINE_BINARY_INCLUDE ${REACTOS_BINARY_DIR}/sdk/include/wine)
include_directories(${IDL_DIR})   # widl takes the directory's include paths

add_rpc_files(server ${IDL_DIR}/sam.idl ${IDL_DIR}/dssetup.idl ${IDL_DIR}/lsa.idl
    ${IDL_DIR}/svcctl.idl ${IDL_DIR}/eventlogrpc.idl
    ${WINE_INCLUDE}/epm.idl ${WINE_INCLUDE}/irot.idl ${WINE_INCLUDE}/irpcss.idl)
set(GEN ${CMAKE_CURRENT_BINARY_DIR})

#
# samsrv.dll (the Security Accounts Manager: the SAM hive's users and
# groups)
#
set(SAMSRV_DIR ${WIN32_DIR}/samsrv)
sh4_sources_from(SAMSRV_SOURCE ${SAMSRV_DIR}/CMakeLists.txt)
add_library(sh4_samsrv_objs OBJECT ${SAMSRV_SOURCE} ${GEN}/sam_s.c)
target_compile_definitions(sh4_samsrv_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_samsrv_objs PRIVATE ${SAMSRV_DIR} ${GEN} ${PSEH_INCLUDE})
set_target_properties(sh4_samsrv_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_samsrv_objs psdk xdk)

sh4_pe_module(samsrv
    DLL
    FILE samsrv.dll
    BASE 0x714b0000
    ENTRY 0
    SUBSYSTEM console
    SPEC ${SAMSRV_DIR}/samsrv.spec
    OBJECTS sh4_samsrv_objs
    LIBRARIES sh4_um_wine sh4_um_pseh
    IMPORTS rpcrt4 advapi32 msvcrt kernel32 ntdll
    RESOURCES ${SAMSRV_DIR}/samsrv.rc)

#
# lsasrv.dll (the Local Security Authority: policy, logon sessions,
# authentication packages)
#
set(LSASRV_DIR ${WIN32_DIR}/lsasrv)
sh4_sources_from(LSASRV_SOURCE ${LSASRV_DIR}/CMakeLists.txt)
add_library(sh4_lsasrv_objs OBJECT ${LSASRV_SOURCE} ${GEN}/dssetup_s.c ${GEN}/lsa_s.c)
target_compile_definitions(sh4_lsasrv_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_lsasrv_objs PRIVATE ${LSASRV_DIR} ${GEN} ${SUBSYS_INCLUDE}/lsass
    ${PSEH_INCLUDE})
set_target_properties(sh4_lsasrv_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_lsasrv_objs psdk xdk)

sh4_pe_module(lsasrv
    DLL
    FILE lsasrv.dll
    BASE 0x73f40000
    ENTRY 0
    SUBSYSTEM console
    SPEC ${LSASRV_DIR}/lsasrv.spec
    OBJECTS sh4_lsasrv_objs
    LIBRARIES sh4_um_wine sh4_um_pseh
    IMPORTS samsrv rpcrt4 msvcrt kernel32 advapi32 ntdll
    RESOURCES ${LSASRV_DIR}/lsasrv.rc)

#
# msv1_0.dll (the MSV1_0 authentication package: local logons against
# the SAM; lsasrv fails to start without its registered packages)
#
set(MSV1_0_DIR ${WIN32_DIR}/msv1_0)
sh4_sources_from(MSV1_0_SOURCE ${MSV1_0_DIR}/CMakeLists.txt)
add_library(sh4_msv1_0_objs OBJECT ${MSV1_0_SOURCE})
target_compile_definitions(sh4_msv1_0_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_msv1_0_objs PRIVATE ${MSV1_0_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_msv1_0_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_msv1_0_objs psdk xdk)

sh4_pe_module(msv1_0
    DLL
    FILE msv1_0.dll
    BASE 0x72e60000
    ENTRY 0
    SUBSYSTEM console
    SPEC ${MSV1_0_DIR}/msv1_0.spec
    OBJECTS sh4_msv1_0_objs
    LIBRARIES sh4_um_wine sh4_um_pseh
    IMPORTS advapi32 kernel32 ntdll
    DELAY_IMPORTS samsrv lsasrv
    RESOURCES ${MSV1_0_DIR}/msv1_0.rc)

#
# lsass.exe
#
set(LSASS_DIR ${REACTOS_SOURCE_DIR}/base/system/lsass)
add_library(sh4_lsass_objs OBJECT ${LSASS_DIR}/lsass.c)
target_compile_definitions(sh4_lsass_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_lsass_objs PRIVATE ${SUBSYS_INCLUDE} ${PSEH_INCLUDE})
set_target_properties(sh4_lsass_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_lsass_objs psdk xdk)

sh4_pe_module(lsass
    FILE lsass.exe
    BASE 0x01000000
    ENTRY _wWinMainCRTStartup
    SUBSYSTEM windows
    OBJECTS sh4_lsass_objs
    LIBRARIES sh4_um_crtinit
    IMPORTS advapi32 lsasrv samsrv msvcrt kernel32 ntdll
    RESOURCES ${LSASS_DIR}/lsass.rc)

#
# services.exe (the service control manager)
#
set(SERVICES_DIR ${REACTOS_SOURCE_DIR}/base/system/services)
sh4_sources_from(SERVICES_SOURCE ${SERVICES_DIR}/CMakeLists.txt)
add_library(sh4_services_objs OBJECT ${SERVICES_SOURCE} ${GEN}/svcctl_s.c)
target_compile_definitions(sh4_services_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_services_objs PRIVATE ${SERVICES_DIR} ${GEN} ${SUBSYS_INCLUDE}
    ${PSEH_INCLUDE})
set_target_properties(sh4_services_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_services_objs psdk xdk)

sh4_pe_module(services
    FILE services.exe
    BASE 0x01000000
    ENTRY _wWinMainCRTStartup
    SUBSYSTEM windows
    OBJECTS sh4_services_objs
    LIBRARIES sh4_um_crtinit sh4_um_pseh
    IMPORTS userenv user32 advapi32 advapi32_vista rpcrt4 msvcrt kernel32 ntdll
    RESOURCES ${SERVICES_DIR}/services.rc)

#
# rpcss.exe (the RPC endpoint mapper, the running object table and COM's
# local server activation)
#
set(RPCSS_DIR ${REACTOS_SOURCE_DIR}/base/services/rpcss)
sh4_sources_from(RPCSS_SOURCE ${RPCSS_DIR}/CMakeLists.txt)
add_library(sh4_rpcss_objs OBJECT ${RPCSS_SOURCE} ${GEN}/epm_s.c ${GEN}/irot_s.c
    ${GEN}/irpcss_s.c)
target_compile_definitions(sh4_rpcss_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_rpcss_objs PRIVATE ${RPCSS_DIR} ${GEN} ${WINE_BINARY_INCLUDE}
    ${PSEH_INCLUDE})
set_target_properties(sh4_rpcss_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_rpcss_objs psdk xdk)

sh4_pe_module(rpcss
    FILE rpcss.exe
    BASE 0x01000000
    ENTRY _wmainCRTStartup
    SUBSYSTEM console
    OBJECTS sh4_rpcss_objs sh4_um_wmaincrt
    LIBRARIES sh4_um_wine sh4_um_pseh
    IMPORTS advapi32 rpcrt4 msvcrt kernel32 ntdll
    RESOURCES ${RPCSS_DIR}/rpcss.rc)

#
# eventlog.exe (the event log service), with evtlib (the log files in
# System32\Config)
#
set(EVENTLOG_DIR ${REACTOS_SOURCE_DIR}/base/services/eventlog)
set(EVTLIB_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/evtlib)
sh4_sources_from(EVENTLOG_SOURCE ${EVENTLOG_DIR}/CMakeLists.txt)
add_library(sh4_eventlog_objs OBJECT ${EVENTLOG_SOURCE} ${GEN}/eventlogrpc_s.c
    ${EVTLIB_DIR}/evtlib.c)
target_compile_definitions(sh4_eventlog_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_eventlog_objs PRIVATE ${EVENTLOG_DIR} ${EVTLIB_DIR} ${GEN}
    ${SUBSYS_INCLUDE} ${PSEH_INCLUDE})
set_target_properties(sh4_eventlog_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_eventlog_objs psdk xdk)

sh4_pe_module(eventlog
    FILE eventlog.exe
    BASE 0x01000000
    ENTRY _wmainCRTStartup
    SUBSYSTEM console
    OBJECTS sh4_eventlog_objs sh4_um_wmaincrt
    LIBRARIES sh4_um_pseh
    IMPORTS advapi32 rpcrt4 msvcrt kernel32 ntdll
    RESOURCES ${EVENTLOG_DIR}/eventlog.rc)
