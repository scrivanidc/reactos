#
# PROJECT:     ReactOS SH-4 port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     The Windows Script Host (stage 8): Wine's script engines
#              (jscript.dll, vbscript.dll), the objects scripts create
#              (scrrun.dll: Scripting.FileSystemObject and Dictionary;
#              wshom.ocx: WScript.Shell and WScript.Network) and the
#              hosts (cscript.exe in a console, wscript.exe without one)
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# DllRegisterServer of the four DLLs (dcwin32's shell registration) writes
# their classes and type libraries; dcnet.inf gives .js and .vbs their
# ScriptEngine, through which the hosts find the engine.
#
include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

set(WIN32_DIR ${REACTOS_SOURCE_DIR}/dll/win32)
set(PSEH_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/lib/pseh/include)
set(WINE_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/wine)
set(WINE_BINARY_INCLUDE ${REACTOS_BINARY_DIR}/sdk/include/wine)
set(WSH_GEN ${CMAKE_CURRENT_BINARY_DIR}/gen)

#
# sh4_wsh_idl(<output> <idl> <widl options...>)
# A header (-h), registry script (-r, .res) or type library (-t, .res or
# .tlb) of an IDL file, as add_idl_headers, add_idl_reg_scripts and
# add_typelib make them (they import stdole2.tlb)
#
function(sh4_wsh_idl OUTPUT IDL)
    get_includes(_includes)
    string(REPLACE "-I" "-L" _libs "${_includes}")
    get_filename_component(_idl_dir ${IDL} DIRECTORY)
    add_custom_command(
        OUTPUT ${OUTPUT}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${WSH_GEN}
        COMMAND native-widl ${_includes} -I${_idl_dir} ${_libs}
                -L${REACTOS_BINARY_DIR}/sdk/include/psdk ${IDL_FLAGS} ${ARGN}
                -o ${OUTPUT} ${IDL}
        DEPENDS ${IDL} native-widl stdole2
        WORKING_DIRECTORY ${_idl_dir})
endfunction()

