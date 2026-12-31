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
# Phase 2c image: the boot stub (ELF, loaded by the boot ROM) carrying the
# kernel image ntoskrnl.exe (PE: ntoskrnl with ke/sh4, the HAL hal/halsh4 and
# the generic framebuffer boot video driver), which it loads and starts.
#

set(SCRAMBLE "$ENV{HOME}/bin/scramble" CACHE FILEPATH "Dreamcast 1ST_READ.BIN scrambler")
set(MAKEIP "$ENV{HOME}/bin/makeip" CACHE FILEPATH "Dreamcast IP.BIN generator")
set(CDI4DC "" CACHE FILEPATH "ISO to self-boot CDI converter (cdi4dc)")
set(DC_OUTPUT_DIR "${CMAKE_BINARY_DIR}/cdi" CACHE PATH "Directory receiving the CDI images")

# Everything here runs in kernel mode; sdk/cmake/gcc.cmake applies the
# kernel-mode ABI (no FPU code, soft-imask atomics) to every target.
# The boot stub (ELF) drops unused code with --gc-sections:
set(SH4_IMAGE_OPTIONS
    -ffunction-sections
    -fdata-sections
    -fno-asynchronous-unwind-tables)

# The kernel image (PE): one PE section per function or variable would
# waste a page each, so no -ffunction-sections/-fdata-sections there
set(SH4_KERNEL_OPTIONS
    -fno-asynchronous-unwind-tables
    -fno-ident)

# Where the boot stub loads ntoskrnl.exe (P1, 4 MB into main memory, above
# the boot stub and the images it carries)
set(SH4_KERNEL_IMAGE_BASE 0x8C400000)

# Reuse the FreeLoader 8x16 VGA font: drop its includes and NT type names
set(FONT_SOURCE_FILE "${REACTOS_SOURCE_DIR}/boot/freeldr/freeldr/arch/vgafont.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${FONT_SOURCE_FILE}")
file(READ "${FONT_SOURCE_FILE}" FONT_SOURCE)
string(REGEX REPLACE "#include[^\n]*\n" "" FONT_SOURCE "${FONT_SOURCE}")
string(REPLACE "UCHAR" "unsigned char" FONT_SOURCE "${FONT_SOURCE}")
string(REPLACE "CHAR_HEIGHT" "16" FONT_SOURCE "${FONT_SOURCE}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/vgafont_data.c"
     "/* Generated from boot/freeldr/freeldr/arch/vgafont.c - do not edit */\n${FONT_SOURCE}")

# HAL
add_library(sh4_hal OBJECT
    ${REACTOS_SOURCE_DIR}/hal/halsh4/generic/halinit.c
    ${REACTOS_SOURCE_DIR}/hal/halsh4/generic/bus.c
    ${REACTOS_SOURCE_DIR}/hal/halsh4/generic/display.c
    ${REACTOS_SOURCE_DIR}/hal/halsh4/generic/dma.c
    ${REACTOS_SOURCE_DIR}/hal/halsh4/generic/irql.c
    ${REACTOS_SOURCE_DIR}/hal/halsh4/generic/misc.c
    ${REACTOS_SOURCE_DIR}/hal/halsh4/generic/rtc.c
    ${REACTOS_SOURCE_DIR}/hal/halsh4/generic/spinlock.c
    ${REACTOS_SOURCE_DIR}/hal/halsh4/generic/system.c
    ${REACTOS_SOURCE_DIR}/hal/halsh4/generic/timer.c)
target_include_directories(sh4_hal PRIVATE
    ${REACTOS_SOURCE_DIR}/hal/halsh4/include
    ${REACTOS_SOURCE_DIR}/ntoskrnl/include)
target_compile_definitions(sh4_hal PRIVATE _NTHALDLL_ _NTHAL_)
target_compile_options(sh4_hal PRIVATE ${SH4_KERNEL_OPTIONS})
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
target_compile_options(sh4_bootvid PRIVATE ${SH4_KERNEL_OPTIONS})
add_dependencies(sh4_bootvid xdk psdk bugcodes)

# Boot disk drivers, linked into the kernel image and started as built-in
# drivers (IoCreateDriver): the SD card on the SCI port, the G1 bus (G1 ATA
# disk and GD-ROM drive)
add_library(sh4_drivers OBJECT
    ${REACTOS_SOURCE_DIR}/drivers/storage/dcsd/dcsd.c
    ${REACTOS_SOURCE_DIR}/drivers/storage/dcsd/sdspi.c
    ${REACTOS_SOURCE_DIR}/drivers/storage/dcg1/dcg1.c
    ${REACTOS_SOURCE_DIR}/drivers/storage/dcg1/g1bus.c)
