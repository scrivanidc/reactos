#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the drivers loaded from the SD card (System32\drivers)
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# Kernel-mode PE images, linked like the user-mode ones (boot/sh4/pe) but
# with the kernel ABI, importing from ntoskrnl.exe and hal.dll.
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

# null.sys: \Device\Null and \Device\Zero, the first one to load
set(NULL_DIR ${REACTOS_SOURCE_DIR}/drivers/base/null)
add_library(sh4_null_objs OBJECT ${NULL_DIR}/null.c)
target_compile_options(sh4_null_objs PRIVATE ${SH4_KERNEL_OPTIONS})
add_dependencies(sh4_null_objs xdk psdk)

sh4_pe_module(null
    KERNEL
    FILE null.sys
    BASE 0x00010000
    ENTRY _DriverEntry
    SUBSYSTEM native
    OBJECTS sh4_null_objs
    IMPORTS ntoskrnl hal
    RESOURCES ${NULL_DIR}/null.rc)

# dcvideo.sys: the video device of the PowerVR2 framebuffer
add_library(sh4_dcvideo_objs OBJECT ${REACTOS_SOURCE_DIR}/drivers/video/dcvideo/dcvideo.c)
target_compile_options(sh4_dcvideo_objs PRIVATE ${SH4_KERNEL_OPTIONS})
add_dependencies(sh4_dcvideo_objs xdk psdk)

sh4_pe_module(dcvideo
    KERNEL
    FILE dcvideo.sys
    BASE 0x00010000
    ENTRY _DriverEntry
    SUBSYSTEM native
    OBJECTS sh4_dcvideo_objs
    IMPORTS ntoskrnl hal)

# dcmaple.sys: keyboard, mouse and controller on the Maple bus
add_library(sh4_dcmaple_objs OBJECT ${REACTOS_SOURCE_DIR}/drivers/input/dcmaple/dcmaple.c)
target_compile_options(sh4_dcmaple_objs PRIVATE ${SH4_KERNEL_OPTIONS})
add_dependencies(sh4_dcmaple_objs xdk psdk)

sh4_pe_module(dcmaple
    KERNEL
    FILE dcmaple.sys
    BASE 0x00010000
    ENTRY _DriverEntry
    SUBSYSTEM native
    OBJECTS sh4_dcmaple_objs
    IMPORTS ntoskrnl hal)

# dcaica.sys: wave output on the AICA sound processor (\Device\WaveOut0),
# for dcaica.drv (boot/sh4/media)
add_library(sh4_dcaica_objs OBJECT ${REACTOS_SOURCE_DIR}/drivers/sound/dcaica/dcaica.c)
target_compile_options(sh4_dcaica_objs PRIVATE ${SH4_KERNEL_OPTIONS})
add_dependencies(sh4_dcaica_objs xdk psdk)

sh4_pe_module(dcaica
    KERNEL
    FILE dcaica.sys
    BASE 0x00010000
    ENTRY _DriverEntry
    SUBSYSTEM native
    OBJECTS sh4_dcaica_objs
    IMPORTS ntoskrnl hal)

# npfs.sys: the named pipe file system (\Device\NamedPipe). COM between
# apartments and processes and local RPC run over named pipes; without it
# every pipe server failed to listen
set(NPFS_DIR ${REACTOS_SOURCE_DIR}/drivers/filesystems/npfs)
sh4_sources_from(NPFS_SOURCE ${NPFS_DIR}/CMakeLists.txt)
add_library(sh4_npfs_objs OBJECT ${NPFS_SOURCE})
target_compile_options(sh4_npfs_objs PRIVATE ${SH4_KERNEL_OPTIONS})
target_include_directories(sh4_npfs_objs PRIVATE ${NPFS_DIR}
    ${REACTOS_SOURCE_DIR}/sdk/lib/pseh/include)
add_dependencies(sh4_npfs_objs xdk psdk)

sh4_pe_module(npfs
    KERNEL
    FILE npfs.sys
    BASE 0x00010000
    ENTRY _DriverEntry
    SUBSYSTEM native
    OBJECTS sh4_npfs_objs
    ARCHIVES pseh
    IMPORTS ntoskrnl hal
    RESOURCES ${NPFS_DIR}/npfs.rc)

# cdfs.sys: the CD file system (drivers/filesystems/cdfs, unchanged), for the
# disc in the GD-ROM drive; dcwin32 loads it when the drive is there. The
# kernel exports no memcmp on SH-4: the CRT's own goes in.
set(CDFS_DIR ${REACTOS_SOURCE_DIR}/drivers/filesystems/cdfs)
sh4_sources_from(CDFS_SOURCE ${CDFS_DIR}/CMakeLists.txt)
add_library(sh4_cdfs_objs OBJECT ${CDFS_SOURCE}
    ${REACTOS_SOURCE_DIR}/sdk/lib/crt/mem/memcmp.c)
# cdfs has non-static __inline functions (gnu89 semantics, as ReactOS builds it)
target_compile_options(sh4_cdfs_objs PRIVATE ${SH4_KERNEL_OPTIONS} -fgnu89-inline)
target_include_directories(sh4_cdfs_objs PRIVATE ${CDFS_DIR}
    ${REACTOS_SOURCE_DIR}/sdk/lib/pseh/include)
add_dependencies(sh4_cdfs_objs xdk psdk)

sh4_pe_module(cdfs
    KERNEL
    FILE cdfs.sys
    BASE 0x00010000
    ENTRY _DriverEntry
    SUBSYSTEM native
    OBJECTS sh4_cdfs_objs
    ARCHIVES pseh
    IMPORTS ntoskrnl hal
    RESOURCES ${CDFS_DIR}/cdfs.rc)
