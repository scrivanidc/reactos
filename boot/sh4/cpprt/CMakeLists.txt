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

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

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

# The same for the modules with C++ exceptions: it registers their unwind
# tables
add_library(sh4_um_crtinit_eh OBJECT crtinit_sh4.c dllcrt_sh4.c wwinmaincrt_sh4.c)
target_compile_definitions(sh4_um_crtinit_eh PRIVATE SH4_CRT_EH)
set_target_properties(sh4_um_crtinit_eh PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_crtinit_eh psdk xdk)

add_library(sh4_um_winmaincrt OBJECT winmaincrt_sh4.c)
set_target_properties(sh4_um_winmaincrt PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_winmaincrt psdk xdk)

# C++ exceptions (stage 8, the C++ foundation): the libsupc++ of the
# toolchain, copied with its newlib names write and getenv moved to
# msvcrt's _write and to Sh4CxxEhGetenv (cxxeh_sh4.cpp), and a copy of the
# user-mode libgcc, with its DWARF unwinder; both with absolute pointers
# in their unwind tables (fix-ehframe.py). As archives of the module,
# gen-idata.py sees the C functions they call (memset), which it does not
# look for in the libgcc of the link. A module built with them links
# sh4_um_cxxeh whole (its terminate handler must come before libsupc++'s)
# and these archives, in place of sh4_um_cpprt and sh4_um_rtti, whose
# operator new and type_info classes are GCC's here:
# sh4_cxx_exceptions().
execute_process(
    COMMAND ${CMAKE_CXX_COMPILER} -ml -m4-single -print-file-name=libsupc++.a
    OUTPUT_VARIABLE SH4_LIBSUPCXX
    OUTPUT_STRIP_TRAILING_WHITESPACE)
get_filename_component(_supcxx_dir ${SH4_LIBSUPCXX} DIRECTORY)
get_filename_component(SH4_GXX_INCLUDE
    ${_supcxx_dir}/../include/c++/${CMAKE_CXX_COMPILER_VERSION} ABSOLUTE)
# The runtime headers (exception, new, typeinfo, cxxabi.h) of GCC, which
# go with its libsupc++; the C library headers stay ReactOS's. Options, not
# include directories: CMake leaves out the compiler's own directories,
# which -nostdinc took away. -fno-dwarf2-cfi-asm: GCC writes the unwind
# tables itself, with absolute pointers (fix-ehframe.py tells why).
set(SH4_GXX_RUNTIME_OPTIONS "SHELL:-isystem ${SH4_GXX_INCLUDE}"
    "SHELL:-isystem ${SH4_GXX_INCLUDE}/sh-elf" -fno-dwarf2-cfi-asm CACHE INTERNAL "")

set(SH4_SUPCXX ${CMAKE_CURRENT_BINARY_DIR}/libsupcxx_sh4.a)
set(SH4_GCCEH ${CMAKE_CURRENT_BINARY_DIR}/libgcc_eh_sh4.a)
add_custom_command(
    OUTPUT ${SH4_SUPCXX} ${SH4_GCCEH}
    COMMAND ${CMAKE_OBJCOPY} --redefine-sym _write=__write
            --redefine-sym _getenv=_Sh4CxxEhGetenv
            ${SH4_LIBSUPCXX} ${SH4_SUPCXX}
    COMMAND ${CMAKE_COMMAND} -E copy ${SH4_USER_LIBGCC} ${SH4_GCCEH}
    COMMAND python3 ${SH4_PE_DIR}/fix-ehframe.py ${SH4_SUPCXX} ${SH4_GCCEH}
    DEPENDS ${SH4_LIBSUPCXX} ${SH4_USER_LIBGCC} ${SH4_PE_DIR}/fix-ehframe.py
    COMMENT "Copying libsupc++ and libgcc for the SH-4 C++ exceptions"
    VERBATIM)
add_custom_target(sh4_supcxx_copy DEPENDS ${SH4_SUPCXX} ${SH4_GCCEH})
add_library(sh4_supcxx STATIC IMPORTED GLOBAL)
set_target_properties(sh4_supcxx PROPERTIES IMPORTED_LOCATION ${SH4_SUPCXX})
add_dependencies(sh4_supcxx sh4_supcxx_copy)
add_library(sh4_gcc_eh STATIC IMPORTED GLOBAL)
set_target_properties(sh4_gcc_eh PROPERTIES IMPORTED_LOCATION ${SH4_GCCEH})
add_dependencies(sh4_gcc_eh sh4_supcxx_copy)

add_library(sh4_um_cxxeh OBJECT cxxeh_sh4.cpp)
target_compile_options(sh4_um_cxxeh PRIVATE ${SH4_GXX_RUNTIME_OPTIONS})
set_target_properties(sh4_um_cxxeh PROPERTIES SH4_USER_MODE TRUE
    WITH_CXX_EXCEPTIONS TRUE WITH_CXX_RTTI TRUE CXX_STANDARD 98 CXX_EXTENSIONS ON)
add_dependencies(sh4_um_cxxeh psdk xdk)

# The entry point of the ANSI C++ console programs (main)
add_library(sh4_um_cxxmaincrt OBJECT maincrt_sh4.c)
set_target_properties(sh4_um_cxxmaincrt PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_cxxmaincrt psdk xdk)

