#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the network (ROADMAP-SH4.md stage 7): NDIS, the
#              Broadband Adapter driver, TCP/IP, AFD, Winsock, DHCP, DNS
#              and the command-line tools
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# The unchanged sources, definitions and imports of the upstream
# CMakeLists.txt files, except dcbba.sys, the driver of the Dreamcast's
# Broadband Adapter (an RTL8139C behind the GAPS PCI bridge on the G2
# bus), which takes the place of rtl8139.sys. The kernel loads ndis.sys as
# an import of dcbba.sys (its DllInitialize sets it up; no Ndis service).
# The registry of the network (services, binding, the Winsock catalog) is
# dcnet.inf, which dcwin32 applies once. The RPC stubs are made by widl
# for i386, as those of boot/sh4/services and boot/sh4/com.
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

set(NET_DIR ${REACTOS_SOURCE_DIR}/drivers/network)
set(WIN32_DIR ${REACTOS_SOURCE_DIR}/dll/win32)
set(PSEH_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/lib/pseh/include)
set(IDL_DIR ${REACTOS_SOURCE_DIR}/sdk/include/reactos/idl)
set(WINSOCK_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/reactos/winsock)
set(DRIVERS_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/reactos/drivers)
set(WINE_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/wine)
set(WINE_BINARY_INCLUDE ${REACTOS_BINARY_DIR}/sdk/include/wine)
set(CONUTILS_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/conutils)
include_directories(${IDL_DIR})   # widl takes the directory's include paths
# The kernel's exported variables, read through the import address table
# (SHELL: keeps CMake from merging the -include flags of a target)
set(SH4_KDATA_INCLUDE "SHELL:-include ${REACTOS_SOURCE_DIR}/sdk/include/reactos/sh4/sh4kdata.h")

add_rpc_files(client ${IDL_DIR}/dnsrslvr.idl)
add_rpc_files(server ${IDL_DIR}/dnsrslvr.idl)
add_rpc_file(client ${IDL_DIR}/dhcpcsvc.idl PREFIX_CLIENT Client_ PREFIX_SERVER Server_)
add_rpc_file(server ${IDL_DIR}/dhcpcsvc.idl PREFIX_CLIENT Client_ PREFIX_SERVER Server_)
set(GEN ${CMAKE_CURRENT_BINARY_DIR})

#
# Kernel mode
#

# ndis.sys (the NDIS wrapper)
set(NDIS_DIR ${NET_DIR}/ndis)
sh4_sources_from(NDIS_SOURCE ${NDIS_DIR}/CMakeLists.txt)
add_library(sh4_ndis_objs OBJECT ${NDIS_SOURCE})
target_compile_options(sh4_ndis_objs PRIVATE ${SH4_KERNEL_OPTIONS} ${SH4_KDATA_INCLUDE})
target_compile_definitions(sh4_ndis_objs PRIVATE NDIS_WRAPPER NDIS51 NDIS51_MINIPORT
    NDIS_MINIPORT_DRIVER NDIS_LEGACY_DRIVER=1 NDIS_LEGACY_MINIPORT=1 NDIS_LEGACY_PROTOCOL=1)
target_include_directories(sh4_ndis_objs BEFORE PRIVATE ${NDIS_DIR}/include)
add_dependencies(sh4_ndis_objs xdk psdk)

sh4_pe_module(ndis
    KERNEL
    FILE ndis.sys
    BASE 0x00010000
    ENTRY _DriverEntry
    SUBSYSTEM native
    SPEC ${NDIS_DIR}/ndis.spec
    OBJECTS sh4_ndis_objs
    IMPORTS ntoskrnl hal
    RESOURCES ${NDIS_DIR}/ndis.rc)

# dcbba.sys (the Broadband Adapter, an NDIS 5 miniport)
add_library(sh4_dcbba_objs OBJECT ${NET_DIR}/dd/dcbba/dcbba.c)
target_compile_options(sh4_dcbba_objs PRIVATE ${SH4_KERNEL_OPTIONS} ${SH4_KDATA_INCLUDE})
target_compile_definitions(sh4_dcbba_objs PRIVATE NDIS50_MINIPORT NDIS_MINIPORT_DRIVER
    NDIS_LEGACY_MINIPORT=1)
add_dependencies(sh4_dcbba_objs xdk psdk)

sh4_pe_module(dcbba
    KERNEL
    FILE dcbba.sys
    BASE 0x00010000
    ENTRY _DriverEntry
    SUBSYSTEM native
    OBJECTS sh4_dcbba_objs
    IMPORTS ndis ntoskrnl hal)

