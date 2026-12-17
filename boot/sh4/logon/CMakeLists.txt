#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the logon: winlogon.exe, msgina.dll, userinit.exe and
#              secur32.dll
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# The unchanged sources, definitions and imports of the upstream
# CMakeLists.txt files (ROADMAP-SH4.md stage 4). dcwin32, the initial
# command, prepares the registry and starts winlogon, which starts
# services.exe and lsass, logs the user on (automatic logon of the
# Administrator account) and runs userinit; userinit starts the shell. The
# image bases are those of sdk/cmake/baseaddress.cmake; programs load at
# 0x01000000.
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

set(WIN32_DIR ${REACTOS_SOURCE_DIR}/dll/win32)
set(PSEH_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/lib/pseh/include)
set(IDL_DIR ${REACTOS_SOURCE_DIR}/sdk/include/reactos/idl)
set(SUBSYS_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/reactos/subsys)
set(ATL_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/atl)
set(CPP_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/c++)
include_directories(${IDL_DIR})   # widl takes the directory's include paths

add_rpc_files(server ${IDL_DIR}/winreg.idl)
set(GEN ${CMAKE_CURRENT_BINARY_DIR})

#
# secur32.dll (the LSA client calls: LsaLogonUser, LsaRegisterLogonProcess;
# the security packages). netapi32 is delay-loaded: it is not built.
#
set(SECUR32_DIR ${WIN32_DIR}/secur32)
sh4_sources_from(SECUR32_SOURCE ${SECUR32_DIR}/CMakeLists.txt)
add_library(sh4_secur32_objs OBJECT ${SECUR32_SOURCE}
    ${REACTOS_SOURCE_DIR}/sdk/lib/lsalib/lsa.c)
target_compile_definitions(sh4_secur32_objs PRIVATE __SECUR32__ UNICODE _UNICODE)
target_include_directories(sh4_secur32_objs PRIVATE ${SECUR32_DIR} ${SUBSYS_INCLUDE}
    ${PSEH_INCLUDE})
set_target_properties(sh4_secur32_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_secur32_objs psdk xdk)

sh4_pe_module(secur32
    DLL
    FILE secur32.dll
    BASE 0x7a160000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${SECUR32_DIR}/secur32.spec
    OBJECTS sh4_secur32_objs
    LIBRARIES sh4_um_wine sh4_um_pseh
    IMPORTS advapi32 msvcrt kernel32 ntdll
    DELAY_IMPORTS netapi32
    RESOURCES ${SECUR32_DIR}/secur32.rc)

#
# msgina.dll (the logon user interface: automatic logon, the logon,
# security and shut down dialogs, the dimmed screen behind them)
#
set(MSGINA_DIR ${WIN32_DIR}/msgina)
sh4_sources_from(MSGINA_SOURCE ${MSGINA_DIR}/CMakeLists.txt)
add_library(sh4_msgina_objs OBJECT ${MSGINA_SOURCE} ${MSGINA_DIR}/dimmedwindow.cpp)
target_compile_definitions(sh4_msgina_objs PRIVATE UNICODE _UNICODE _ATL_NO_EXCEPTIONS)
target_compile_options(sh4_msgina_objs PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wno-aligned-new>)
target_include_directories(sh4_msgina_objs PRIVATE ${MSGINA_DIR} ${ATL_DIR} ${CPP_INCLUDE}
    ${PSEH_INCLUDE})
set_target_properties(sh4_msgina_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_msgina_objs psdk xdk)

sh4_pe_module(msgina
    DLL
    FILE msgina.dll
    BASE 0x73590000
    ENTRY __DllMainCRTStartup
    SUBSYSTEM windows
    SPEC ${MSGINA_DIR}/msgina.spec
    OBJECTS sh4_msgina_objs
    LIBRARIES sh4_um_crtinit sh4_um_cpprt sh4_um_wine sh4_um_uuid sh4_um_pseh
    IMPORTS advapi32 user32 gdi32 userenv msvcrt kernel32 ntdll
    DELAY_IMPORTS secur32
    RESOURCES ${MSGINA_DIR}/msgina.rc)

#
# winlogon.exe (the logon process: window station and desktops, the
# services and the LSA, the GINA, the secure attention sequence, logoff
# and shut down, the screen saver)
#
set(WINLOGON_DIR ${REACTOS_SOURCE_DIR}/base/system/winlogon)
sh4_sources_from(WINLOGON_SOURCE ${WINLOGON_DIR}/CMakeLists.txt)
add_library(sh4_winlogon_objs OBJECT ${WINLOGON_SOURCE} ${GEN}/winreg_s.c)
target_include_directories(sh4_winlogon_objs PRIVATE ${WINLOGON_DIR} ${GEN} ${PSEH_INCLUDE})
set_target_properties(sh4_winlogon_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_winlogon_objs psdk xdk)

sh4_pe_module(winlogon
    FILE winlogon.exe
    BASE 0x01000000
    ENTRY _WinMainCRTStartup
    SUBSYSTEM windows
    OBJECTS sh4_winlogon_objs
    LIBRARIES sh4_um_winmaincrt sh4_um_crtinit sh4_um_wine sh4_um_pseh
    IMPORTS user32 advapi32 userenv secur32 rpcrt4 mpr msvcrt kernel32 ntdll
    RESOURCES ${WINLOGON_DIR}/winlogon.rc)

#
# userinit.exe (the user's settings, then the shell)
#
set(USERINIT_DIR ${REACTOS_SOURCE_DIR}/base/system/userinit)
sh4_sources_from(USERINIT_SOURCE ${USERINIT_DIR}/CMakeLists.txt)
add_library(sh4_userinit_objs OBJECT ${USERINIT_SOURCE})
target_compile_definitions(sh4_userinit_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_userinit_objs PRIVATE ${USERINIT_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_userinit_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_userinit_objs psdk xdk)

sh4_pe_module(userinit
    FILE userinit.exe
    BASE 0x01000000
    ENTRY _wWinMainCRTStartup
    SUBSYSTEM windows
    OBJECTS sh4_userinit_objs
    LIBRARIES sh4_um_crtinit sh4_um_wine
    IMPORTS advapi32 userenv gdi32 user32 msvcrt kernel32 ntdll
    RESOURCES ${USERINIT_DIR}/userinit.rc)

#
# ntmarta.dll (advapi32's provider of SetSecurityInfo and the other access
# control calls on named objects; winlogon's logoff gives its thread a
# security descriptor through it)
#
set(NTMARTA_DIR ${WIN32_DIR}/ntmarta)
add_library(sh4_ntmarta_objs OBJECT ${NTMARTA_DIR}/ntmarta.c)
target_compile_definitions(sh4_ntmarta_objs PRIVATE UNICODE _UNICODE)
target_include_directories(sh4_ntmarta_objs PRIVATE ${NTMARTA_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_ntmarta_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_ntmarta_objs psdk xdk)

sh4_pe_module(ntmarta
    DLL
    FILE ntmarta.dll
    BASE 0x72060000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${NTMARTA_DIR}/ntmarta.spec
    OBJECTS sh4_ntmarta_objs
    LIBRARIES sh4_um_wine
    IMPORTS user32 advapi32 msvcrt kernel32 ntdll
    RESOURCES ${NTMARTA_DIR}/ntmarta.rc)