target_compile_options(sh4_drivers PRIVATE ${SH4_KERNEL_OPTIONS})
add_dependencies(sh4_drivers xdk psdk bugcodes)

# FAT file system driver (drivers/filesystems/fastfat, unchanged), built in
# as well; its DriverEntry is renamed so that the kernel can start it
set(FASTFAT_DIR ${REACTOS_SOURCE_DIR}/drivers/filesystems/fastfat)
set(FASTFAT_SOURCES)
foreach(NAME acchksup allocsup cachesup cleanup close create devctrl deviosup
             dirctrl dirsup dumpsup ea easup fatdata fatinit fatprocssrc
             fileinfo filobsup flush fsctrl fspdisp lockctrl namesup pnp read
             resrcsup shutdown splaysup strucsup timesup verfysup volinfo
             workque write)
    list(APPEND FASTFAT_SOURCES ${FASTFAT_DIR}/${NAME}.c)
endforeach()
add_library(sh4_fastfat OBJECT ${FASTFAT_SOURCES})
target_include_directories(sh4_fastfat PRIVATE ${FASTFAT_DIR})
target_compile_definitions(sh4_fastfat PRIVATE DriverEntry=FatDriverEntry)
target_compile_options(sh4_fastfat PRIVATE ${SH4_KERNEL_OPTIONS})
add_dependencies(sh4_fastfat xdk psdk bugcodes)

# Linker script of every PE image: the default one with the ELF read-only
# sections merged into .rdata
set(SH4_PE_LDSCRIPT ${CMAKE_CURRENT_BINARY_DIR}/sh4pe.ld)
execute_process(
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/pe/gen-ldscript.py
            ${SH4_PE_LD} ${SH4_PE_LDSCRIPT}
    RESULT_VARIABLE SH4_PE_LDSCRIPT_RESULT)
if(NOT SH4_PE_LDSCRIPT_RESULT EQUAL 0)
    message(FATAL_ERROR "Cannot generate ${SH4_PE_LDSCRIPT}")
endif()

# Keyboard layout DLLs: everything win32k reads in .data
set(SH4_PE_LDSCRIPT_KBDLAYOUT ${CMAKE_CURRENT_BINARY_DIR}/sh4pe-kbdlayout.ld)
execute_process(
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/pe/gen-ldscript.py
            ${SH4_PE_LD} ${SH4_PE_LDSCRIPT_KBDLAYOUT} --kbdlayout
    RESULT_VARIABLE SH4_PE_LDSCRIPT_RESULT)
if(NOT SH4_PE_LDSCRIPT_RESULT EQUAL 0)
    message(FATAL_ERROR "Cannot generate ${SH4_PE_LDSCRIPT_KBDLAYOUT}")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             ${CMAKE_CURRENT_SOURCE_DIR}/pe/gen-ldscript.py)

# The kernel image: generic ntoskrnl sources, ke/sh4, the HAL, the boot
# video driver and the boot disk drivers linked into ntoskrnl.exe (sets
# NTOSKRNL_PE_STRIPPED)
add_subdirectory(ntos)

# Drivers loaded from the SD card
add_subdirectory(drivers)

# User mode: ntdll.dll, smss.exe and the dchello.exe test program (set
# NTDLL_PE_STRIPPED, NTDLL_IMPLIB_DEF, SMSS_PE_STRIPPED and DCHELLO_PE_STRIPPED)
add_subdirectory(ntdll)
add_subdirectory(smss)
add_subdirectory(dchello)

# Windows subsystem server: csrss.exe, csrsrv.dll, basesrv.dll
# (sh4_pe_module: SH4_PE_<name> global properties)
add_subdirectory(csr)

# Win32 base: kernel32.dll, and the dcwin32.exe test program
add_subdirectory(kernel32)

# GUI (phase 6): win32k.sys
add_subdirectory(win32k)
add_subdirectory(gui)

# The Win32 test program (imports user32 and gdi32)
add_subdirectory(dcwin32)
# The C runtime (msvcrt.dll) and the command processor (cmd.exe)
add_subdirectory(msvcrt)
add_subdirectory(cmd)