# tcpip.sys (lwIP inside, as upstream: its library goes in as an archive,
# so only the members the driver needs are linked)
set(TCPIP_DIR ${NET_DIR}/tcpip)
set(LWIP_DIR ${TCPIP_DIR}/lwip)
set(LWIP_INCLUDE_DIRS ${LWIP_DIR}/src/include ${TCPIP_DIR}/include/lwip)
include(${LWIP_DIR}/src/Filelists.cmake)
add_library(sh4_lwip_objs OBJECT ${lwipnoapps_SRCS})
target_compile_options(sh4_lwip_objs PRIVATE ${SH4_KERNEL_OPTIONS} ${SH4_KDATA_INCLUDE})
target_include_directories(sh4_lwip_objs PRIVATE ${LWIP_INCLUDE_DIRS})
add_dependencies(sh4_lwip_objs xdk psdk)

# The sources' "precomp.h" finds lwIP's first: upstream's add_pch includes
# the right one in each file, as -include does here
sh4_sources_from(TCPIP_IP_SOURCE ${TCPIP_DIR}/ip/CMakeLists.txt)
add_library(sh4_tcpip_ip_objs OBJECT ${TCPIP_IP_SOURCE})
target_compile_options(sh4_tcpip_ip_objs PRIVATE ${SH4_KERNEL_OPTIONS} ${SH4_KDATA_INCLUDE}
    "SHELL:-include ${TCPIP_DIR}/ip/precomp.h")
target_compile_definitions(sh4_tcpip_ip_objs PRIVATE NDIS40 _NTDRIVER_)
target_include_directories(sh4_tcpip_ip_objs BEFORE PRIVATE ${LWIP_INCLUDE_DIRS}
    ${TCPIP_DIR}/include ${TCPIP_DIR}/ip ${PSEH_INCLUDE})
add_dependencies(sh4_tcpip_ip_objs xdk psdk)

sh4_sources_from(TCPIP_SOURCE ${TCPIP_DIR}/CMakeLists.txt EXCLUDE chew/workqueue.c)
add_library(sh4_tcpip_chew_objs OBJECT ${TCPIP_DIR}/chew/workqueue.c)
target_compile_options(sh4_tcpip_chew_objs PRIVATE ${SH4_KERNEL_OPTIONS} ${SH4_KDATA_INCLUDE})
add_dependencies(sh4_tcpip_chew_objs xdk psdk)

add_library(sh4_tcpip_objs OBJECT ${TCPIP_SOURCE})
target_compile_options(sh4_tcpip_objs PRIVATE ${SH4_KERNEL_OPTIONS} ${SH4_KDATA_INCLUDE}
    "SHELL:-include ${TCPIP_DIR}/include/precomp.h")
target_compile_definitions(sh4_tcpip_objs PRIVATE NDIS40 _NTDRIVER_)
target_include_directories(sh4_tcpip_objs BEFORE PRIVATE ${LWIP_INCLUDE_DIRS}
    ${TCPIP_DIR}/include ${PSEH_INCLUDE})
add_dependencies(sh4_tcpip_objs xdk psdk)

sh4_pe_module(tcpip
    KERNEL
    FILE tcpip.sys
    BASE 0x00010000
    ENTRY _DriverEntry
    SUBSYSTEM native
    SPEC ${TCPIP_DIR}/tcpip.spec
    OBJECTS sh4_tcpip_objs sh4_tcpip_ip_objs sh4_tcpip_chew_objs
    LIBRARIES sh4_lwip_objs
    ARCHIVES pseh
    IMPORTS ndis ntoskrnl hal
    RESOURCES ${TCPIP_DIR}/tcpip.rc)

# afd.sys (the ancillary function driver: the sockets of msafd.dll)
set(AFD_DIR ${NET_DIR}/afd)
sh4_sources_from(AFD_SOURCE ${AFD_DIR}/CMakeLists.txt)
add_library(sh4_afd_objs OBJECT ${AFD_SOURCE})
target_compile_options(sh4_afd_objs PRIVATE ${SH4_KERNEL_OPTIONS} ${SH4_KDATA_INCLUDE})
target_include_directories(sh4_afd_objs BEFORE PRIVATE ${AFD_DIR}/include
    ${NET_DIR}/tdihelpers/include ${DRIVERS_INCLUDE} ${PSEH_INCLUDE})
add_dependencies(sh4_afd_objs xdk psdk)

sh4_pe_module(afd
    KERNEL
    FILE afd.sys
    BASE 0x00010000
    ENTRY _DriverEntry
    SUBSYSTEM native
    OBJECTS sh4_afd_objs
    ARCHIVES pseh
    IMPORTS ntoskrnl hal
    RESOURCES ${AFD_DIR}/afd.rc)

#
# User mode
#

# The DLLs that import from each other (ws2_32 and iphlpapi: boot/sh4/com)
sh4_pe_declare_import(ws2help ws2help.dll ${WIN32_DIR}/ws2help/ws2help.spec)
sh4_pe_declare_import(dhcpcsvc dhcpcsvc.dll ${REACTOS_SOURCE_DIR}/base/services/dhcpcsvc/dhcpcsvc.spec)
sh4_pe_declare_import(dnsapi dnsapi.dll ${WIN32_DIR}/dnsapi/dnsapi.spec)

