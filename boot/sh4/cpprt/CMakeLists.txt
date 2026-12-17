#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the C++ runtime support of the user-mode modules
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# sh4_um_cpprt stands in for sdk/lib/cpprt and the toolchain's libsupc++
# (cpprt_sh4.cpp), sh4_um_crtinit for the CRT startup code that runs the
# global constructors and destructors of a module (crtinit_sh4.c) and the
# entry points that run them (dllcrt_sh4.c, wwinmaincrt_sh4.c). A C++
# DLL links both, with ENTRY __DllMainCRTStartup, and imports msvcrt; a
# Unicode GUI program the same, with ENTRY _wWinMainCRTStartup. An ANSI
# GUI program adds sh4_um_winmaincrt (ENTRY _WinMainCRTStartup): it is a
# library of its own because gen-idata.py imports what every member of a
# module's archives refers to, linked or not.
#

set(CPPRT_INCLUDES
    ${REACTOS_SOURCE_DIR}/sdk/include/c++
    ${REACTOS_SOURCE_DIR}/sdk/lib/crt/include)

add_library(sh4_um_cpprt OBJECT
    cpprt_sh4.cpp
    ${REACTOS_SOURCE_DIR}/sdk/lib/cpprt/__cxa_pure_virtual.cpp)
target_include_directories(sh4_um_cpprt PRIVATE ${CPPRT_INCLUDES})
set_target_properties(sh4_um_cpprt PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_cpprt psdk xdk)

add_library(sh4_um_crtinit OBJECT crtinit_sh4.c dllcrt_sh4.c wwinmaincrt_sh4.c)
set_target_properties(sh4_um_crtinit PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_crtinit psdk xdk)

add_library(sh4_um_winmaincrt OBJECT winmaincrt_sh4.c)
set_target_properties(sh4_um_winmaincrt PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_winmaincrt psdk xdk)

# Run-time type information (dynamic_cast) of the modules built with RTTI
# (upstream WITH_RTTI: devmgr); built without RTTI itself
add_library(sh4_um_rtti OBJECT rtti_sh4.cpp)
target_include_directories(sh4_um_rtti PRIVATE ${CPPRT_INCLUDES})
set_target_properties(sh4_um_rtti PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_rtti psdk xdk)
