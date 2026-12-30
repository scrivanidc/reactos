#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the Internet stack (ROADMAP-SH4.md stage 7): TLS
#              (mbedTLS, SymCrypt, bcrypt, rsaenh, crypt32, schannel),
#              wininet, urlmon and the network command-line tools
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# The unchanged sources, definitions and imports of the upstream
# CMakeLists.txt files. All of it lives on the card and loads only in the
# programs that go on the Internet. SymCrypt builds without its assembly
# (SYMCRYPT_CPU_UNKNOWN: the generic C code). The message tables
# (winineterror.mc, arp_msg.mc) are compiled by sh-pe-windmc, as upstream's
# add_message_headers does with the host's mc. The root certificates are
# not in the registry: crypt32 reads them from System32\caroots.bin on the
# card (dll/win32/crypt32/reactos/unixlib.c), which mkcaroots.py makes
# from boot/bootdata/caroots.inf (the sdcard target of boot/sh4).
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

#
# roshttpd.exe (rosapps, stage 8): a small web server of the files of a
# folder (by default \SystemRoot\roshttpd, which has a sample index.html),
# in C++ with exceptions. Fixed in its sources: the loops wait for their
# events (they polled at 100% of the processor), the connection threads
# end and are freed, the parser takes any header field, the content type
# comes from the extension, ".." cannot leave the folder.
#
set(ROSHTTPD_DIR ${REACTOS_SOURCE_DIR}/modules/rosapps/applications/net/roshttpd)
set(ROSHTTPD_SOURCE config.cpp error.cpp http.cpp httpd.cpp roshttpd.cpp
    common/list.cpp common/socket.cpp common/thread.cpp)
list(TRANSFORM ROSHTTPD_SOURCE PREPEND ${ROSHTTPD_DIR}/)
add_library(sh4_roshttpd_objs OBJECT ${ROSHTTPD_SOURCE})
sh4_cxx_exceptions(sh4_roshttpd_objs)
target_compile_definitions(sh4_roshttpd_objs PRIVATE __USE_W32_SOCKETS)
target_include_directories(sh4_roshttpd_objs BEFORE PRIVATE ${ROSHTTPD_DIR}/include)
set_target_properties(sh4_roshttpd_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_roshttpd_objs psdk xdk)

sh4_pe_module(roshttpd
    FILE roshttpd.exe
    BASE 0x01000000
    ENTRY _mainCRTStartup
    SUBSYSTEM console
    OBJECTS sh4_roshttpd_objs ${SH4_CXX_EH_OBJECTS}
    LIBRARIES ${SH4_CXX_EH_LIBRARIES} sh4_um_cxxmaincrt
    ARCHIVES ${SH4_CXX_EH_ARCHIVES}
    IMPORTS user32 ws2_32 msvcrt kernel32
    RESOURCES ${ROSHTTPD_DIR}/common/roshttpd.rc)

set(WIN32_DIR ${REACTOS_SOURCE_DIR}/dll/win32)
set(PSEH_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/lib/pseh/include)
set(IDL_DIR ${REACTOS_SOURCE_DIR}/sdk/include/reactos/idl)
set(WINE_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/wine)
set(WINE_BINARY_INCLUDE ${REACTOS_BINARY_DIR}/sdk/include/wine)
set(MBEDTLS_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/reactos/libs/mbedtls)
set(CONUTILS_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/conutils)
set(CRT_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/crt)
set(GEN ${CMAKE_CURRENT_BINARY_DIR})
string(REPLACE windres windmc SH4_PE_WINDMC ${SH4_PE_WINDRES})

#
# sh4_message_headers(<target> <.mc file>)
# <name>.h and <name>.rc (with its <name>_MSG00409.bin) in this binary
# directory, from a message file, as add_message_headers(UNICODE ...).
#
function(sh4_message_headers TARGET MC)
    get_filename_component(_name ${MC} NAME_WE)
    add_custom_command(
        OUTPUT ${GEN}/${_name}.h ${GEN}/${_name}.rc
        COMMAND ${SH4_PE_WINDMC} -U -b -h ${GEN} -r ${GEN} ${MC}
        DEPENDS ${MC}
        WORKING_DIRECTORY ${GEN})
    add_custom_target(${TARGET} DEPENDS ${GEN}/${_name}.h ${GEN}/${_name}.rc)