#
# sh4_wsh_dll(<name> <dir> FILE <file> BASE <base> RC <rc> RGS <rgs> SOURCES <...>
#             HEADERS <idl...> REGISTRY <idl...> TYPELIBS <idl...>
#             DEFINITIONS <...> IMPORTS <...>)
# A Wine COM DLL: its IDL headers, its registry scripts and type
# libraries in the resources, its bison parsers (PARSERS <name.y...>)
#
function(sh4_wsh_dll NAME DIR)
    cmake_parse_arguments(W "" "FILE;BASE;RC;SPEC;RGS"
        "SOURCES;PARSERS;HEADERS;REGISTRY;TYPELIBS;DEFINITIONS;IMPORTS" ${ARGN})
    set(_gen ${WSH_GEN}/${NAME})
    set(_sources)
    set(_parser_headers)
    foreach(_source ${W_SOURCES})
        list(APPEND _sources ${DIR}/${_source})
    endforeach()
    foreach(_y ${W_PARSERS})
        get_filename_component(_base ${_y} NAME_WE)
        set(_out ${_gen}/${_base}.tab.c)
        add_custom_command(
            OUTPUT ${_out} ${_gen}/${_base}.tab.h
            COMMAND ${CMAKE_COMMAND} -E make_directory ${_gen}
            COMMAND ${BISON_EXECUTABLE} --defines=${_gen}/${_base}.tab.h -o ${_out} ${DIR}/${_y}
            DEPENDS ${DIR}/${_y})
        list(APPEND _sources ${_out})
        list(APPEND _parser_headers ${_gen}/${_base}.tab.h)
    endforeach()
    set(_generated)
    foreach(_idl ${W_HEADERS})
        get_filename_component(_base ${_idl} NAME_WE)
        sh4_wsh_idl(${_gen}/${_base}.h ${DIR}/${_idl} -h)
        list(APPEND _generated ${_gen}/${_base}.h)
    endforeach()
    set(_res)
    foreach(_idl ${W_REGISTRY})
        get_filename_component(_base ${_idl} NAME_WE)
        sh4_wsh_idl(${_gen}/${_base}_r.res ${DIR}/${_idl} -Oicf -r)
        list(APPEND _res ${_gen}/${_base}_r.res)
    endforeach()
    foreach(_idl ${W_TYPELIBS})
        get_filename_component(_base ${_idl} NAME_WE)
        sh4_wsh_idl(${_gen}/${_base}_t.res ${DIR}/${_idl} -Oicf -t)
        list(APPEND _res ${_gen}/${_base}_t.res)
    endforeach()
    add_custom_target(sh4_${NAME}_gen DEPENDS ${_generated} ${_parser_headers} ${_res})

    add_library(sh4_${NAME}_objs OBJECT ${_sources})
    target_compile_definitions(sh4_${NAME}_objs PRIVATE __WINESRC__ ${W_DEFINITIONS})
    target_compile_options(sh4_${NAME}_objs PRIVATE -Wno-misleading-indentation)
    target_include_directories(sh4_${NAME}_objs BEFORE PRIVATE ${WINE_INCLUDE}
        ${WINE_BINARY_INCLUDE})
    target_include_directories(sh4_${NAME}_objs PRIVATE ${DIR} ${_gen} ${PSEH_INCLUDE})
    set_target_properties(sh4_${NAME}_objs PROPERTIES SH4_USER_MODE TRUE)
    add_dependencies(sh4_${NAME}_objs psdk xdk wineheaders sh4_${NAME}_gen)

    sh4_pe_module(${NAME}
        DLL
        FILE ${W_FILE}
        BASE ${W_BASE}
        ENTRY _DllMain
        SUBSYSTEM console
        SPEC ${DIR}/${W_SPEC}
        OBJECTS sh4_${NAME}_objs
        LIBRARIES sh4_um_wine sh4_um_wine_dll_register sh4_um_wine_dll_canunload
                  sh4_um_uuid sh4_um_pseh
        IMPORTS ${W_IMPORTS}
        OLDNAMES
        RESOURCES ${DIR}/${W_RC} ${_res}
        RC_DEPENDS ${_res} ${DIR}/${W_RGS})
endfunction()

# jscript.dll (JScript)
sh4_wsh_dll(jscript ${WIN32_DIR}/jscript
    FILE jscript.dll
    BASE 0x79ff0000
    SPEC jscript.spec
    RC rsrc.rc
    RGS jscript.rgs
    SOURCES activex.c array.c arraybuf.c bool.c compile.c date.c decode.c dispex.c
        engine.c enumerator.c error.c function.c global.c jscript.c jscript_main.c
        json.c jsregexp.c jsstr.c jsutils.c lex.c math.c number.c object.c regexp.c
        set.c string.c vbarray.c guid.c
    PARSERS cc_parser.y parser.y
    HEADERS jscript_classes.idl jsdisp.idl
    REGISTRY jscript_classes.idl
    TYPELIBS jsglobal.idl
    IMPORTS user32 ole32 oleaut32 advapi32 msvcrt kernel32 ntdll)

# vbscript.dll (VBScript, and its RegExp objects; FindStringOrdinal from
# kernelbase_ros, upstream's kernelbase)
sh4_wsh_dll(vbscript ${WIN32_DIR}/vbscript
    FILE vbscript.dll
    BASE 0x7a090000
    SPEC vbscript.spec
    RC vbscript.rc
    RGS vbscript.rgs
    SOURCES compile.c global.c interp.c lex.c regexp.c utils.c vbdisp.c vbregexp.c
        vbscript.c vbscript_main.c guid.c
    PARSERS parser.y
    HEADERS vbscript_classes.idl vbsglobal.idl vbsregexp55.idl
    REGISTRY vbscript_classes.idl
    TYPELIBS vbsglobal.idl vbsregexp10.idl vbsregexp55.idl
    IMPORTS oleaut32 ole32 user32 msvcrt kernelbase_ros kernel32_vista kernel32 ntdll)