# The DLLs of explorer (common controls...)
add_subdirectory(cpprt)
add_subdirectory(desktop)
# COM: rpcrt4, combase, coml2, ole32, oleaut32
add_subdirectory(com)
# Shell: kernelbase_ros, shcore, shlwapi
add_subdirectory(shell)
# Control Panel, applets and accessories (ROADMAP-SH4.md)
add_subdirectory(apps)
# The imaging stack (gdiplus, windowscodecs and codecs), Paint and the
# image viewer (ROADMAP-SH4.md stage 3)
add_subdirectory(imaging)
# Display Properties and the shell extensions fontext and zipfldr
add_subdirectory(shellext)
# The command-line utilities (attrib, find, more, sort, xcopy...)
add_subdirectory(cmdutils)
# lsass, services.exe, rpcss and eventlog (ROADMAP-SH4.md stage 4)
add_subdirectory(services)
# winlogon, msgina, userinit and secur32: the logon (ROADMAP-SH4.md stage 4)
add_subdirectory(logon)
# svchost, Plug and Play, Device Manager, the system tools (stage 4)
add_subdirectory(system)
# winmm, msacm32, the wave mapper and the AICA wave driver (stage 6)
add_subdirectory(media)
# NDIS, the Broadband Adapter, TCP/IP, Winsock, DHCP and DNS (stage 7)
add_subdirectory(network)
# TLS, wininet, urlmon and the network tools (stage 7)
add_subdirectory(inet)
# The NetSurf web browser, from external sources (stage 7)
add_subdirectory(netsurf)
# Doom (doomgeneric), from external sources (stage 8)
add_subdirectory(doom)
# Simon Tatham's puzzles, from external sources (stage 8): they set
# DC_PUZZLES_MODULES, the programs of \SystemRoot\Puzzles
add_subdirectory(puzzles)
# WinBoard and Fairy-Max, from external sources (stage 8): \SystemRoot\WinBoard
add_subdirectory(winboard)
# PuTTY, PSFTP, PSCP and Plink, from external sources (stage 8): they set
# DC_PUTTY_MODULES, programs of System32
add_subdirectory(putty)
# Lua, from external sources (stage 8): DC_LUA_MODULES, programs of System32
add_subdirectory(lua)
# The spreadsheet, a program of the port (stage 8)
add_subdirectory(sheet)
# The presentation program, a program of the port (stage 8)
add_subdirectory(slides)
# The 7-Zip File Manager, from external sources (stage 8): DC_7ZIP_MODULES,
# programs of System32
add_subdirectory(7zip)
# Notepad++, from external sources (stage 8): \SystemRoot\Notepad++ with
# DC_NPP_FILES
add_subdirectory(notepadpp)
# The Windows Script Host (stage 8): JScript, VBScript, cscript, wscript
add_subdirectory(wsh)
# The emulators of the 8-bit consoles, from external sources (stage 8)
add_subdirectory(emu)
set(DC_SDCARD_MODULES csrsrv basesrv csrss kernel32 dcwin32 dccon win32k ftfd
    advapi32 gdi32 user32 winsrv framebuf kbdus ntdll_vista kernel32_vista
    msvcrt cmd msimg32 version usp10 imm32 uxtheme comctl32 dcatl
    advapi32_vista rpcrt4 combase coml2 ole32 oleaut32 dccom
    kernelbase_ros shcore shlwapi dcshell userenv setupapi psapi shell32 shdocvw
    powrprof winspool comdlg32 rundll32 control sysdm
    console access intl input getuname
    notepad calc charmap winver regedit taskmgr write magnify fontview clipbrd
    cards sol spider riched20 riched32 msftedit wordpad
    libpng libjpeg libtiff propsys mlang windowscodecs gdiplus shimgvw mspaint
    browseui explorer mpr atl100 desk fontext zipfldr stobject main regsvr32 logon
    attrib chcp clip comp doskey fc find cmd_help hostname mode more reg replace sort
    taskkill tasklist timeout tree where xcopy
    samsrv lsasrv msv1_0 lsass services rpcss eventlog
    secur32 msgina winlogon userinit ntmarta
    svchost dcomlaunch umpnpmgr newdev devmgr iernonce devmgmt servman eventvwr msconfig runonce
    powercfg hdwwiz
    winmm msacm32 wavemap dcaica_drv winejoystick_drv
    mmsys joy mciwave msvfw32 mciavi32 iccvid msrle32 msvidc32
    sndvol32 sndrec32 mplay32 winmine osk
    ws2_32 ws2help msafd wshtcpip mswsock wsock32 iphlpapi dhcpcsvc dnsapi dnsrslvr
    w32time timedate ncpa netcfgx netshell
    ping ipconfig route
    mbedtls bcrypt rsaenh crypt32 cryptnet schannel normaliz snmpapi wininet urlmon
    arp netstat tracert nslookup dwnl ftp mstsc cxxtest stltest
    mazescr starfield circles blankscr matrix extrac32 screenshot
    whoami label sc shutdown logoff runas findstr cacls subst systeminfo uptime cat
    tee touch lz32 expand samlib netapi32 netmsg usrmgr roshttpd wkssvc srvsvc net jscript vbscript scrrun wshom cscript wscript whois finger)
