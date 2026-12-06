#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Helpers to build user-mode PE modules for SH-4
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# The build compiles every target with the kernel-mode ABI unless it has
# the SH4_USER_MODE property (sdk/cmake/gcc.cmake): user mode has the FPU
# and uses gUSA atomics (soft-imask needs privileged SR writes).
#

set(SH4_PE_DIR ${CMAKE_CURRENT_LIST_DIR})

# libgcc of the user-mode ABI
execute_process(
    COMMAND ${CMAKE_C_COMPILER} -ml -m4-single -print-libgcc-file-name
    OUTPUT_VARIABLE SH4_USER_LIBGCC
    OUTPUT_STRIP_TRAILING_WHITESPACE)

#
# sh4_user_mode_clone(<new target> <existing target> [<sources...>])
# An OBJECT library with the sources, include directories, definitions and
# options of an existing (kernel-mode) library, compiled for user mode.
# Sources given explicitly (relative to the existing target's directory)
# replace the target's own: same settings, other files.
#
function(sh4_user_mode_clone NEW SOURCE_TARGET)
    if(ARGN)
        set(_sources ${ARGN})
    else()
        get_target_property(_sources ${SOURCE_TARGET} SOURCES)
    endif()
    get_target_property(_dir ${SOURCE_TARGET} SOURCE_DIR)
    set(_files)
    foreach(_source ${_sources})
        if(_source MATCHES "\\.(h|rc|spec|def)$" OR _source MATCHES "^\\$<")
            continue()
        endif()
        if(NOT IS_ABSOLUTE ${_source})
            set(_source ${_dir}/${_source})
        endif()
        list(APPEND _files ${_source})
    endforeach()

    add_library(${NEW} OBJECT ${_files})
    foreach(_property INCLUDE_DIRECTORIES COMPILE_OPTIONS)
        get_target_property(_value ${SOURCE_TARGET} ${_property})
        if(_value)
            set_property(TARGET ${NEW} PROPERTY ${_property} ${_value})
        endif()
    endforeach()

    # The build includes each source directory (CMAKE_INCLUDE_CURRENT_DIR)
    get_target_property(_binary_dir ${SOURCE_TARGET} BINARY_DIR)
    target_include_directories(${NEW} PRIVATE ${_dir} ${_binary_dir})

    # The definitions of the target and of its directory (add_definitions);
    # a target's own _WIN32_WINNT (rtl_vista: 0x600) replaces the global one
    get_target_property(_definitions ${SOURCE_TARGET} COMPILE_DEFINITIONS)
    if(NOT _definitions)
        set(_definitions)
    endif()
    get_directory_property(_directory_definitions DIRECTORY ${_dir} COMPILE_DEFINITIONS)
    list(APPEND _definitions ${_directory_definitions})
    list(REMOVE_DUPLICATES _definitions)
    foreach(_definition ${_definitions})
        if(_definition MATCHES "^_WIN32_WINNT=")
            # C only: the assembler command line puts the definitions last
            target_compile_options(${NEW} PRIVATE
                "$<$<COMPILE_LANGUAGE:C>:-U_WIN32_WINNT>"
                "$<$<COMPILE_LANGUAGE:C>:-D${_definition}>")
        else()
            target_compile_definitions(${NEW} PRIVATE ${_definition})
        endif()
    endforeach()

    # Usage requirements of what the library links (pseh include paths...)
    get_target_property(_libraries ${SOURCE_TARGET} LINK_LIBRARIES)
    foreach(_library ${_libraries})
        if(TARGET ${_library})
            get_target_property(_includes ${_library} INTERFACE_INCLUDE_DIRECTORIES)
            if(_includes)
                target_include_directories(${NEW} PRIVATE ${_includes})
            endif()
        endif()
    endforeach()

    set_target_properties(${NEW} PROPERTIES SH4_USER_MODE TRUE)
    add_dependencies(${NEW} psdk xdk)
endfunction()

#
# sh4_spec2def(<output def> <output stubs.c> <spec> <module name>)
# The .def lists the exports; the stubs file implements the -stub ones
#
function(sh4_spec2def DEF STUBS SPEC NAME)
    add_custom_command(
        OUTPUT ${DEF} ${STUBS}
        COMMAND native-spec2def -a=sh4 --version=${DLL_EXPORT_VERSION}
                -n=${NAME} -d=${DEF} -s=${STUBS} ${SPEC}
        DEPENDS ${SPEC} native-spec2def)
endfunction()

#
# sh4_pe_assemble(<object> <source.S> <dependencies...>)
# Assemble a generated import/export table with sh-pe-as (COFF, .rva)
#
function(sh4_pe_assemble OBJECT SOURCE)
    add_custom_command(
        OUTPUT ${OBJECT}
        COMMAND ${SH4_PE_AS} --little -o ${OBJECT} ${SOURCE}
        DEPENDS ${SOURCE} ${ARGN})
endfunction()