# scrrun.dll (Scripting.FileSystemObject, Scripting.Dictionary)
sh4_wsh_dll(scrrun ${WIN32_DIR}/scrrun
    FILE scrrun.dll
    BASE 0x7a100000
    SPEC scrrun.spec
    RC scrrun.rc
    RGS scrrun.rgs
    SOURCES dictionary.c filesystem.c scrrun.c guid.c
    HEADERS scrrun.idl
    TYPELIBS scrrun.idl
    DEFINITIONS __ROS_LONG64__
    IMPORTS oleaut32 version advapi32 msvcrt kernel32 ntdll)

# wshom.ocx (WScript.Shell, WScript.Network)
sh4_wsh_dll(wshom ${WIN32_DIR}/wshom.ocx
    FILE wshom.ocx
    BASE 0x7a130000
    SPEC wshom.ocx.spec
    RC wshom.rc
    RGS wshom.rgs
    SOURCES network.c shell.c wshom_main.c guid.c
    HEADERS wshom.idl
    TYPELIBS wshom.idl
    IMPORTS oleaut32 ole32 scrrun shell32 advapi32 advapi32_vista user32 msvcrt kernel32
        ntdll)
target_compile_options(sh4_wshom_objs PRIVATE -U_WIN32_WINNT -D_WIN32_WINNT=0x600)

#
# cscript.exe and wscript.exe: one source (base/applications/cmdutils/
# wscript), cscript with CSCRIPT_BUILD and the console subsystem; both
# start at wWinMain. Their IHost type library in the resources.
#
set(WSCRIPT_DIR ${REACTOS_SOURCE_DIR}/base/applications/cmdutils/wscript)
set(CSCRIPT_DIR ${REACTOS_SOURCE_DIR}/base/applications/cmdutils/cscript)
foreach(_host wscript cscript)
    set(_gen ${WSH_GEN}/${_host})
    sh4_wsh_idl(${_gen}/ihost.h ${WSCRIPT_DIR}/ihost.idl -h)
    sh4_wsh_idl(${_gen}/ihost.tlb ${WSCRIPT_DIR}/ihost.idl -t)
    add_custom_target(sh4_${_host}_gen DEPENDS ${_gen}/ihost.h ${_gen}/ihost.tlb)
    add_library(sh4_${_host}_objs OBJECT ${WSCRIPT_DIR}/arguments.c ${WSCRIPT_DIR}/host.c
        ${WSCRIPT_DIR}/main.c)
    target_compile_definitions(sh4_${_host}_objs PRIVATE UNICODE _UNICODE __WINESRC__)
    target_include_directories(sh4_${_host}_objs BEFORE PRIVATE ${WINE_INCLUDE}
        ${WINE_BINARY_INCLUDE})
    target_include_directories(sh4_${_host}_objs PRIVATE ${WSCRIPT_DIR} ${_gen} ${PSEH_INCLUDE})
    set_target_properties(sh4_${_host}_objs PROPERTIES SH4_USER_MODE TRUE)
    add_dependencies(sh4_${_host}_objs psdk xdk wineheaders sh4_${_host}_gen)
endforeach()
target_compile_definitions(sh4_cscript_objs PRIVATE CSCRIPT_BUILD)

foreach(_host wscript cscript)
    if(_host STREQUAL "cscript")
        set(_subsystem console)
        set(_rc ${CSCRIPT_DIR}/rsrc.rc)
    else()
        set(_subsystem windows)
        set(_rc ${WSCRIPT_DIR}/rsrc.rc)
    endif()
    sh4_pe_module(${_host}
        FILE ${_host}.exe
        BASE 0x01000000
        ENTRY _wWinMainCRTStartup
        SUBSYSTEM ${_subsystem}
        OBJECTS sh4_${_host}_objs
        LIBRARIES sh4_um_crtinit sh4_um_wine sh4_um_uuid sh4_um_pseh
        IMPORTS shlwapi shell32 oleaut32 ole32 advapi32 user32 msvcrt kernel32 ntdll
        OLDNAMES
        RESOURCES ${_rc}
        RC_DEPENDS ${WSH_GEN}/${_host}/ihost.tlb)
endforeach()