# tdilib (wshtcpip, iphlpapi) and adns (dnsapi)
set(TDILIB_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/tdilib)
sh4_sources_from(TDILIB_SOURCE ${TDILIB_DIR}/CMakeLists.txt)
add_library(sh4_um_tdilib OBJECT ${TDILIB_SOURCE})
target_include_directories(sh4_um_tdilib PRIVATE ${TDILIB_DIR} ${WIN32_DIR}/iphlpapi)
set_target_properties(sh4_um_tdilib PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_tdilib psdk xdk)

set(ADNS_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/3rdparty/adns)
sh4_sources_from(ADNS_SOURCE ${ADNS_DIR}/CMakeLists.txt)
add_library(sh4_um_adns OBJECT ${ADNS_SOURCE})
target_compile_definitions(sh4_um_adns PRIVATE _DLL __USE_CRTIMP ADNS_JGAA_WIN32
    _CRT_NO_POSIX_ERROR_CODES)
target_compile_options(sh4_um_adns PRIVATE -Wno-unused-but-set-variable)
target_include_directories(sh4_um_adns PRIVATE ${ADNS_DIR}/src ${ADNS_DIR}/adns_win32)
set_target_properties(sh4_um_adns PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_adns psdk xdk)

# ws2_32.dll (Winsock 2)
set(WS2_32_DIR ${WIN32_DIR}/ws2_32)
sh4_sources_from(WS2_32_SOURCE ${WS2_32_DIR}/CMakeLists.txt)
add_library(sh4_ws2_32_objs OBJECT ${WS2_32_SOURCE})
target_compile_definitions(sh4_ws2_32_objs PRIVATE LE)
target_include_directories(sh4_ws2_32_objs PRIVATE ${WS2_32_DIR}/inc ${WINSOCK_INCLUDE}
    ${PSEH_INCLUDE})
set_target_properties(sh4_ws2_32_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_ws2_32_objs psdk xdk)

sh4_pe_module(ws2_32
    DLL
    FILE ws2_32.dll
    BASE 0x71ab0000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${WS2_32_DIR}/ws2_32.spec
    OBJECTS sh4_ws2_32_objs
    LIBRARIES sh4_um_wine sh4_um_pseh
    IMPORTS user32 advapi32 ws2help msvcrt kernel32 ntdll
    RESOURCES ${WS2_32_DIR}/ws2_32.rc)

# ws2help.dll (Winsock 2 helpers: handle tables, APCs)
set(WS2HELP_DIR ${WIN32_DIR}/ws2help)
sh4_sources_from(WS2HELP_SOURCE ${WS2HELP_DIR}/CMakeLists.txt)
add_library(sh4_ws2help_objs OBJECT ${WS2HELP_SOURCE})
target_include_directories(sh4_ws2help_objs PRIVATE ${WS2HELP_DIR} ${WINSOCK_INCLUDE})
set_target_properties(sh4_ws2help_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_ws2help_objs psdk xdk)

sh4_pe_module(ws2help
    DLL
    FILE ws2help.dll
    BASE 0x71aa0000
    ENTRY _Ws2HelpDllMain
    SUBSYSTEM console
    SPEC ${WS2HELP_DIR}/ws2help.spec
    OBJECTS sh4_ws2help_objs
    LIBRARIES sh4_um_wine
    IMPORTS advapi32 ws2_32 msvcrt kernel32 ntdll
    RESOURCES ${WS2HELP_DIR}/ws2help.rc)

# msafd.dll (the Winsock provider over afd.sys)
set(MSAFD_DIR ${WIN32_DIR}/msafd)
sh4_sources_from(MSAFD_SOURCE ${MSAFD_DIR}/CMakeLists.txt)
add_library(sh4_msafd_objs OBJECT ${MSAFD_SOURCE})
target_compile_definitions(sh4_msafd_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_msafd_objs PRIVATE ${MSAFD_DIR} ${DRIVERS_INCLUDE})
set_target_properties(sh4_msafd_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_msafd_objs psdk xdk)

sh4_pe_module(msafd
    DLL
    FILE msafd.dll
    BASE 0x74fd0000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${MSAFD_DIR}/msafd.spec
    OBJECTS sh4_msafd_objs
    LIBRARIES sh4_um_wine sh4_um_pseh
    IMPORTS advapi32 ws2_32 msvcrt kernel32 ntdll
    RESOURCES ${MSAFD_DIR}/msafd.rc)

# wshtcpip.dll (the TCP/IP helper of msafd: socket triples, addresses)
set(WSHTCPIP_DIR ${WIN32_DIR}/wshtcpip)
add_library(sh4_wshtcpip_objs OBJECT ${WSHTCPIP_DIR}/iflist.c ${WSHTCPIP_DIR}/wshtcpip.c)
target_compile_definitions(sh4_wshtcpip_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_wshtcpip_objs PRIVATE ${WSHTCPIP_DIR} ${TDILIB_DIR})
set_target_properties(sh4_wshtcpip_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_wshtcpip_objs psdk xdk)