#
# sh4_cxx_exceptions(<OBJECT library>)
# Builds the target's C++ with exceptions and RTTI and the runtime headers
# of GCC; its module links OBJECTS sh4_um_cxxeh, LIBRARIES sh4_um_crtinit_eh
# sh4_um_stlport and ARCHIVES sh4_supcxx sh4_gcc_eh (SH4_CXX_EH_OBJECTS,
# SH4_CXX_EH_LIBRARIES, SH4_CXX_EH_ARCHIVES).
#
# The STL is STLport (sdk/lib/3rdparty/stlport), which ReactOS builds
# with MSVC: the toolchain's libstdc++ has the 4-byte wchar_t of newlib,
# and ReactOS's is 2 bytes (-fshort-wchar). Its configuration for the SH-4
# (stl/config/_reactos.h) finds the native headers by #include_next, in
# the order of the include path: the C++ forms of the C headers
# (include/), ReactOS's C headers, the runtime headers of GCC. Its archive
# (sh4_um_stlport, in SH4_CXX_EH_LIBRARIES) gives a module the members it
# uses only: the containers and strings are templates, the streams and
# locales are code.
#
set(SH4_STLPORT_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/3rdparty/stlport)
set(SH4_STLPORT_DEFINITIONS
    _STLP_USE_STATIC_LIB _CRT_DECLARE_NONSTDC_NAMES=1 _CRT_NONSTDC_NO_DEPRECATE
    CACHE INTERNAL "")
set(SH4_STLPORT_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/c++/stlport
    ${CMAKE_CURRENT_SOURCE_DIR}/include CACHE INTERNAL "")

set(SH4_CXX_EH_OBJECTS sh4_um_cxxeh CACHE INTERNAL "")
set(SH4_CXX_EH_LIBRARIES sh4_um_crtinit_eh sh4_um_stlport CACHE INTERNAL "")
set(SH4_CXX_EH_ARCHIVES sh4_supcxx sh4_gcc_eh CACHE INTERNAL "")
# C++98, the language of STLport (and of the programs it is for): in
# C++11, GCC's <exception> brings its own std::move and std::swap, which
# STLport defines too. STLport's headers come first in the include path
# (-I, not -isystem, whose directories come after ReactOS's), so the
# warnings of its templates are left out.
function(sh4_cxx_exceptions TARGET)
    # The C files of the target (a port's own C code) keep the C headers:
    # STLport's wrappers of them expect C++. BEFORE puts each one first:
    # the last one goes in first, so they keep their order
    set(_dirs ${SH4_STLPORT_INCLUDE})
    list(REVERSE _dirs)
    foreach(_dir ${_dirs})
        target_include_directories(${TARGET} BEFORE PRIVATE
            "$<$<COMPILE_LANGUAGE:CXX>:${_dir}>")
    endforeach()
    target_compile_definitions(${TARGET} PRIVATE ${SH4_STLPORT_DEFINITIONS})
    foreach(_option ${SH4_GXX_RUNTIME_OPTIONS} -Wno-misleading-indentation)
        target_compile_options(${TARGET} PRIVATE
            "$<$<COMPILE_LANGUAGE:CXX>:${_option}>")
    endforeach()
    set_target_properties(${TARGET} PROPERTIES WITH_CXX_EXCEPTIONS TRUE WITH_CXX_RTTI TRUE
        CXX_STANDARD 98 CXX_EXTENSIONS ON)
endfunction()

sh4_sources_from(_stlport_sources ${SH4_STLPORT_DIR}/CMakeLists.txt CXX)
list(FILTER _stlport_sources EXCLUDE REGEX "\\.h$")
add_library(sh4_um_stlport OBJECT ${_stlport_sources}
    ${SH4_STLPORT_DIR}/src/cxa.c ${SH4_STLPORT_DIR}/src/c_locale.c)
sh4_cxx_exceptions(sh4_um_stlport)
# Its own C files (cxa.c, c_locale.c) are written for its headers too
target_include_directories(sh4_um_stlport BEFORE PRIVATE
    "$<$<COMPILE_LANGUAGE:C>:${REACTOS_SOURCE_DIR}/sdk/include/c++/stlport>")
target_compile_definitions(sh4_um_stlport PRIVATE _STLP_USE_EXCEPTIONS _BUILD_STLPORT)
target_compile_options(sh4_um_stlport PRIVATE -w -Wno-error)
set_target_properties(sh4_um_stlport PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_stlport psdk xdk)

# cxxtest.exe and stltest.exe: the checks of the C++ exceptions and of
# the STL, in the console
foreach(_test cxxtest stltest)
    add_library(sh4_${_test}_objs OBJECT tests/${_test}.cpp)
    sh4_cxx_exceptions(sh4_${_test}_objs)
    set_target_properties(sh4_${_test}_objs PROPERTIES SH4_USER_MODE TRUE)
    add_dependencies(sh4_${_test}_objs psdk xdk)
    sh4_pe_module(${_test}
        FILE ${_test}.exe
        BASE 0x00400000
        ENTRY _mainCRTStartup
        SUBSYSTEM console
        OBJECTS sh4_${_test}_objs ${SH4_CXX_EH_OBJECTS}
        LIBRARIES ${SH4_CXX_EH_LIBRARIES} sh4_um_cxxmaincrt
        ARCHIVES ${SH4_CXX_EH_ARCHIVES}
        IMPORTS msvcrt kernel32)
endforeach()

# Run-time type information (dynamic_cast) of the modules built with RTTI
# (upstream WITH_RTTI: devmgr); built without RTTI itself
add_library(sh4_um_rtti OBJECT rtti_sh4.cpp)
target_include_directories(sh4_um_rtti PRIVATE ${CPPRT_INCLUDES})
set_target_properties(sh4_um_rtti PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_rtti psdk xdk)
