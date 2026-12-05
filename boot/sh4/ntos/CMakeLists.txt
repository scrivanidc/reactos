#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Compile the generic ntoskrnl sources for SH-4 (phase 2c)
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# Phase 2c brings the generic kernel into the SH-4 image. This directory
# reuses the source lists of ntoskrnl/ntos.cmake (in its own directory scope,
# so its definitions do not leak into the boot stub) and builds them as an
# object library with the kernel-mode code generation options.
#

include(${REACTOS_SOURCE_DIR}/ntoskrnl/ntos.cmake)

add_library(sh4_ntos_full OBJECT EXCLUDE_FROM_ALL ${SOURCE})
target_include_directories(sh4_ntos_full PRIVATE
    ${REACTOS_SOURCE_DIR}/ntoskrnl/include
    ${REACTOS_SOURCE_DIR}/ntoskrnl/include/internal
    ${REACTOS_SOURCE_DIR}/ntoskrnl
    ${REACTOS_SOURCE_DIR}/sdk/lib/cmlib
    ${REACTOS_SOURCE_DIR}/sdk/lib/drivers/arbiter
    ${REACTOS_SOURCE_DIR}/sdk/include/reactos/libs)
target_compile_options(sh4_ntos_full PRIVATE ${SH4_IMAGE_OPTIONS})
add_dependencies(sh4_ntos_full xdk psdk bugcodes)