sh4_pe_module(wshtcpip
    DLL
    FILE wshtcpip.dll
    BASE 0x75360000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${WSHTCPIP_DIR}/wshtcpip.spec
    OBJECTS sh4_wshtcpip_objs
    LIBRARIES sh4_um_tdilib sh4_um_wine
    IMPORTS ws2_32 msvcrt kernel32 ntdll
    RESOURCES ${WSHTCPIP_DIR}/wshtcpip.rc)

# dhcpcsvc.dll (the DHCP client: the service, in svchost -k netsvcs, and
# the API that ipconfig calls)
set(DHCPCSVC_DIR ${REACTOS_SOURCE_DIR}/base/services/dhcpcsvc)
sh4_sources_from(DHCPCSVC_SOURCE ${DHCPCSVC_DIR}/CMakeLists.txt)
add_library(sh4_dhcpcsvc_objs OBJECT ${DHCPCSVC_SOURCE} ${GEN}/dhcpcsvc_c.c
    ${GEN}/dhcpcsvc_s.c)
target_include_directories(sh4_dhcpcsvc_objs PRIVATE ${DHCPCSVC_DIR}/include ${GEN}
    ${PSEH_INCLUDE})
set_target_properties(sh4_dhcpcsvc_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_dhcpcsvc_objs psdk xdk)

sh4_pe_module(dhcpcsvc
    DLL
    FILE dhcpcsvc.dll
    BASE 0x7d6f0000
    ENTRY _DllMain
    SUBSYSTEM console
    OLDNAMES
    SPEC ${DHCPCSVC_DIR}/dhcpcsvc.spec
    OBJECTS sh4_dhcpcsvc_objs
    LIBRARIES sh4_um_wine sh4_um_pseh
    IMPORTS ws2_32 rpcrt4 iphlpapi advapi32 msvcrt kernel32 ntdll
    RESOURCES ${DHCPCSVC_DIR}/dhcpcsvc.rc)

# iphlpapi.dll (the IP helper: adapters, addresses, routes, ICMP echo)
set(IPHLPAPI_DIR ${WIN32_DIR}/iphlpapi)
sh4_sources_from(IPHLPAPI_SOURCE ${IPHLPAPI_DIR}/CMakeLists.txt)
add_library(sh4_iphlpapi_objs OBJECT ${IPHLPAPI_SOURCE} ${IPHLPAPI_DIR}/iphlpapi_fakestubs.c)
target_compile_definitions(sh4_iphlpapi_objs PRIVATE UNICODE _UNICODE GetAdaptersAddressesV2
    _CRT_NO_POSIX_ERROR_CODES)
target_include_directories(sh4_iphlpapi_objs PRIVATE ${IPHLPAPI_DIR} ${TDILIB_DIR}
    ${WINE_INCLUDE})
set_target_properties(sh4_iphlpapi_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_iphlpapi_objs psdk xdk)

sh4_pe_module(iphlpapi
    DLL
    FILE iphlpapi.dll
    BASE 0x76d60000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${IPHLPAPI_DIR}/iphlpapi.spec
    OBJECTS sh4_iphlpapi_objs
    LIBRARIES sh4_um_tdilib sh4_um_wine
    IMPORTS dhcpcsvc advapi32 psapi ws2_32 msvcrt kernel32 ntdll
    RESOURCES ${IPHLPAPI_DIR}/iphlpapi.rc)

# dnsapi.dll (DNS queries, through the DnsCache service or adns)
set(DNSAPI_DIR ${WIN32_DIR}/dnsapi)
sh4_sources_from(DNSAPI_SOURCE ${DNSAPI_DIR}/CMakeLists.txt)
add_library(sh4_dnsapi_objs OBJECT ${DNSAPI_SOURCE} ${GEN}/dnsrslvr_c.c)
target_compile_definitions(sh4_dnsapi_objs PRIVATE ADNS_JGAA_WIN32 _CRT_NO_POSIX_ERROR_CODES)
target_include_directories(sh4_dnsapi_objs PRIVATE ${DNSAPI_DIR} ${DNSAPI_DIR}/include ${GEN}
    ${ADNS_DIR}/src ${ADNS_DIR}/adns_win32 ${PSEH_INCLUDE})
set_target_properties(sh4_dnsapi_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_dnsapi_objs psdk xdk)

sh4_pe_module(dnsapi
    DLL
    FILE dnsapi.dll
    BASE 0x76f20000
    ENTRY 0
    SUBSYSTEM console
    SPEC ${DNSAPI_DIR}/dnsapi.spec
    OBJECTS sh4_dnsapi_objs
    LIBRARIES sh4_um_adns sh4_um_wine sh4_um_pseh
    IMPORTS advapi32 rpcrt4 user32 ws2_32 iphlpapi msvcrt kernel32 ntdll
    RESOURCES ${DNSAPI_DIR}/dnsapi.rc)

