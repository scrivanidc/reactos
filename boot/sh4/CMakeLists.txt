#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the Dreamcast boot image (1ST_READ.BIN) and a bootable CDI
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# Built from the root CMakeLists.txt with -DARCH=sh4 (see PORTING-SH4.md):
#   ninja dcldr   -> boot/sh4/dcldr.elf and dcldr.bin
#   ninja cdi     -> reactosYYYYMMDD_HHMM.cdi in DC_OUTPUT_DIR
#
# Phase 1b image: the boot stub, the kernel entry (ntoskrnl/ke/sh4), the HAL
# (hal/halsh4) and the generic framebuffer boot video driver linked together.
# Loading them as separate PE images comes with FreeLoader in phase 3.
#

set(SCRAMBLE "$ENV{HOME}/bin/scramble" CACHE FILEPATH "Dreamcast 1ST_READ.BIN scrambler")
set(MAKEIP "$ENV{HOME}/bin/makeip" CACHE FILEPATH "Dreamcast IP.BIN generator")
set(CDI4DC "" CACHE FILEPATH "ISO to self-boot CDI converter (cdi4dc)")
set(DC_OUTPUT_DIR "${CMAKE_BINARY_DIR}/cdi" CACHE PATH "Directory receiving the CDI images")

# Everything in this image runs in kernel mode: atomics mask interrupts
# (soft-imask) instead of using gUSA sequences (see intrin_sh4.h)
# and no FPU code at all: GCC otherwise uses FPU registers as spill space
# and saves the FPU argument registers in variadic functions, which would
# trap with SR.FD set and clobber user FPU state. The Renesas calling
# convention passes variadic arguments on the stack, and single-only mode
# removes the FPSCR precision switches around calls; with every FPU register
# reserved, kernel code contains no FPU instruction at all.
set(SH4_KERNEL_NO_FPU_OPTIONS -m4-single-only -mrenesas -ffixed-fr0 -ffixed-fr1 -ffixed-fr2 -ffixed-fr3 -ffixed-fr4 -ffixed-fr5 -ffixed-fr6 -ffixed-fr7 -ffixed-fr8 -ffixed-fr9 -ffixed-fr10 -ffixed-fr11 -ffixed-fr12 -ffixed-fr13 -ffixed-fr14 -ffixed-fr15 -ffixed-fpul)
set(SH4_IMAGE_OPTIONS
    ${SH4_KERNEL_NO_FPU_OPTIONS}
    -Wno-dangling-pointer
    -matomic-model=soft-imask
    -ffunction-sections
    -fdata-sections
    -fno-asynchronous-unwind-tables)

# Reuse the FreeLoader 8x16 VGA font: drop its includes and NT type names
set(FONT_SOURCE_FILE "${REACTOS_SOURCE_DIR}/boot/freeldr/freeldr/arch/vgafont.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${FONT_SOURCE_FILE}")
file(READ "${FONT_SOURCE_FILE}" FONT_SOURCE)
string(REGEX REPLACE "#include[^\n]*\n" "" FONT_SOURCE "${FONT_SOURCE}")
string(REPLACE "UCHAR" "unsigned char" FONT_SOURCE "${FONT_SOURCE}")
string(REPLACE "CHAR_HEIGHT" "16" FONT_SOURCE "${FONT_SOURCE}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/vgafont_data.c"
     "/* Generated from boot/freeldr/freeldr/arch/vgafont.c - do not edit */\n${FONT_SOURCE}")

# Kernel subset
add_library(sh4_ntos OBJECT
    ${REACTOS_SOURCE_DIR}/ntoskrnl/ke/sh4/boot.S
    ${REACTOS_SOURCE_DIR}/ntoskrnl/ke/sh4/kiinit.c
    ${REACTOS_SOURCE_DIR}/ntoskrnl/ke/sh4/trap.S
    ${REACTOS_SOURCE_DIR}/ntoskrnl/ke/sh4/trapc.c
    ${REACTOS_SOURCE_DIR}/ntoskrnl/ke/sh4/cache.c
    ${REACTOS_SOURCE_DIR}/ntoskrnl/ke/sh4/cachea.S
    ${REACTOS_SOURCE_DIR}/ntoskrnl/ke/sh4/bringup.c
    ${REACTOS_SOURCE_DIR}/ntoskrnl/ke/config.c)
target_include_directories(sh4_ntos PRIVATE
    ${REACTOS_SOURCE_DIR}/ntoskrnl/include
    ${REACTOS_BINARY_DIR}/ntoskrnl/include
    ${REACTOS_SOURCE_DIR}/sdk/include/reactos/drivers
    ${REACTOS_SOURCE_DIR}/sdk/lib/rtl
    ${REACTOS_SOURCE_DIR}/sdk/lib/cmlib
    ${REACTOS_SOURCE_DIR}/sdk/lib/drivers/arbiter)