# netsurf.exe, when its external sources are prepared (boot/sh4/netsurf)
if(TARGET netsurf_pe)
    list(APPEND DC_SDCARD_MODULES netsurf)
endif()
# doom.exe, when its external sources are prepared (boot/sh4/doom)
if(TARGET doom_pe)
    list(APPEND DC_SDCARD_MODULES doom)
endif()
# smsplus.exe, when its external sources are prepared (boot/sh4/emu)
if(TARGET smsplus_pe)
    list(APPEND DC_SDCARD_MODULES smsplus)
endif()
# infones.exe (boot/sh4/emu)
if(TARGET infones_pe)
    list(APPEND DC_SDCARD_MODULES infones)
endif()
# putty.exe, psftp.exe, pscp.exe and plink.exe (boot/sh4/putty)
if(TARGET putty_pe)
    list(APPEND DC_SDCARD_MODULES ${DC_PUTTY_MODULES})
endif()
# lua.exe and luac.exe (boot/sh4/lua)
if(TARGET lua_pe)
    list(APPEND DC_SDCARD_MODULES ${DC_LUA_MODULES})
endif()
list(APPEND DC_SDCARD_MODULES sheet slides)
# 7zFM.exe (boot/sh4/7zip)
if(TARGET 7zFM_pe)
    list(APPEND DC_SDCARD_MODULES ${DC_7ZIP_MODULES})
endif()
set(DC_SDCARD_DRIVERS null dcvideo dcmaple npfs cdfs dcaica ndis dcbba tcpip afd)

# The system sounds (\SystemRoot\Media), which the sound schemes name
set(DC_SOUNDS
    ${REACTOS_SOURCE_DIR}/media/sounds/ReactOS_Startup.wav
    ${REACTOS_SOURCE_DIR}/media/sounds/ReactOS_Notify.wav
    ${REACTOS_SOURCE_DIR}/media/sounds/ReactOS_Critical_Stop.wav
    ${REACTOS_SOURCE_DIR}/media/sounds/ReactOS_Recycle.wav)

# Fonts (win32k loads what \SystemRoot\Fonts holds): the user interface
# font, the window button symbols, the bitmap MS Sans Serif and the
# console font (Terminal)
set(DC_FONTS
    ${REACTOS_SOURCE_DIR}/media/fonts/tahoma.ttf
    ${REACTOS_SOURCE_DIR}/media/fonts/tahomabd.ttf
    ${REACTOS_SOURCE_DIR}/media/fonts/Marlett.ttf
    ${REACTOS_SOURCE_DIR}/media/fonts/sserife.fon
    ${REACTOS_SOURCE_DIR}/media/fonts/vgaoem.fon)

# NLS tables: ANSI (1252) and OEM (437) code pages, and the case table;
# ASCII (20127) on the SD card only, for the "C" locale of msvcrt
set(DC_NLS_DIR ${CMAKE_CURRENT_BINARY_DIR}/nls)
set(DC_NLS_ANSI ${DC_NLS_DIR}/c_1252.nls)
set(DC_NLS_OEM ${DC_NLS_DIR}/c_437.nls)
set(DC_NLS_ASCII ${DC_NLS_DIR}/c_20127.nls)
set(DC_NLS_CASE ${REACTOS_SOURCE_DIR}/media/nls/l_intl.nls)
add_custom_command(
    OUTPUT ${DC_NLS_ANSI} ${DC_NLS_OEM} ${DC_NLS_ASCII}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${DC_NLS_DIR}
    COMMAND native-txt2nls ${REACTOS_SOURCE_DIR}/media/nls/src/c_1252.txt ${DC_NLS_ANSI}
    COMMAND native-txt2nls ${REACTOS_SOURCE_DIR}/media/nls/src/c_437.txt ${DC_NLS_OEM}
    COMMAND native-txt2nls ${REACTOS_SOURCE_DIR}/media/nls/src/c_20127.txt ${DC_NLS_ASCII}
    DEPENDS native-txt2nls
            ${REACTOS_SOURCE_DIR}/media/nls/src/c_1252.txt
            ${REACTOS_SOURCE_DIR}/media/nls/src/c_437.txt
            ${REACTOS_SOURCE_DIR}/media/nls/src/c_20127.txt)