# mswsock.dll (Microsoft's Winsock extensions, the name space provider)
set(MSWSOCK_DIR ${WIN32_DIR}/mswsock)
sh4_sources_from(MSWSOCK_SOURCE ${MSWSOCK_DIR}/CMakeLists.txt)
add_library(sh4_mswsock_objs OBJECT ${MSWSOCK_SOURCE})
target_compile_definitions(sh4_mswsock_objs PRIVATE LE UNICODE _UNICODE)
target_include_directories(sh4_mswsock_objs PRIVATE ${MSWSOCK_DIR} ${WINSOCK_INCLUDE})
set_target_properties(sh4_mswsock_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_mswsock_objs psdk xdk)

sh4_pe_module(mswsock
    DLL
    FILE mswsock.dll
    BASE 0x71a50000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${MSWSOCK_DIR}/mswsock.spec
    OBJECTS sh4_mswsock_objs
    LIBRARIES sh4_um_wine sh4_um_pseh
    IMPORTS ws2_32 advapi32 dnsapi msvcrt kernel32 ntdll
    RESOURCES ${MSWSOCK_DIR}/mswsock.rc)

# dnsrslvr.dll (the DnsCache service, in svchost -k netsvcs)
set(DNSRSLVR_DIR ${REACTOS_SOURCE_DIR}/base/services/dnsrslvr)
sh4_sources_from(DNSRSLVR_SOURCE ${DNSRSLVR_DIR}/CMakeLists.txt)
add_library(sh4_dnsrslvr_objs OBJECT ${DNSRSLVR_SOURCE} ${GEN}/dnsrslvr_s.c)
target_compile_definitions(sh4_dnsrslvr_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_dnsrslvr_objs PRIVATE ${DNSRSLVR_DIR} ${GEN} ${PSEH_INCLUDE})
set_target_properties(sh4_dnsrslvr_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_dnsrslvr_objs psdk xdk)

sh4_pe_module(dnsrslvr
    DLL
    FILE dnsrslvr.dll
    BASE 0x76fa0000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${DNSRSLVR_DIR}/dnsrslvr.spec
    OBJECTS sh4_dnsrslvr_objs
    LIBRARIES sh4_um_wine sh4_um_pseh
    IMPORTS advapi32 rpcrt4 dnsapi iphlpapi msvcrt kernel32 ntdll
    RESOURCES ${DNSRSLVR_DIR}/dnsrslvr.rc)

# wsock32.dll (Winsock 1.1, forwarded to ws2_32 and mswsock)
set(WSOCK32_DIR ${WIN32_DIR}/wsock32)
add_library(sh4_wsock32_objs OBJECT ${WSOCK32_DIR}/stubs.c)
target_compile_definitions(sh4_wsock32_objs PRIVATE UNICODE _UNICODE)
set_target_properties(sh4_wsock32_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_wsock32_objs psdk xdk)

sh4_pe_module(wsock32
    DLL
    FILE wsock32.dll
    BASE 0x71ad0000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${WSOCK32_DIR}/wsock32.spec
    OBJECTS sh4_wsock32_objs
    LIBRARIES sh4_um_wine
    IMPORTS mswsock ws2_32 msvcrt kernel32 ntdll
    RESOURCES ${WSOCK32_DIR}/wsock32.rc)

#
# samlib.dll, the client of the Security Accounts Manager (samsrv, in
# lsass), and netapi32.dll, the LAN Manager functions: users and groups
# through samlib, the workstation and server services and the others
# through RPC, NetBIOS. For net.exe and systeminfo.exe (stage 8), with
# the Workstation and Server services below.
#
add_rpc_files(client ${IDL_DIR}/sam.idl)
set(SAMLIB_DIR ${WIN32_DIR}/samlib)
add_library(sh4_samlib_objs OBJECT ${SAMLIB_DIR}/dllmain.c ${SAMLIB_DIR}/samlib.c
    ${GEN}/sam_c.c)
target_compile_definitions(sh4_samlib_objs PRIVATE UNICODE _UNICODE __WINESRC__)
target_include_directories(sh4_samlib_objs PRIVATE ${SAMLIB_DIR} ${GEN} ${IDL_DIR}
    ${WINE_INCLUDE} ${PSEH_INCLUDE})
set_target_properties(sh4_samlib_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_samlib_objs psdk xdk)

sh4_pe_module(samlib
    DLL
    FILE samlib.dll
    BASE 0x7a1f0000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${SAMLIB_DIR}/samlib.spec
    OBJECTS sh4_samlib_objs
    LIBRARIES sh4_um_wine sh4_um_pseh
    IMPORTS rpcrt4 advapi32 msvcrt kernel32 ntdll
    RESOURCES ${SAMLIB_DIR}/samlib.rc)

set(NETAPI32_IDL atsvc browser dssetup netdfs netlogon srvsvc wkssvc)
set(NETAPI32_RPC)
foreach(_idl ${NETAPI32_IDL})
    add_rpc_files(client ${IDL_DIR}/${_idl}.idl)
    list(APPEND NETAPI32_RPC ${GEN}/${_idl}_c.c)