endfunction()

# Delay-loaded, not built: calling them fails (delayimp raises
# ERROR_MOD_NOT_FOUND). cryptui shows certificates (wininet's dialog of a
# bad certificate), advpack installs ActiveX controls (urlmon).
sh4_pe_declare_import(cryptui cryptui.dll ${WIN32_DIR}/cryptui/cryptui.spec)
sh4_pe_declare_import(advpack advpack.dll ${WIN32_DIR}/advpack/advpack.spec)
# The DLLs that import from each other
sh4_pe_declare_import(crypt32 crypt32.dll ${WIN32_DIR}/crypt32/crypt32.spec)
sh4_pe_declare_import(cryptnet cryptnet.dll ${WIN32_DIR}/cryptnet/cryptnet.spec)

# The C runtime functions of Vista's msvcrt that wininet and urlmon call
# (msvcrt here exports those of XP), linked in as msvcrtex does upstream
add_library(sh4_um_crtex_vista OBJECT
    ${CRT_DIR}/string/strnlen.c
    ${CRT_DIR}/string/wcsnlen.c
    ${CRT_DIR}/recalloc.c)
# recalloc.c names its function recalloc and has the import pointer of
# _recalloc point to it; the callers here call _recalloc itself
set_source_files_properties(${CRT_DIR}/recalloc.c PROPERTIES COMPILE_DEFINITIONS recalloc=_recalloc)
set_target_properties(sh4_um_crtex_vista PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_crtex_vista psdk xdk)

#
# TLS and cryptography
#

# mbedtls.dll (TLS, X.509 and the ciphers of schannel and bcrypt)
set(MBEDTLS_DIR ${REACTOS_SOURCE_DIR}/dll/3rdparty/mbedtls)
sh4_sources_from(MBEDTLS_SOURCE ${MBEDTLS_DIR}/CMakeLists.txt)
add_library(sh4_mbedtls_objs OBJECT ${MBEDTLS_SOURCE})
target_compile_definitions(sh4_mbedtls_objs PRIVATE MINGW_HAS_SECURE_API CRTDLL)
target_compile_options(sh4_mbedtls_objs PRIVATE -Wno-pointer-sign -Wno-unused-function)
target_include_directories(sh4_mbedtls_objs PRIVATE ${MBEDTLS_INCLUDE})
set_target_properties(sh4_mbedtls_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_mbedtls_objs psdk xdk)

sh4_pe_module(mbedtls
    DLL
    FILE mbedtls.dll
    BASE 0x79f00000
    ENTRY 0
    SUBSYSTEM console
    SPEC ${MBEDTLS_DIR}/mbedtls.spec
    OBJECTS sh4_mbedtls_objs
    IMPORTS advapi32 msvcrt kernel32 ntdll
    RESOURCES ${MBEDTLS_DIR}/mbedtls.rc)

# SymCrypt (bcrypt and rsaenh: hashes, ciphers, RSA), generic C code
set(SYMCRYPT_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/3rdparty/symcrypt)
sh4_sources_from(SYMCRYPT_SOURCE ${SYMCRYPT_DIR}/CMakeLists.txt)
add_library(sh4_um_symcrypt OBJECT ${SYMCRYPT_SOURCE})
target_compile_definitions(sh4_um_symcrypt PRIVATE SYMCRYPT_PLATFORM_WINE)
target_compile_options(sh4_um_symcrypt PRIVATE -Wno-pointer-sign -Wno-unused-function
    -Wno-missing-braces -Wno-unused-but-set-variable -Wno-comment -Wno-parentheses)
target_include_directories(sh4_um_symcrypt PRIVATE ${SYMCRYPT_DIR}/inc ${SYMCRYPT_DIR}/lib)
set_target_properties(sh4_um_symcrypt PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_symcrypt psdk xdk)
set(SYMCRYPT_USER_INCLUDE ${SYMCRYPT_DIR}/inc ${SYMCRYPT_DIR}/lib)