# Registry hives: the SD card holds them in ReactOS/System32/Config, which
# the kernel keeps up to date; the stub loads SYSTEM from there. It also
# carries a SYSTEM hive, for a boot without the card's (MININT, as the
# LiveCD: nothing is kept). Copying Config to the card resets the registry.
set(DC_HIVE_DIR ${CMAKE_CURRENT_BINARY_DIR}/hive)
set(DC_HIVE_SYSTEM ${DC_HIVE_DIR}/system)
set(DC_HIVE_NAMES SYSTEM SOFTWARE DEFAULT SAM SECURITY)
set(DC_HIVE_FILES)
foreach(HIVE ${DC_HIVE_NAMES})
    string(TOLOWER ${HIVE} HIVE_FILE)
    list(APPEND DC_HIVE_FILES ${DC_HIVE_DIR}/${HIVE_FILE})
endforeach()
set(DC_HIVE_INFS
    ${REACTOS_SOURCE_DIR}/boot/bootdata/hivecls.inf
    ${REACTOS_SOURCE_DIR}/boot/bootdata/hivedef.inf
    ${REACTOS_SOURCE_DIR}/boot/bootdata/hivesft.inf
    ${REACTOS_SOURCE_DIR}/boot/bootdata/hivesys.inf
    ${REACTOS_SOURCE_DIR}/boot/bootdata/livecd.inf
    ${CMAKE_CURRENT_SOURCE_DIR}/dreamcast.inf)
set(DC_HIVE_INFS_UTF16)
set(DC_HIVE_COMMANDS)
foreach(INF ${DC_HIVE_INFS})
    get_filename_component(NAME ${INF} NAME_WE)
    list(APPEND DC_HIVE_INFS_UTF16 ${DC_HIVE_DIR}/${NAME}_utf16.inf)
    list(APPEND DC_HIVE_COMMANDS COMMAND native-utf16le ${INF} ${DC_HIVE_DIR}/${NAME}_utf16.inf)
endforeach()
string(REPLACE ";" "," DC_HIVE_LIST "${DC_HIVE_NAMES}")
add_custom_command(
    OUTPUT ${DC_HIVE_FILES}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${DC_HIVE_DIR}
    ${DC_HIVE_COMMANDS}
    COMMAND native-mkhive -h:${DC_HIVE_LIST} -d:${DC_HIVE_DIR} ${DC_HIVE_INFS_UTF16}
    DEPENDS native-utf16le native-mkhive ${DC_HIVE_INFS})

add_custom_target(dc_boot_data DEPENDS ${DC_NLS_ANSI} ${DC_NLS_OEM} ${DC_HIVE_SYSTEM})

# The images the boot stub carries
configure_file(payload.S.in ${CMAKE_CURRENT_BINARY_DIR}/payload.S @ONLY)
set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/payload.S
    PROPERTIES OBJECT_DEPENDS
    "${NTOSKRNL_PE_STRIPPED};${DC_NLS_ANSI};${DC_NLS_OEM};${DC_NLS_CASE};${DC_HIVE_SYSTEM}")

# The kernel's boot logo, which the stub's clean screen shows too
set(DC_LOGO_BMP ${REACTOS_SOURCE_DIR}/ntoskrnl/inbv/resources/logo.bmp)
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/logo.S
     "/* Generated by boot/sh4/CMakeLists.txt - do not edit */\n"
     "    .section .rodata\n"
     "    .balign 4\n"
     "    .global _DcLogoBitmap\n"
     "_DcLogoBitmap:\n"
     "    .incbin \"${DC_LOGO_BMP}\"\n")
set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/logo.S
    PROPERTIES OBJECT_DEPENDS "${DC_LOGO_BMP}")

# Boot stub and final image
add_executable(dcldr
    startup.S
    dcldr.c
    video.c
    fbcon.c
    rtl.c
    loader.c
    dcfat.c
    maple.c
    "${CMAKE_CURRENT_BINARY_DIR}/logo.S"
    ${REACTOS_SOURCE_DIR}/drivers/storage/dcsd/sdspi.c
    ${REACTOS_SOURCE_DIR}/drivers/storage/dcg1/g1bus.c
    "${CMAKE_CURRENT_BINARY_DIR}/vgafont_data.c"
    "${CMAKE_CURRENT_BINARY_DIR}/payload.S")