endforeach()
set(NETAPI32_DIR ${WIN32_DIR}/netapi32)
sh4_sources_from(NETAPI32_SOURCE ${NETAPI32_DIR}/CMakeLists.txt)
add_library(sh4_netapi32_objs OBJECT ${NETAPI32_SOURCE} ${NETAPI32_RPC})
target_compile_definitions(sh4_netapi32_objs PRIVATE WIN32_LEAN_AND_MEAN=)
target_include_directories(sh4_netapi32_objs PRIVATE ${NETAPI32_DIR} ${GEN} ${IDL_DIR}
    ${WINE_INCLUDE} ${PSEH_INCLUDE})
set_target_properties(sh4_netapi32_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_netapi32_objs psdk xdk)

sh4_pe_module(netapi32
    DLL
    FILE netapi32.dll
    BASE 0x7a210000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${NETAPI32_DIR}/netapi32.spec
    OBJECTS sh4_netapi32_objs
    LIBRARIES sh4_um_wine sh4_um_pseh
    IMPORTS iphlpapi ws2_32 advapi32 rpcrt4 msvcrt kernel32 ntdll
    DELAY_IMPORTS samlib secur32)

# usrmgr.cpl (User Accounts: the local users and groups), through
# netapi32's NetUser* and NetLocalGroup* calls (stage 8)
set(USRMGR_DIR ${REACTOS_SOURCE_DIR}/dll/cpl/usrmgr)
sh4_sources_from(USRMGR_SOURCE ${USRMGR_DIR}/CMakeLists.txt)
add_library(sh4_usrmgr_objs OBJECT ${USRMGR_SOURCE})
target_compile_definitions(sh4_usrmgr_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_usrmgr_objs BEFORE PRIVATE ${WINE_INCLUDE})
target_include_directories(sh4_usrmgr_objs PRIVATE ${USRMGR_DIR})
set_target_properties(sh4_usrmgr_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_usrmgr_objs psdk xdk)

sh4_pe_module(usrmgr
    DLL
    FILE usrmgr.cpl
    BASE 0x79f90000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${USRMGR_DIR}/usrmgr.spec
    OBJECTS sh4_usrmgr_objs
    LIBRARIES sh4_um_wine
    IMPORTS netapi32 advapi32 user32 gdi32 comctl32 msvcrt kernel32 ntdll
    RESOURCES ${USRMGR_DIR}/usrmgr.rc)

# wkssvc.dll and srvsvc.dll: the Workstation (LanmanWorkstation) and Server
# (LanmanServer) services, in svchost -k netsvcs with the DHCP and DNS
# clients, started on demand (dcnet.inf): netapi32's NetWksta* and
# NetServer* calls (net config, net share) go to them through
# \pipe\wkssvc and \pipe\srvsvc
set(SERVICES_SRC_DIR ${REACTOS_SOURCE_DIR}/base/services)
foreach(_svc wkssvc srvsvc)
    add_rpc_files(server ${IDL_DIR}/${_svc}.idl)
endforeach()
set(WKSSVC_DIR ${SERVICES_SRC_DIR}/wkssvc)
add_library(sh4_wkssvc_objs OBJECT ${WKSSVC_DIR}/domain.c ${WKSSVC_DIR}/info.c
    ${WKSSVC_DIR}/rpcserver.c ${WKSSVC_DIR}/wkssvc.c ${GEN}/wkssvc_s.c)
set(SRVSVC_DIR ${SERVICES_SRC_DIR}/srvsvc)
add_library(sh4_srvsvc_objs OBJECT ${SRVSVC_DIR}/rpcserver.c ${SRVSVC_DIR}/srvsvc.c
    ${GEN}/srvsvc_s.c)
foreach(_svc wkssvc srvsvc)
    string(TOUPPER ${_svc} _upper)
    target_compile_definitions(sh4_${_svc}_objs PRIVATE UNICODE _UNICODE __WINESRC__)
    target_include_directories(sh4_${_svc}_objs PRIVATE ${${_upper}_DIR} ${GEN} ${IDL_DIR}
        ${WINE_INCLUDE} ${PSEH_INCLUDE})
    set_target_properties(sh4_${_svc}_objs PROPERTIES SH4_USER_MODE TRUE)
    add_dependencies(sh4_${_svc}_objs psdk xdk)
endforeach()

sh4_pe_module(wkssvc
    DLL
    FILE wkssvc.dll
    BASE 0x7a180000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${WKSSVC_DIR}/wkssvc.spec
    OBJECTS sh4_wkssvc_objs
    LIBRARIES sh4_um_wine sh4_um_pseh
    IMPORTS secur32 advapi32 rpcrt4 msvcrt kernel32 ntdll
    RESOURCES ${WKSSVC_DIR}/wkssvc.rc)

