#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build smss.exe for SH-4 (native user mode)
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# base/system/smss with sdk/lib/nt (NtProcessStartup), smlib and the
# user-mode PSEH runtime. Everything else comes from ntdll.dll: the import
# table covers the symbols the objects leave undefined that ntdll exports
# (pe/gen-idata.py).
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

set(SMSS_DIR ${REACTOS_SOURCE_DIR}/base/system/smss)

add_library(sh4_smss_objs OBJECT
    ${SMSS_DIR}/crashdmp.c
    ${SMSS_DIR}/pagefile.c
    ${SMSS_DIR}/sminit.c
    ${SMSS_DIR}/smloop.c
    ${SMSS_DIR}/smsbapi.c
    ${SMSS_DIR}/smsessn.c
    ${SMSS_DIR}/smsubsys.c
    ${SMSS_DIR}/smutil.c
    ${SMSS_DIR}/smss.c
    ${REACTOS_SOURCE_DIR}/sdk/lib/nt/entry_point.c
    ${REACTOS_SOURCE_DIR}/sdk/lib/smlib/smclient.c)
target_include_directories(sh4_smss_objs PRIVATE
    ${SMSS_DIR}
    ${REACTOS_SOURCE_DIR}/sdk/lib/smlib
    ${REACTOS_SOURCE_DIR}/sdk/include/reactos/subsys
    ${REACTOS_SOURCE_DIR}/sdk/lib/pseh/include)
set_target_properties(sh4_smss_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_smss_objs psdk xdk)

# The user-mode PSEH runtime objects (built for ntdll)
set(SMSS_OBJECTS $<TARGET_OBJECTS:sh4_smss_objs> $<TARGET_OBJECTS:sh4_um_pseh>)

# Imports from ntdll.dll
set(SMSS_IDATA ${CMAKE_CURRENT_BINARY_DIR}/imports_ntdll.S)
set(SMSS_IDATA_OBJ ${CMAKE_CURRENT_BINARY_DIR}/imports_ntdll.obj)
add_custom_command(
    OUTPUT ${SMSS_IDATA}
    COMMAND python3 ${SH4_PE_DIR}/gen-idata.py --nm ${SH4_ELF_NM}
            --dll ntdll.dll --def ${NTDLL_IMPLIB_DEF} --output ${SMSS_IDATA} --terminator
            ${SMSS_OBJECTS}
    DEPENDS ${SMSS_OBJECTS} sh4_smss_objs sh4_um_pseh ntdll_implib_def ${NTDLL_IMPLIB_DEF}
            ${SH4_PE_DIR}/gen-idata.py
    COMMAND_EXPAND_LISTS
    VERBATIM)
sh4_pe_assemble(${SMSS_IDATA_OBJ} ${SMSS_IDATA})

set(SMSS_PE ${CMAKE_CURRENT_BINARY_DIR}/smss.exe)
set(SMSS_PE_STRIPPED ${CMAKE_CURRENT_BINARY_DIR}/smss.stripped.exe)
set(SMSS_PE_STRIPPED ${SMSS_PE_STRIPPED} PARENT_SCOPE)

add_custom_command(
    OUTPUT ${SMSS_PE} ${SMSS_PE_STRIPPED}
    COMMAND ${SH4_PE_LD}
        -T ${SH4_PE_LDSCRIPT}
        --subsystem native
        --image-base 0x48580000
        --section-alignment 0x1000 --file-alignment 0x200
        --entry _NtProcessStartup
        --dynamicbase
        -Map ${CMAKE_CURRENT_BINARY_DIR}/smss.map
        -o ${SMSS_PE}
        ${SMSS_IDATA_OBJ}
        -b elf32-shl
        ${SMSS_OBJECTS}
        ${SH4_USER_LIBGCC}
    COMMAND ${SH4_PE_OBJCOPY} --strip-debug --remove-section=.comment
        ${SMSS_PE} ${SMSS_PE_STRIPPED}
    DEPENDS ${SMSS_IDATA_OBJ} ${SMSS_OBJECTS} sh4_smss_objs sh4_um_pseh ${SH4_PE_LDSCRIPT}
    COMMAND_EXPAND_LISTS
    VERBATIM
    COMMENT "Linking smss.exe (PE)")

add_custom_target(smss_pe DEPENDS ${SMSS_PE_STRIPPED})