# bcrypt.dll (CNG: hashes, ciphers, keys)
set(BCRYPT_DIR ${WIN32_DIR}/bcrypt)
add_library(sh4_bcrypt_objs OBJECT ${BCRYPT_DIR}/bcrypt_main.c)
target_compile_definitions(sh4_bcrypt_objs PRIVATE SYMCRYPT_PLATFORM_WINE __WINESRC__)
target_include_directories(sh4_bcrypt_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
target_include_directories(sh4_bcrypt_objs PRIVATE ${BCRYPT_DIR} ${SYMCRYPT_USER_INCLUDE}
    ${MBEDTLS_INCLUDE})
set_target_properties(sh4_bcrypt_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_bcrypt_objs psdk xdk wineheaders)

sh4_pe_module(bcrypt
    DLL
    FILE bcrypt.dll
    BASE 0x79e00000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${BCRYPT_DIR}/bcrypt.spec
    OBJECTS sh4_bcrypt_objs
    LIBRARIES sh4_um_symcrypt sh4_um_wine
    IMPORTS mbedtls advapi32 msvcrt kernel32 ntdll
    RESOURCES ${BCRYPT_DIR}/version.rc)

# rsaenh.dll (the RSA and AES cryptographic service provider of advapi32's
# CryptAcquireContext; registered by dcnet.inf)
set(RSAENH_DIR ${WIN32_DIR}/rsaenh)
sh4_sources_from(RSAENH_SOURCE ${RSAENH_DIR}/CMakeLists.txt)
add_library(sh4_rsaenh_objs OBJECT ${RSAENH_SOURCE})
target_compile_definitions(sh4_rsaenh_objs PRIVATE SYMCRYPT_PLATFORM_WINE __WINESRC__)
target_include_directories(sh4_rsaenh_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
target_include_directories(sh4_rsaenh_objs PRIVATE ${RSAENH_DIR} ${SYMCRYPT_USER_INCLUDE})
set_target_properties(sh4_rsaenh_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_rsaenh_objs psdk xdk wineheaders)

sh4_pe_module(rsaenh
    DLL
    FILE rsaenh.dll
    BASE 0x79d00000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${RSAENH_DIR}/rsaenh.spec
    OBJECTS sh4_rsaenh_objs
    LIBRARIES sh4_um_symcrypt sh4_um_wine sh4_um_wine_dll_register
    IMPORTS msvcrt crypt32 advapi32 kernel32 kernel32_vista ntdll
    RESOURCES ${RSAENH_DIR}/rsrc.rc)

# crypt32.dll (certificates, stores, chains, CMS messages)
set(CRYPT32_DIR ${WIN32_DIR}/crypt32)
sh4_sources_from(CRYPT32_SOURCE ${CRYPT32_DIR}/CMakeLists.txt)
add_library(sh4_crypt32_objs OBJECT ${CRYPT32_SOURCE})
target_compile_definitions(sh4_crypt32_objs PRIVATE _WINE _CRYPT32_ __WINESRC__)
target_compile_options(sh4_crypt32_objs PRIVATE -U_WIN32_WINNT -D_WIN32_WINNT=0x600
    -UWINVER -DWINVER=0x600)
target_include_directories(sh4_crypt32_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
target_include_directories(sh4_crypt32_objs PRIVATE ${CRYPT32_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_crypt32_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_crypt32_objs psdk xdk wineheaders)

sh4_pe_module(crypt32
    DLL
    FILE crypt32.dll
    BASE 0x79b00000
    ENTRY _DllMain
    SUBSYSTEM console
    OLDNAMES
    SPEC ${CRYPT32_DIR}/crypt32.spec
    OBJECTS sh4_crypt32_objs
    LIBRARIES sh4_um_wine sh4_um_pseh
    IMPORTS bcrypt user32 advapi32 advapi32_vista msvcrt kernel32_vista kernel32 ntdll
    DELAY_IMPORTS cryptnet
    RESOURCES ${CRYPT32_DIR}/crypt32.rc)

# cryptnet.dll (certificate revocation and URL retrieval, through wininet)
set(CRYPTNET_DIR ${WIN32_DIR}/cryptnet)
add_library(sh4_cryptnet_objs OBJECT ${CRYPTNET_DIR}/cryptnet_main.c)
target_compile_definitions(sh4_cryptnet_objs PRIVATE __WINESRC__)
target_include_directories(sh4_cryptnet_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
set_target_properties(sh4_cryptnet_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_cryptnet_objs psdk xdk wineheaders)

sh4_pe_module(cryptnet
    DLL
    FILE cryptnet.dll
    BASE 0x79a80000
    ENTRY 0
    SUBSYSTEM console
    SPEC ${CRYPTNET_DIR}/cryptnet.spec
    OBJECTS sh4_cryptnet_objs
    LIBRARIES sh4_um_wine sh4_um_wine_dll_register
    IMPORTS crypt32 shell32 shlwapi advapi32 ole32 msvcrt kernel32 ntdll
    DELAY_IMPORTS wininet)

# schannel.dll (the TLS security package of secur32, on mbedTLS)
set(SCHANNEL_DIR ${WIN32_DIR}/schannel)
sh4_sources_from(SCHANNEL_SOURCE ${SCHANNEL_DIR}/CMakeLists.txt)
add_library(sh4_schannel_objs OBJECT ${SCHANNEL_SOURCE})
target_compile_definitions(sh4_schannel_objs PRIVATE _WINE)
target_include_directories(sh4_schannel_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
target_include_directories(sh4_schannel_objs PRIVATE ${SCHANNEL_DIR} ${MBEDTLS_INCLUDE})
set_target_properties(sh4_schannel_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_schannel_objs psdk xdk wineheaders)

sh4_pe_module(schannel
    DLL
    FILE schannel.dll
    BASE 0x79a00000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${SCHANNEL_DIR}/schannel.spec
    OBJECTS sh4_schannel_objs
    LIBRARIES sh4_um_wine
    IMPORTS mbedtls crypt32 secur32 advapi32 msvcrt kernel32 ntdll
    RESOURCES ${SCHANNEL_DIR}/version.rc)

#
# Internet
#

# normaliz.dll (IDN host names: IdnToAscii)
set(NORMALIZ_DIR ${REACTOS_SOURCE_DIR}/dll/nls/normaliz)
sh4_sources_from(NORMALIZ_SOURCE ${NORMALIZ_DIR}/CMakeLists.txt)
add_library(sh4_normaliz_objs OBJECT ${NORMALIZ_SOURCE})
target_compile_options(sh4_normaliz_objs PRIVATE -U_WIN32_WINNT -D_WIN32_WINNT=0x600
    -UWINVER -DWINVER=0x600)
set_target_properties(sh4_normaliz_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_normaliz_objs psdk xdk)

sh4_pe_module(normaliz
    DLL
    FILE normaliz.dll
    BASE 0x79990000
    ENTRY 0
    SUBSYSTEM console
    SPEC ${NORMALIZ_DIR}/normaliz.spec
    OBJECTS sh4_normaliz_objs
    IMPORTS msvcrt kernel32 ntdll)

# snmpapi.dll (netstat, nslookup)
set(SNMPAPI_DIR ${WIN32_DIR}/snmpapi)
add_library(sh4_snmpapi_objs OBJECT ${SNMPAPI_DIR}/main.c)
target_compile_options(sh4_snmpapi_objs PRIVATE -U_WIN32_WINNT -D_WIN32_WINNT=0x600)
target_include_directories(sh4_snmpapi_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
set_target_properties(sh4_snmpapi_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_snmpapi_objs psdk xdk wineheaders)

sh4_pe_module(snmpapi
    DLL
    FILE snmpapi.dll
    BASE 0x79980000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${SNMPAPI_DIR}/snmpapi.spec
    OBJECTS sh4_snmpapi_objs
    LIBRARIES sh4_um_wine
    IMPORTS msvcrt kernel32_vista kernel32 ntdll
    RESOURCES ${SNMPAPI_DIR}/snmpapi.rc)

# wininet.dll (HTTP, HTTPS and FTP clients, the URL cache, cookies)
set(WININET_DIR ${WIN32_DIR}/wininet)
sh4_message_headers(sh4_winineterror ${WININET_DIR}/winineterror.mc)
sh4_sources_from(WININET_SOURCE ${WININET_DIR}/CMakeLists.txt)
sh4_sources_from(WININET_SKIP_SOURCE ${WININET_DIR}/CMakeLists.txt LIST PCH_SKIP_SOURCE)
add_library(sh4_wininet_objs OBJECT ${WININET_SOURCE} ${WININET_SKIP_SOURCE}
    ${WININET_DIR}/inflate.c)
target_compile_definitions(sh4_wininet_objs PRIVATE _WINE __WINESRC__)
target_compile_options(sh4_wininet_objs PRIVATE -U_WIN32_WINNT -D_WIN32_WINNT=0x600
    -UWINVER -DWINVER=0x600)
target_include_directories(sh4_wininet_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
target_include_directories(sh4_wininet_objs PRIVATE ${WININET_DIR} ${GEN} ${PSEH_INCLUDE})
set_target_properties(sh4_wininet_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_wininet_objs psdk xdk wineheaders sh4_winineterror)

sh4_pe_module(wininet
    DLL
    FILE wininet.dll
    BASE 0x79900000
    ENTRY _DllMain
    SUBSYSTEM console
    OLDNAMES
    SPEC ${WININET_DIR}/wininet.spec
    OBJECTS sh4_wininet_objs
    LIBRARIES sh4_um_crtex_vista sh4_um_wine sh4_um_pseh
    IMPORTS crypt32 mpr shlwapi shell32 user32 advapi32 ws2_32 normaliz kernel32_vista msvcrt
            kernel32 ntdll
    DELAY_IMPORTS secur32 cryptui iphlpapi dhcpcsvc
    RESOURCES ${WININET_DIR}/rsrc.rc
    RC_DEPENDS ${GEN}/winineterror.rc)

# urlmon.dll (monikers of URLs: URLDownloadToFile, the protocols over
# wininet)
set(URLMON_DIR ${WIN32_DIR}/urlmon)
set(URLMON_GEN ${GEN}/urlmon_idl)
sh4_widl_proxies(${URLMON_GEN} ${URLMON_DIR}/urlmon_urlmon.idl)
sh4_widl(${URLMON_GEN}/urlmon_urlmon_r.res ${URLMON_DIR}/urlmon_urlmon.idl -Oicf -r)
add_custom_command(
    OUTPUT ${URLMON_GEN}/urlmon_utf16.inf
    COMMAND native-utf16le ${URLMON_DIR}/urlmon.inf ${URLMON_GEN}/urlmon_utf16.inf
    DEPENDS native-utf16le ${URLMON_DIR}/urlmon.inf)
add_custom_target(sh4_urlmon_idl DEPENDS
    ${URLMON_GEN}/urlmon_urlmon_p.h ${URLMON_GEN}/urlmon_utf16.inf)

sh4_sources_from(URLMON_SOURCE ${URLMON_DIR}/CMakeLists.txt)
list(APPEND URLMON_SOURCE ${URLMON_GEN}/urlmon_urlmon_p.c ${URLMON_GEN}/proxy.dlldata.c)
add_library(sh4_urlmon_objs OBJECT ${URLMON_SOURCE})
target_compile_definitions(sh4_urlmon_objs PRIVATE _URLMON_ ENTRY_PREFIX=URLMON_
    PROXY_DELEGATION WINE_REGISTER_DLL __WINESRC__)
target_compile_options(sh4_urlmon_objs PRIVATE -U_WIN32_WINNT -D_WIN32_WINNT=0x600
    "SHELL:-include ${URLMON_DIR}/clsid.h")
target_include_directories(sh4_urlmon_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
target_include_directories(sh4_urlmon_objs PRIVATE ${URLMON_DIR} ${URLMON_GEN} ${PSEH_INCLUDE})
set_target_properties(sh4_urlmon_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_urlmon_objs psdk xdk wineheaders sh4_urlmon_idl)

sh4_pe_module(urlmon
    DLL
    FILE urlmon.dll
    BASE 0x79800000
    ENTRY _DllMain
    SUBSYSTEM console
    OLDNAMES
    SPEC ${URLMON_DIR}/urlmon.spec
    OBJECTS sh4_urlmon_objs
    LIBRARIES sh4_um_crtex_vista sh4_um_msvcrtex sh4_um_uuid sh4_um_wine
              sh4_um_wine_dll_register
    IMPORTS rpcrt4 propsys ole32 oleaut32 shlwapi shell32 wininet normaliz user32 advapi32
            kernel32_vista msvcrt kernel32 ntdll
    DELAY_IMPORTS advpack
    RESOURCES ${URLMON_DIR}/urlmon.rc ${URLMON_GEN}/urlmon_urlmon_r.res
    RC_DEPENDS ${URLMON_GEN}/urlmon_urlmon_r.res ${URLMON_GEN}/urlmon_utf16.inf)

#
# The command-line tools (sh4_cmdutil: boot/sh4/cmdutils)
#
set(NETAPPS_DIR ${REACTOS_SOURCE_DIR}/base/applications/network)
sh4_message_headers(sh4_arp_msg ${NETAPPS_DIR}/arp/arp_msg.mc)
sh4_cmdutil(arp DIR ${NETAPPS_DIR}/arp SOURCES arp.c ANSI
    IMPORTS iphlpapi ws2_32 shlwapi msvcrt kernel32)
target_include_directories(sh4_arp_objs PRIVATE ${GEN})
add_dependencies(sh4_arp_objs sh4_arp_msg)
sh4_cmdutil(netstat DIR ${NETAPPS_DIR}/netstat SOURCES netstat.c
    IMPORTS ws2_32 snmpapi iphlpapi msvcrt kernel32)
sh4_cmdutil(tracert DIR ${NETAPPS_DIR}/tracert SOURCES tracert.cpp
    IMPORTS ws2_32 iphlpapi msvcrt kernel32)
sh4_cmdutil(nslookup DIR ${NETAPPS_DIR}/nslookup SOURCES nslookup.c utility.c ANSI
    IMPORTS user32 ws2_32 snmpapi iphlpapi msvcrt kernel32)
# ftp.exe (stage 8): the BSD client, on Winsock 1.1; ftp_sh4.h names
# msvcrt's data (_fmode, _timezone, _daylight) through __imp_ pointers
sh4_cmdutil(ftp DIR ${NETAPPS_DIR}/ftp SOURCES cmds.c cmdtab.c domacro.c fake.c ftp.c main.c
    ruserpass.c ANSI OLDNAMES
    DEFINITIONS lint
    IMPORTS ws2_32 iphlpapi msvcrt kernel32)
target_compile_options(sh4_ftp_objs PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/ftp_sh4.h)
sh4_cmdutil(dwnl DIR ${NETAPPS_DIR}/dwnl SOURCES dwnl.c
    LIBRARIES sh4_um_uuid
    IMPORTS urlmon wininet msvcrt kernel32 ntdll)

#
# mstsc.exe (stage 8): the Remote Desktop client, rdesktop's RDP 5 with a
# Win32 window. TLS through schannel (WITH_SSL); without CredSSP, so a
# server must not require Network Level Authentication.
#
sh4_accessory(mstsc ${REACTOS_SOURCE_DIR}/base/applications/mstsc _wWinMainCRTStartup
    DEFINITIONS UNICODE _UNICODE WITH_SSL _CRT_NON_CONFORMING_SWPRINTFS
    IMPORTS user32 gdi32 comctl32 ws2_32 crypt32 secur32 advapi32 shell32 ole32 comdlg32
            msvcrt kernel32
    RC ${REACTOS_SOURCE_DIR}/base/applications/mstsc/rdc.rc)