sh4_pe_module(srvsvc
    DLL
    FILE srvsvc.dll
    BASE 0x7a160000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${SRVSVC_DIR}/srvsvc.spec
    OBJECTS sh4_srvsvc_objs
    LIBRARIES sh4_um_wine sh4_um_pseh
    IMPORTS advapi32 rpcrt4 msvcrt kernel32 ntdll
    RESOURCES ${SRVSVC_DIR}/srvsvc.rc)

#
# The command-line tools (sh4_cmdutil: boot/sh4/cmdutils)
#
set(NETAPPS_DIR ${REACTOS_SOURCE_DIR}/base/applications/network)
# netmsg.dll: the messages net.exe loads (netmsgmsg.mc, English only),
# resources only
set(MC_BINARY_DIR ${REACTOS_BINARY_DIR}/sdk/include/reactos/mc)
add_library(sh4_netmsg_objs OBJECT netmsg.c)
target_include_directories(sh4_netmsg_objs PRIVATE ${MC_BINARY_DIR})
set_target_properties(sh4_netmsg_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_netmsg_objs psdk xdk)
sh4_pe_module(netmsg
    DLL
    FILE netmsg.dll
    BASE 0x7a1a0000
    ENTRY 0
    SUBSYSTEM console
    OBJECTS sh4_netmsg_objs
    RESOURCES netmsg.rc
    RC_DEPENDS netmsgmsg)
# The ReactOS classics (stage 8): net (users, groups, shares, services:
# its messages from net_msg.mc), whois and finger
sh4_cmdutil(net DIR ${NETAPPS_DIR}/net
    SOURCES main.c cmdAccounts.c cmdComputer.c cmdConfig.c cmdContinue.c cmdGroup.c
        cmdHelp.c cmdHelpMsg.c cmdLocalGroup.c cmdPause.c cmdSession.c cmdShare.c
        cmdStart.c cmdStatistics.c cmdStop.c cmdUse.c cmdUser.c
    DEFINITIONS __USE_W32_SOCKETS
    IMPORTS advapi32 netapi32 mpr msvcrt kernel32 ntdll)
target_include_directories(sh4_net_objs PRIVATE ${MC_BINARY_DIR})
add_dependencies(sh4_net_objs net_msg)
sh4_cmdutil(whois DIR ${NETAPPS_DIR}/whois SOURCES whois.c ANSI
    IMPORTS ws2_32 msvcrt kernel32)
sh4_cmdutil(finger DIR ${NETAPPS_DIR}/finger SOURCES finger.c err.c getopt.c net.c ANSI
    DEFINITIONS __USE_W32_SOCKETS
    IMPORTS ws2_32 msvcrt kernel32)
sh4_cmdutil(ping DIR ${NETAPPS_DIR}/ping SOURCES ping.c
    IMPORTS ws2_32 iphlpapi msvcrt kernel32 ntdll)
sh4_cmdutil(ipconfig DIR ${NETAPPS_DIR}/ipconfig SOURCES ipconfig.c
    IMPORTS iphlpapi dnsapi dhcpcsvc advapi32 msvcrt kernel32 ntdll)
sh4_cmdutil(route DIR ${NETAPPS_DIR}/route SOURCES route.c
    DEFINITIONS _CRT_NON_CONFORMING_SWPRINTFS
    IMPORTS ws2_32 iphlpapi advapi32 msvcrt kernel32 ntdll)

#
# The network's user interface: the time client and the Date and Time
# applet, Network Connections (netshell, the Control Panel's folder of
# connections, with their status and properties) and the network
# configuration objects it opens (netcfgx: the components of a
# connection, the TCP/IP properties). The C++ module is built as those
# of boot/sh4/shellext.
#
set(ATL_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/atl)
set(CPP_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/c++)
set(CPL_DIR ${REACTOS_SOURCE_DIR}/dll/cpl)

# w32time.dll (the Windows Time service, in svchost -k netsvcs, and
# W32TimeSyncNow for the Date and Time applet)
set(W32TIME_DIR ${REACTOS_SOURCE_DIR}/base/services/w32time)
add_library(sh4_w32time_objs OBJECT ${W32TIME_DIR}/w32time.c ${W32TIME_DIR}/ntpclient.c
    ${W32TIME_DIR}/register.c)
target_compile_definitions(sh4_w32time_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_w32time_objs PRIVATE ${W32TIME_DIR})
set_target_properties(sh4_w32time_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_w32time_objs psdk xdk)

sh4_pe_module(w32time
    DLL
    FILE w32time.dll
    BASE 0x70210000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${W32TIME_DIR}/w32time.spec
    OBJECTS sh4_w32time_objs
    IMPORTS ws2_32 advapi32 msvcrt user32 kernel32 ntdll
    RESOURCES ${W32TIME_DIR}/w32time.rc)

# timedate.cpl (Date and Time: date, time, time zone, Internet time)
set(TZLIB_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/tzlib)
add_library(sh4_um_tzlib OBJECT ${TZLIB_DIR}/tzlib.c)
target_compile_definitions(sh4_um_tzlib PRIVATE UNICODE _UNICODE)
set_target_properties(sh4_um_tzlib PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_tzlib psdk xdk)