target_compile_definitions(sh4_ntos PRIVATE _NTOSKRNL_ _NTSYSTEM_ NTDDI_VERSION=0x05020400)
target_compile_options(sh4_ntos PRIVATE ${SH4_IMAGE_OPTIONS})
add_dependencies(sh4_ntos xdk psdk bugcodes)

# HAL subset
add_library(sh4_hal OBJECT
    ${REACTOS_SOURCE_DIR}/hal/halsh4/generic/halinit.c
    ${REACTOS_SOURCE_DIR}/hal/halsh4/generic/bus.c
    ${REACTOS_SOURCE_DIR}/hal/halsh4/generic/display.c
    ${REACTOS_SOURCE_DIR}/hal/halsh4/generic/irql.c
    ${REACTOS_SOURCE_DIR}/hal/halsh4/generic/timer.c)
target_include_directories(sh4_hal PRIVATE ${REACTOS_SOURCE_DIR}/hal/halsh4/include)
target_compile_definitions(sh4_hal PRIVATE _NTHALDLL_ _NTHAL_)
target_compile_options(sh4_hal PRIVATE ${SH4_IMAGE_OPTIONS})
add_dependencies(sh4_hal xdk psdk bugcodes)

# Generic linear framebuffer boot video driver, unchanged
set(BOOTVID_DIR ${REACTOS_SOURCE_DIR}/drivers/base/bootvid)
add_library(sh4_bootvid OBJECT
    ${BOOTVID_DIR}/framebuf/bootvid.c
    ${BOOTVID_DIR}/common.c
    ${BOOTVID_DIR}/console.c
    ${BOOTVID_DIR}/fontdata.c)
target_include_directories(sh4_bootvid PRIVATE ${BOOTVID_DIR})
target_compile_definitions(sh4_bootvid PRIVATE "MODULE_HEADER=\"framebuf/framebuf.h\"")
target_compile_options(sh4_bootvid PRIVATE ${SH4_IMAGE_OPTIONS})
add_dependencies(sh4_bootvid xdk psdk bugcodes)

# Boot stub and final image
add_executable(dcldr
    startup.S
    dcldr.c
    video.c
    fbcon.c
    rtl.c
    loader.c
    "${CMAKE_CURRENT_BINARY_DIR}/vgafont_data.c"
    $<TARGET_OBJECTS:sh4_ntos>
    $<TARGET_OBJECTS:sh4_hal>
    $<TARGET_OBJECTS:sh4_bootvid>)
add_dependencies(dcldr xdk psdk bugcodes)

set_target_properties(dcldr PROPERTIES SUFFIX ".elf")

target_include_directories(dcldr PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")

# The stub needs no SEH and calls its own freestanding runtime
set_source_files_properties(startup.S dcldr.c video.c fbcon.c rtl.c
    PROPERTIES COMPILE_OPTIONS "-ffreestanding;-fno-tree-loop-distribute-patterns")

target_compile_options(dcldr PRIVATE ${SH4_IMAGE_OPTIONS} -fno-ident)

target_link_options(dcldr PRIVATE
    -m4-single-only
    -nostdlib
    "-T${CMAKE_CURRENT_SOURCE_DIR}/dcldr.ld"
    -Wl,--gc-sections
    -Wl,--no-warn-rwx-segments
    "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/dcldr.map")

set_property(TARGET dcldr APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/dcldr.ld")

target_link_libraries(dcldr PRIVATE gcc)

add_custom_command(TARGET dcldr POST_BUILD
    COMMAND "${CMAKE_OBJCOPY}" -O binary "$<TARGET_FILE:dcldr>" "${CMAKE_CURRENT_BINARY_DIR}/dcldr.bin"
    COMMENT "Extracting dcldr.bin")

add_custom_target(cdi
    COMMAND "${CMAKE_COMMAND}" -E env
            "SCRAMBLE=${SCRAMBLE}" "MAKEIP=${MAKEIP}" "CDI4DC=${CDI4DC}"
            sh "${CMAKE_CURRENT_SOURCE_DIR}/mkcdi.sh"
            "${CMAKE_CURRENT_BINARY_DIR}/dcldr.bin"
            "${CMAKE_CURRENT_BINARY_DIR}/disc"
            "${DC_OUTPUT_DIR}"
    DEPENDS dcldr
    USES_TERMINAL
    COMMENT "Building the self-boot CDI")

# Generic kernel sources (phase 2c)
add_subdirectory(ntos)
