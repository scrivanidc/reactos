#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the spreadsheet (ROADMAP-SH4.md stage 8)
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# sheet.exe, a program of the port: main.c the window, calc.c the cells
# and formulas, file.c the native format and CSV, xlsx.c Excel workbooks
# (with the minizip of boot/sh4/shellext and the zlib of boot/sh4/imaging).
# tests/calctest.c and tests/xlsxtest.c test them on the build host (see
# their headers); they are not built here.
#
include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

# sheet.rc finds the drawn sheet.ico through this include directory
set(SHEET_ICON ${CMAKE_CURRENT_BINARY_DIR}/sheet.ico)
add_custom_command(
    OUTPUT ${SHEET_ICON}
    COMMAND python3 -I ${CMAKE_CURRENT_SOURCE_DIR}/mkicon.py ${SHEET_ICON}
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/mkicon.py
    COMMENT "Making sheet.ico"
    VERBATIM)

set(SHEET_ZLIB_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/3rdparty/zlib)
add_library(sh4_sheet_objs OBJECT main.c calc.c file.c xlsx.c)
target_include_directories(sh4_sheet_objs PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_BINARY_DIR} ${REACTOS_SOURCE_DIR}/sdk/include/reactos/libs/zlib
    ${SHEET_ZLIB_DIR}/contrib/minizip)
target_compile_definitions(sh4_sheet_objs PRIVATE UNICODE _UNICODE)
target_compile_options(sh4_sheet_objs PRIVATE -O2)
set_target_properties(sh4_sheet_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_sheet_objs psdk xdk)

sh4_pe_module(sheet
    FILE sheet.exe
    BASE 0x01000000
    ENTRY _WinMainCRTStartup
    SUBSYSTEM windows
    OBJECTS sh4_sheet_objs sh4_um_minizip sh4_um_zlib
    LIBRARIES sh4_um_crtinit sh4_um_winmaincrt
    IMPORTS comctl32 comdlg32 gdi32 user32 msvcrt kernel32
    OLDNAMES
    RESOURCES ${CMAKE_CURRENT_SOURCE_DIR}/sheet.rc
    RC_DEPENDS ${SHEET_ICON})