add_dependencies(dcldr xdk psdk bugcodes ntoskrnl_pe dc_boot_data)

set_target_properties(dcldr PROPERTIES SUFFIX ".elf")

target_include_directories(dcldr PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${REACTOS_BINARY_DIR}/sdk/include/reactos"
    "${REACTOS_SOURCE_DIR}/drivers/storage/dcsd"
    "${REACTOS_SOURCE_DIR}/drivers/storage/dcg1")

# The stub needs no SEH and calls its own freestanding runtime
set_source_files_properties(startup.S dcldr.c video.c fbcon.c rtl.c dcfat.c maple.c
    ${REACTOS_SOURCE_DIR}/drivers/storage/dcsd/sdspi.c
    ${REACTOS_SOURCE_DIR}/drivers/storage/dcg1/g1bus.c
    PROPERTIES COMPILE_OPTIONS "-ffreestanding;-fno-tree-loop-distribute-patterns")

target_compile_options(dcldr PRIVATE ${SH4_IMAGE_OPTIONS} -fno-ident)

target_link_options(dcldr PRIVATE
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

# Files for the boot disk (the SD card): DC_OUTPUT_DIR/sdcard/ReactOS goes
# to the root of the card's first partition
set(DC_SDCARD_SYSTEM32 ${DC_OUTPUT_DIR}/sdcard/ReactOS/System32)
set(DC_SDCARD_HIVE_COMMANDS)
foreach(HIVE ${DC_HIVE_NAMES})
    string(TOLOWER ${HIVE} HIVE_FILE)
    list(APPEND DC_SDCARD_HIVE_COMMANDS
         COMMAND ${CMAKE_COMMAND} -E copy ${DC_HIVE_DIR}/${HIVE_FILE} ${DC_SDCARD_SYSTEM32}/Config/${HIVE})
endforeach()
set(DC_SDCARD_MODULE_COMMANDS)
set(DC_SDCARD_MODULE_TARGETS)
foreach(MODULE ${DC_SDCARD_MODULES})
    get_property(MODULE_PE GLOBAL PROPERTY SH4_PE_${MODULE})
    list(APPEND DC_SDCARD_MODULE_COMMANDS
         COMMAND ${CMAKE_COMMAND} -E copy ${MODULE_PE} ${DC_SDCARD_SYSTEM32}/)
    list(APPEND DC_SDCARD_MODULE_TARGETS ${MODULE}_pe)
endforeach()
foreach(MODULE ${DC_SDCARD_DRIVERS})
    get_property(MODULE_PE GLOBAL PROPERTY SH4_PE_${MODULE})
    list(APPEND DC_SDCARD_MODULE_COMMANDS
         COMMAND ${CMAKE_COMMAND} -E copy ${MODULE_PE} ${DC_SDCARD_SYSTEM32}/drivers/)
    list(APPEND DC_SDCARD_MODULE_TARGETS ${MODULE}_pe)
endforeach()
if(DC_PUZZLES_MODULES)
    list(APPEND DC_SDCARD_MODULE_COMMANDS
         COMMAND ${CMAKE_COMMAND} -E make_directory ${DC_OUTPUT_DIR}/sdcard/ReactOS/Puzzles)
endif()
foreach(MODULE ${DC_PUZZLES_MODULES})
    get_property(MODULE_PE GLOBAL PROPERTY SH4_PE_${MODULE})
    list(APPEND DC_SDCARD_MODULE_COMMANDS
         COMMAND ${CMAKE_COMMAND} -E copy ${MODULE_PE} ${DC_OUTPUT_DIR}/sdcard/ReactOS/Puzzles/)
    list(APPEND DC_SDCARD_MODULE_TARGETS ${MODULE}_pe)
endforeach()
# Notepad++ (boot/sh4/notepadpp) with its configuration files
if(TARGET npp_pe)
    get_property(DC_NPP_PE GLOBAL PROPERTY SH4_PE_npp)
    list(APPEND DC_SDCARD_MODULE_COMMANDS
         COMMAND ${CMAKE_COMMAND} -E make_directory ${DC_OUTPUT_DIR}/sdcard/ReactOS/Notepad++
         COMMAND ${CMAKE_COMMAND} -E copy ${DC_NPP_PE} ${DC_NPP_FILES}
                 ${DC_OUTPUT_DIR}/sdcard/ReactOS/Notepad++/)
    list(APPEND DC_SDCARD_MODULE_TARGETS npp_pe)
endif()
# WinBoard, and Fairy-Max in its Fairy-Max folder with fmax.ini
if(TARGET winboard_pe AND TARGET fmax_pe)
    get_property(DC_WINBOARD_PE GLOBAL PROPERTY SH4_PE_winboard)
    get_property(DC_FMAX_PE GLOBAL PROPERTY SH4_PE_fmax)
    list(APPEND DC_SDCARD_MODULE_COMMANDS
         COMMAND ${CMAKE_COMMAND} -E make_directory ${DC_OUTPUT_DIR}/sdcard/ReactOS/WinBoard/Fairy-Max
         COMMAND ${CMAKE_COMMAND} -E copy ${DC_WINBOARD_PE} ${DC_OUTPUT_DIR}/sdcard/ReactOS/WinBoard/
         COMMAND ${CMAKE_COMMAND} -E copy ${DC_FMAX_PE} ${DC_WINBOARD_FMAX_INI}
                 ${DC_OUTPUT_DIR}/sdcard/ReactOS/WinBoard/Fairy-Max/)
    list(APPEND DC_SDCARD_MODULE_TARGETS winboard_pe fmax_pe)
endif()
# roshttpd's default folder (\SystemRoot\roshttpd) with its sample page
list(APPEND DC_SDCARD_MODULE_COMMANDS
     COMMAND ${CMAKE_COMMAND} -E make_directory ${DC_OUTPUT_DIR}/sdcard/ReactOS/roshttpd
     COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/inet/roshttpd/index.html
             ${DC_OUTPUT_DIR}/sdcard/ReactOS/roshttpd/)
# Side-by-side common controls (\SystemRoot\winsxs): applications with a
# manifest (explorer, the shell) get the 6.0 classes (Button with image
# lists, themed controls). comctl32 registers its classes once in the 5.82
# context (unversioned names) and once in the 6.0 context: without the 5.82
# manifest the first pass runs in the caller's 6.0 context, the system
# ScrollBar lookup of the theming code finds no class and calls back into
# comctl32 without end. On SH-4 ntdll's actctx resolves the "*" processor
# architecture to "none", so the x86 manifests are rewritten for it, and
# comctl32.dll gets a copy in each assembly directory, as on x86
set(DC_SXS_COMCTL32 none_microsoft.windows.common-controls_6595b64144ccf1df_5.82.2600.2982_none_deadbeef
                    none_microsoft.windows.common-controls_6595b64144ccf1df_6.0.2600.2982_none_deadbeef)
get_property(DC_COMCTL32_PE GLOBAL PROPERTY SH4_PE_comctl32)
set(DC_SDCARD_WINSXS ${DC_OUTPUT_DIR}/sdcard/ReactOS/winsxs)
set(DC_SXS_COMMANDS)
foreach(SXS ${DC_SXS_COMCTL32})
    string(REGEX REPLACE "^none_" "x86_" SXS_X86 ${SXS})
    file(READ ${REACTOS_SOURCE_DIR}/dll/win32/comctl32/${SXS_X86}.manifest DC_SXS_MANIFEST)
    string(REPLACE "processorArchitecture=\"x86\"" "processorArchitecture=\"none\"" DC_SXS_MANIFEST "${DC_SXS_MANIFEST}")
    file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/${SXS}.manifest "${DC_SXS_MANIFEST}")
    list(APPEND DC_SXS_COMMANDS
         COMMAND ${CMAKE_COMMAND} -E make_directory ${DC_SDCARD_WINSXS}/${SXS}
         COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_BINARY_DIR}/${SXS}.manifest ${DC_SDCARD_WINSXS}/manifests/
         COMMAND ${CMAKE_COMMAND} -E copy ${DC_COMCTL32_PE} ${DC_SDCARD_WINSXS}/${SXS}/comctl32.dll)
