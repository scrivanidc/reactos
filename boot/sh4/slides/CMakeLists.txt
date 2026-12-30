#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the presentation program (ROADMAP-SH4.md stage 8)
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# slides.exe, a program of the port: main.c the window and the show,
# render.c the drawing of a slide, doc.c the slides and their file (with
# the minizip of boot/sh4/shellext and the zlib of boot/sh4/imaging),
# picture.c PNG, BMP and JPEG (libjpeg.dll of boot/sh4/imaging).
# tests/pictest.c tests picture.c and doc.c on the build host (see its
# header); it is not built here.
#
include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

# slides.rc finds the drawn slides.ico through this include directory
set(SLIDES_ICON ${CMAKE_CURRENT_BINARY_DIR}/slides.ico)
add_custom_command(
    OUTPUT ${SLIDES_ICON}
    COMMAND python3 -I ${CMAKE_CURRENT_SOURCE_DIR}/mkicon.py ${SLIDES_ICON}
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/mkicon.py
    COMMENT "Making slides.ico"
    VERBATIM)

set(SLIDES_ZLIB_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/3rdparty/zlib)
set(SLIDES_LIBS_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/reactos/libs)
add_library(sh4_slides_objs OBJECT main.c render.c doc.c picture.c pptx.c)
target_include_directories(sh4_slides_objs PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_BINARY_DIR} ${SLIDES_LIBS_INCLUDE}/zlib ${SLIDES_LIBS_INCLUDE}/libjpeg
    ${SLIDES_ZLIB_DIR}/contrib/minizip)
target_compile_definitions(sh4_slides_objs PRIVATE UNICODE _UNICODE)
target_compile_options(sh4_slides_objs PRIVATE -O2)
set_target_properties(sh4_slides_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_slides_objs psdk xdk)

sh4_pe_module(slides
    FILE slides.exe
    BASE 0x01000000
    ENTRY _WinMainCRTStartup
    SUBSYSTEM windows
    OBJECTS sh4_slides_objs sh4_um_minizip sh4_um_zlib
    LIBRARIES sh4_um_crtinit sh4_um_winmaincrt
    IMPORTS libjpeg comctl32 comdlg32 gdi32 user32 msvcrt kernel32
    OLDNAMES
    RESOURCES ${CMAKE_CURRENT_SOURCE_DIR}/slides.rc
    RC_DEPENDS ${SLIDES_ICON})
