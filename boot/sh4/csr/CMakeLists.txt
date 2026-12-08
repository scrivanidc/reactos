#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the Windows subsystem server for SH-4: csrss.exe,
#              csrsrv.dll and basesrv.dll
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# The sources of subsystems/csr and subsystems/win/basesrv, unchanged.
# winsrv (USER and console servers) needs win32k and is left out: the
# registry starts csrss with basesrv only (boot/sh4/dreamcast.inf).
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

set(CSR_DIR ${REACTOS_SOURCE_DIR}/subsystems/csr)
set(BASESRV_DIR ${REACTOS_SOURCE_DIR}/subsystems/win/basesrv)
set(SUBSYS_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/reactos/subsys)
set(PSEH_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/lib/pseh/include)

# csrsrv.dll (with smlib)
add_library(sh4_csrsrv_objs OBJECT
    ${CSR_DIR}/csrsrv/api.c
    ${CSR_DIR}/csrsrv/init.c
    ${CSR_DIR}/csrsrv/procsup.c
    ${CSR_DIR}/csrsrv/server.c
    ${CSR_DIR}/csrsrv/session.c
    ${CSR_DIR}/csrsrv/thredsup.c
    ${CSR_DIR}/csrsrv/wait.c
    ${REACTOS_SOURCE_DIR}/sdk/lib/smlib/smclient.c)
target_include_directories(sh4_csrsrv_objs PRIVATE
    ${CSR_DIR}/csrsrv ${REACTOS_SOURCE_DIR}/sdk/lib/smlib ${SUBSYS_INCLUDE} ${PSEH_INCLUDE})
set_target_properties(sh4_csrsrv_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_csrsrv_objs psdk xdk bugcodes)

sh4_pe_module(csrsrv
    DLL
    FILE csrsrv.dll
    BASE 0x79b10000
    ENTRY _DllMain
    SUBSYSTEM native
    SPEC ${CSR_DIR}/csrsrv/csrsrv.spec
    OBJECTS sh4_csrsrv_objs sh4_um_pseh
    IMPORTS ntdll)

# basesrv.dll
add_library(sh4_basesrv_objs OBJECT
    ${BASESRV_DIR}/appcompat.c
    ${BASESRV_DIR}/dosdev.c
    ${BASESRV_DIR}/init.c
    ${BASESRV_DIR}/proc.c
    ${BASESRV_DIR}/sndsntry.c
    ${BASESRV_DIR}/vdm.c
    ${BASESRV_DIR}/nls.c)
target_include_directories(sh4_basesrv_objs PRIVATE ${BASESRV_DIR} ${SUBSYS_INCLUDE} ${PSEH_INCLUDE})
target_compile_definitions(sh4_basesrv_objs PRIVATE UNICODE _UNICODE)
set_target_properties(sh4_basesrv_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_basesrv_objs psdk xdk bugcodes)

sh4_pe_module(basesrv
    DLL
    FILE basesrv.dll
    BASE 0x79ae0000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${BASESRV_DIR}/basesrv.spec
    OBJECTS sh4_basesrv_objs sh4_um_pseh
    IMPORTS csrsrv ntdll)

# csrss.exe
add_library(sh4_csrss_objs OBJECT
    ${CSR_DIR}/csrss/csrss.c
    ${REACTOS_SOURCE_DIR}/sdk/lib/nt/entry_point.c)
target_include_directories(sh4_csrss_objs PRIVATE ${SUBSYS_INCLUDE})
set_target_properties(sh4_csrss_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_csrss_objs psdk xdk bugcodes)

sh4_pe_module(csrss
    FILE csrss.exe
    BASE 0x4a680000
    ENTRY _NtProcessStartup
    SUBSYSTEM native
    OBJECTS sh4_csrss_objs
    IMPORTS csrsrv ntdll)
