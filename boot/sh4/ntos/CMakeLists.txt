#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Compile the kernel for SH-4
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# Reuses the source lists of ntoskrnl/ntos.cmake (in its own directory scope,
# so its definitions do not leak into the boot stub), including the ke/sh4,
# mm/ARM3/sh4 and kd64/sh4 architecture code, and builds them as an object
# library with the kernel-mode code generation options. boot/sh4 links it
# into the boot image.
#

include(${REACTOS_SOURCE_DIR}/ntoskrnl/ntos.cmake)

add_library(sh4_ntos_full OBJECT ${SOURCE} ${ASM_SOURCE})
target_include_directories(sh4_ntos_full PRIVATE
    ${REACTOS_SOURCE_DIR}/ntoskrnl/include
    ${REACTOS_SOURCE_DIR}/ntoskrnl/include/internal
    ${REACTOS_SOURCE_DIR}/ntoskrnl
    ${REACTOS_SOURCE_DIR}/sdk/lib/cmlib
    ${REACTOS_SOURCE_DIR}/sdk/lib/drivers/arbiter
    ${REACTOS_SOURCE_DIR}/sdk/include/reactos/libs)
target_compile_options(sh4_ntos_full PRIVATE ${SH4_IMAGE_OPTIONS})
add_dependencies(sh4_ntos_full xdk psdk bugcodes)

# Kernel-mode reader of the application compatibility database (the rest of
# dll/appcompat/apphelp is user mode)
add_library(sdbread_km STATIC ${REACTOS_SOURCE_DIR}/dll/appcompat/apphelp/sdbread.c)
target_compile_options(sdbread_km PRIVATE ${SH4_IMAGE_OPTIONS})
add_dependencies(sdbread_km psdk)
