#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build dchello.exe (native test program, smss initial command)
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

add_library(sh4_dchello_objs OBJECT dchello.c)
set_target_properties(sh4_dchello_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_dchello_objs psdk xdk)

set(DCHELLO_OBJECTS $<TARGET_OBJECTS:sh4_dchello_objs>)

# Imports from ntdll.dll
set(DCHELLO_IDATA ${CMAKE_CURRENT_BINARY_DIR}/imports_ntdll.S)
set(DCHELLO_IDATA_OBJ ${CMAKE_CURRENT_BINARY_DIR}/imports_ntdll.obj)
add_custom_command(
    OUTPUT ${DCHELLO_IDATA}
    COMMAND python3 ${SH4_PE_DIR}/gen-idata.py --nm ${SH4_ELF_NM}
            --dll ntdll.dll --def ${NTDLL_IMPLIB_DEF} --output ${DCHELLO_IDATA} --terminator
            ${DCHELLO_OBJECTS}
    DEPENDS ${DCHELLO_OBJECTS} sh4_dchello_objs ntdll_implib_def ${NTDLL_IMPLIB_DEF}
            ${SH4_PE_DIR}/gen-idata.py
    COMMAND_EXPAND_LISTS
    VERBATIM)
sh4_pe_assemble(${DCHELLO_IDATA_OBJ} ${DCHELLO_IDATA})

set(DCHELLO_PE ${CMAKE_CURRENT_BINARY_DIR}/dchello.exe)
set(DCHELLO_PE_STRIPPED ${CMAKE_CURRENT_BINARY_DIR}/dchello.stripped.exe)
set(DCHELLO_PE_STRIPPED ${DCHELLO_PE_STRIPPED} PARENT_SCOPE)

add_custom_command(
    OUTPUT ${DCHELLO_PE} ${DCHELLO_PE_STRIPPED}
    COMMAND ${SH4_PE_LD}
        -T ${SH4_PE_LDSCRIPT}
        --subsystem native
        --image-base 0x00400000
        --section-alignment 0x1000 --file-alignment 0x200
        --entry _NtProcessStartup
        --dynamicbase
        -Map ${CMAKE_CURRENT_BINARY_DIR}/dchello.map
        -o ${DCHELLO_PE}
        ${DCHELLO_IDATA_OBJ}
        -b elf32-shl
        ${DCHELLO_OBJECTS}
        ${SH4_USER_LIBGCC}
    COMMAND ${SH4_PE_OBJCOPY} --strip-debug --remove-section=.comment
        ${DCHELLO_PE} ${DCHELLO_PE_STRIPPED}
    DEPENDS ${DCHELLO_IDATA_OBJ} ${DCHELLO_OBJECTS} sh4_dchello_objs ${SH4_PE_LDSCRIPT}
    COMMAND_EXPAND_LISTS
    VERBATIM
    COMMENT "Linking dchello.exe (PE)")

add_custom_target(dchello_pe DEPENDS ${DCHELLO_PE_STRIPPED})