set(TIMEDATE_DIR ${CPL_DIR}/timedate)
sh4_sources_from(TIMEDATE_SOURCE ${TIMEDATE_DIR}/CMakeLists.txt)
add_library(sh4_timedate_objs OBJECT ${TIMEDATE_SOURCE})
target_compile_definitions(sh4_timedate_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_timedate_objs PRIVATE ${TIMEDATE_DIR} ${TZLIB_DIR})
set_target_properties(sh4_timedate_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_timedate_objs psdk xdk)

sh4_pe_module(timedate
    DLL
    FILE timedate.cpl
    BASE 0x70700000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${TIMEDATE_DIR}/timedate.spec
    OBJECTS sh4_timedate_objs
    LIBRARIES sh4_um_tzlib
    IMPORTS w32time advapi32 user32 gdi32 comctl32 ws2_32 iphlpapi msvcrt kernel32 ntdll
    RESOURCES ${TIMEDATE_DIR}/timedate.rc)

# ncpa.cpl (Network Connections in the Control Panel: opens netshell's
# folder)
set(NCPA_DIR ${CPL_DIR}/ncpa)
add_library(sh4_ncpa_objs OBJECT ${NCPA_DIR}/ncpa.c)
target_compile_definitions(sh4_ncpa_objs PRIVATE UNICODE _UNICODE)
set_target_properties(sh4_ncpa_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_ncpa_objs psdk xdk)

sh4_pe_module(ncpa
    DLL
    FILE ncpa.cpl
    BASE 0x72640000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${NCPA_DIR}/ncpa.spec
    OBJECTS sh4_ncpa_objs
    IMPORTS user32 advapi32 shell32 msvcrt kernel32)

# netcfgx.dll (INetCfg: the network components and their bindings; the
# TCP/IP properties pages)
set(NETCFGX_DIR ${WIN32_DIR}/netcfgx)
sh4_sources_from(NETCFGX_SOURCE ${NETCFGX_DIR}/CMakeLists.txt)
add_library(sh4_netcfgx_objs OBJECT ${NETCFGX_SOURCE})
target_compile_definitions(sh4_netcfgx_objs PRIVATE UNICODE _UNICODE)
target_compile_options(sh4_netcfgx_objs PRIVATE -U_WIN32_WINNT -D_WIN32_WINNT=0x600)
target_include_directories(sh4_netcfgx_objs PRIVATE ${NETCFGX_DIR} ${WINE_INCLUDE})
set_target_properties(sh4_netcfgx_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_netcfgx_objs psdk xdk)

sh4_pe_module(netcfgx
    DLL
    FILE netcfgx.dll
    BASE 0x72550000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${NETCFGX_DIR}/netcfgx.spec
    OBJECTS sh4_netcfgx_objs
    LIBRARIES sh4_um_uuid sh4_um_wine
    IMPORTS rpcrt4 setupapi advapi32 iphlpapi dhcpcsvc ole32 user32 comctl32 ws2_32 msvcrt
            kernel32 ntdll
    RESOURCES ${NETCFGX_DIR}/netcfgx.rc)

# netshell.dll (the Network Connections folder, a connection's status and
# properties)
set(NETSHELL_DIR ${REACTOS_SOURCE_DIR}/dll/shellext/netshell)
sh4_sources_from(NETSHELL_SOURCE ${NETSHELL_DIR}/CMakeLists.txt CXX)
add_library(sh4_netshell_objs OBJECT ${NETSHELL_SOURCE})
target_compile_definitions(sh4_netshell_objs PRIVATE UNICODE _UNICODE _ATL_NO_EXCEPTIONS
    _NETSHELL_)
target_compile_options(sh4_netshell_objs PRIVATE -U_WIN32_WINNT -D_WIN32_WINNT=0x600
    $<$<COMPILE_LANGUAGE:CXX>:-Wno-aligned-new>)
target_include_directories(sh4_netshell_objs PRIVATE ${NETSHELL_DIR} ${ATL_DIR} ${CPP_INCLUDE}
    ${PSEH_INCLUDE})
set_target_properties(sh4_netshell_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_netshell_objs psdk xdk)

sh4_pe_module(netshell
    DLL
    FILE netshell.dll
    BASE 0x72210000
    ENTRY __DllMainCRTStartup
    SUBSYSTEM console
    SPEC ${NETSHELL_DIR}/netshell.spec
    OBJECTS sh4_netshell_objs
    LIBRARIES sh4_um_crtinit sh4_um_cpprt sh4_um_wine sh4_um_uuid sh4_um_pseh
    IMPORTS version iphlpapi gdi32 user32 advapi32 setupapi ws2_32 comctl32 msvcrt kernel32 ntdll
    DELAY_IMPORTS ole32 oleaut32 shlwapi shell32
    RESOURCES ${NETSHELL_DIR}/netshell.rc)