endforeach()

add_custom_target(sdcard
    COMMAND ${CMAKE_COMMAND} -E make_directory ${DC_SDCARD_SYSTEM32}/Config
    COMMAND ${CMAKE_COMMAND} -E make_directory ${DC_SDCARD_SYSTEM32}/drivers
    COMMAND ${CMAKE_COMMAND} -E copy ${NTDLL_PE_STRIPPED} ${DC_SDCARD_SYSTEM32}/ntdll.dll
    COMMAND ${CMAKE_COMMAND} -E copy ${SMSS_PE_STRIPPED} ${DC_SDCARD_SYSTEM32}/smss.exe
    COMMAND ${CMAKE_COMMAND} -E copy ${DCHELLO_PE_STRIPPED} ${DC_SDCARD_SYSTEM32}/dchello.exe
    ${DC_SDCARD_MODULE_COMMANDS}
    ${DC_SDCARD_HIVE_COMMANDS}
    COMMAND ${CMAKE_COMMAND} -E copy ${DC_NLS_ANSI} ${DC_NLS_OEM} ${DC_NLS_ASCII} ${DC_NLS_CASE} ${DC_SDCARD_SYSTEM32}/
    # Start menu shortcuts, which dcwin32 makes from it (as syssetup)
    COMMAND ${CMAKE_COMMAND} -E make_directory ${DC_OUTPUT_DIR}/sdcard/ReactOS/inf
    COMMAND ${CMAKE_COMMAND} -E copy ${REACTOS_SOURCE_DIR}/media/inf/shortcuts.inf ${DC_OUTPUT_DIR}/sdcard/ReactOS/inf/
    # The account rights of a workstation, which dcwin32 gives (as syssetup)
    COMMAND ${CMAKE_COMMAND} -E copy ${REACTOS_SOURCE_DIR}/media/inf/defltwk.inf ${DC_OUTPUT_DIR}/sdcard/ReactOS/inf/
    # The registry of the network, which dcwin32 applies (boot/sh4/network)
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/network/dcnet.inf ${DC_OUTPUT_DIR}/sdcard/ReactOS/inf/
    # The root certificates crypt32 reads (boot/sh4/inet)
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/inet/mkcaroots.py ${REACTOS_SOURCE_DIR}/boot/bootdata/caroots.inf ${DC_SDCARD_SYSTEM32}/caroots.bin ${DC_SDCARD_SYSTEM32}/ca-bundle.crt
    # hosts, services, protocol, networks (Tcpip\Parameters DataBasePath)
    COMMAND ${CMAKE_COMMAND} -E make_directory ${DC_SDCARD_SYSTEM32}/drivers/etc
    COMMAND ${CMAKE_COMMAND} -E copy ${REACTOS_SOURCE_DIR}/media/drivers/etc/hosts ${REACTOS_SOURCE_DIR}/media/drivers/etc/services ${REACTOS_SOURCE_DIR}/media/drivers/etc/protocol ${REACTOS_SOURCE_DIR}/media/drivers/etc/networks ${DC_SDCARD_SYSTEM32}/drivers/etc/
    COMMAND ${CMAKE_COMMAND} -E make_directory ${DC_OUTPUT_DIR}/sdcard/ReactOS/Fonts
    COMMAND ${CMAKE_COMMAND} -E copy ${DC_FONTS} ${DC_OUTPUT_DIR}/sdcard/ReactOS/Fonts/
    COMMAND ${CMAKE_COMMAND} -E make_directory ${DC_OUTPUT_DIR}/sdcard/ReactOS/Media
    COMMAND ${CMAKE_COMMAND} -E copy ${DC_SOUNDS} ${DC_OUTPUT_DIR}/sdcard/ReactOS/Media/
    # system.ini: winmm finds the MCI drivers (WaveAudio = mciwave.dll,
    # AVIVideo = mciavi32.dll) in its [mci] section, as on the LiveCD
    COMMAND ${CMAKE_COMMAND} -E copy ${REACTOS_SOURCE_DIR}/subsystems/mvdm/config/system.ini ${DC_OUTPUT_DIR}/sdcard/ReactOS/
    # The media player's test video (RLE video and PCM audio)
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/media/mkavi.py ${DC_OUTPUT_DIR}/sdcard/ReactOS/Media/dctest.avi
    COMMAND ${CMAKE_COMMAND} -E make_directory ${DC_SDCARD_WINSXS}/manifests
    ${DC_SXS_COMMANDS}
    DEPENDS ntdll_pe smss_pe dchello_pe ${DC_SDCARD_MODULE_TARGETS} ${DC_HIVE_FILES}
            ${DC_NLS_ANSI} ${DC_NLS_OEM} ${DC_NLS_ASCII}
    COMMENT "Collecting the SD card files in ${DC_OUTPUT_DIR}/sdcard")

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
