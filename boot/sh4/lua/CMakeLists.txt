#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build Lua, the interpreter and the compiler
#              (ROADMAP-SH4.md stage 8)
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# Lua 5.5.1 is not in the repository: prepare.sh fetches it into the
# external tree (REACTOS_DC_EXT, default ~/reactos-dc-ext). Without that
# tree nothing here is built.
#
# lua.exe and luac.exe, console programs of System32, each with the core
# and the standard libraries of src/Makefile (CORE_O and LIB_O) linked in:
# the release's mingw target makes a lua55.dll for lua.exe alone, and
# luac needs the core's internal functions, which a DLL would not export.
# luaconf.h takes the Windows settings from _WIN32 (LUA_USE_WINDOWS: C89
# library calls, "I64" integer formats, C modules loaded as DLLs).
# luacompat.h (included first) and luacompat.c: what msvcrt lacks or only
# exports as data (HUGE_VAL, _difftime64).
#
include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

if(DEFINED ENV{REACTOS_DC_EXT})
    set(LUA_EXT $ENV{REACTOS_DC_EXT})
else()
    set(LUA_EXT $ENV{HOME}/reactos-dc-ext)
endif()
set(LUA_DIR ${LUA_EXT}/lua-5.5.1)
if(NOT EXISTS ${LUA_DIR}/src/lua.c)
    message(STATUS "Lua: ${LUA_EXT} is not prepared (boot/sh4/lua/prepare.sh), not built")
    return()
endif()

set(LUA_BASE_SOURCE)
foreach(_file lapi lcode lctype ldebug ldo ldump lfunc lgc llex lmem lobject
        lopcodes lparser lstate lstring ltable ltm lundump lvm lzio
        lauxlib lbaselib lcorolib ldblib liolib lmathlib loadlib loslib
        lstrlib ltablib lutf8lib linit)
    list(APPEND LUA_BASE_SOURCE ${LUA_DIR}/src/${_file}.c)
endforeach()

# lua.rc finds the generated lua.ico through this include directory
set(LUA_ICON ${CMAKE_CURRENT_BINARY_DIR}/lua.ico)
add_custom_command(
    OUTPUT ${LUA_ICON}
    COMMAND python3 -I ${CMAKE_CURRENT_SOURCE_DIR}/mkicon.py
        ${LUA_DIR}/doc/logo.png ${LUA_ICON}
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/mkicon.py ${LUA_DIR}/doc/logo.png
    COMMENT "Making lua.ico"
    VERBATIM)

function(sh4_lua_program NAME)
    add_library(sh4_${NAME}_objs OBJECT ${LUA_BASE_SOURCE} ${LUA_DIR}/src/${NAME}.c
        ${CMAKE_CURRENT_SOURCE_DIR}/luacompat.c)
    target_include_directories(sh4_${NAME}_objs PRIVATE ${LUA_DIR}/src
        ${CMAKE_CURRENT_BINARY_DIR})
    target_compile_options(sh4_${NAME}_objs PRIVATE -w -std=gnu99 -O2
        "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/luacompat.h")
    set_target_properties(sh4_${NAME}_objs PROPERTIES SH4_USER_MODE TRUE)
    add_dependencies(sh4_${NAME}_objs psdk xdk)

    sh4_pe_module(${NAME}
        FILE ${NAME}.exe
        BASE 0x00400000
        ENTRY _mainCRTStartup
        SUBSYSTEM console
        OBJECTS sh4_${NAME}_objs
        LIBRARIES sh4_um_crtinit sh4_um_maincrt
        IMPORTS msvcrt kernel32
        OLDNAMES
        RESOURCES ${CMAKE_CURRENT_SOURCE_DIR}/lua.rc
        RC_DEPENDS ${LUA_ICON})
endfunction()

sh4_lua_program(lua)
sh4_lua_program(luac)

# For boot/sh4/CMakeLists.txt: programs of System32
set(DC_LUA_MODULES lua luac PARENT_SCOPE)
