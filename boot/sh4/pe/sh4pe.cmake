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

# libgcc of the kernel-mode ABI (drivers)
execute_process(
    COMMAND ${CMAKE_C_COMPILER} -ml -m4-single-only -print-libgcc-file-name
    OUTPUT_VARIABLE SH4_KERNEL_LIBGCC_PE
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

#
# sh4_sources_from(<variable> <CMakeLists.txt> [CXX] [LIST <name>] [EXCLUDE <files...>])
# The C files (and C++ files with CXX) of every "list(APPEND SOURCE ...)"
# (or LIST) of a ReactOS CMakeLists.txt,
# as full paths (relative to its directory), minus the excluded ones (the
# architecture-specific files of other architectures).
#
function(sh4_sources_from VARIABLE CMAKEFILE)
    cmake_parse_arguments(S "CXX" "LIST;BASEDIR" "EXCLUDE" ${ARGN})
    set(_pattern "\\.c$")
    if(S_CXX)
        set(_pattern "\\.(c|cpp)$")
    endif()
    if(NOT S_LIST)
        set(S_LIST SOURCE)
    endif()
    get_filename_component(_dir ${CMAKEFILE} DIRECTORY)
    if(S_BASEDIR)
        set(_dir ${S_BASEDIR})
    endif()
    file(READ ${CMAKEFILE} _content)
    # Commented-out entries ("# file.c") are not sources
    string(REGEX REPLACE "#[^\n]*" "" _content "${_content}")
    string(REGEX MATCHALL "list\\(APPEND ${S_LIST}[^)]*\\)" _lists "${_content}")
    set(_files)
    foreach(_list ${_lists})
        string(REGEX REPLACE "^list\\(APPEND ${S_LIST}" "" _list "${_list}")
        string(REGEX REPLACE "\\)$" "" _list "${_list}")
        string(REGEX REPLACE "[ \t\r\n]+" ";" _list "${_list}")
        foreach(_file ${_list})
            if(_file MATCHES "${_pattern}" AND NOT _file MATCHES "^\\$")
                list(FIND S_EXCLUDE ${_file} _excluded)
                if(_excluded EQUAL -1)
                    if(IS_ABSOLUTE ${_file})
                        list(APPEND _files ${_file})
                    else()
                        list(APPEND _files ${_dir}/${_file})
                    endif()
                endif()
            endif()
        endforeach()
    endforeach()
    list(REMOVE_DUPLICATES _files)
    set(${VARIABLE} ${_files} PARENT_SCOPE)
endfunction()

#
# sh4_pe_declare_import(<name> <file name> <spec file>)
# The import .def of a module from its .spec, ahead of the module itself:
# for modules that import from each other (win32k and ftfd).
# sh4_pe_module() then reuses it.
#
function(sh4_pe_declare_import NAME FILE SPEC)
    set(_implib_def ${CMAKE_CURRENT_BINARY_DIR}/${NAME}_implib.def)
    add_custom_command(
        OUTPUT ${_implib_def}
        COMMAND native-spec2def -a=sh4 --version=${DLL_EXPORT_VERSION}
                -n=${FILE} --implib -d=${_implib_def} ${SPEC}
        DEPENDS ${SPEC} native-spec2def)
    add_custom_target(${NAME}_implib_def DEPENDS ${_implib_def})
    set_property(GLOBAL PROPERTY SH4_IMPLIB_DEF_${NAME} ${_implib_def})
    set_property(GLOBAL PROPERTY SH4_IMPORT_FILE_${NAME} ${FILE})
endfunction()

#
# sh4_pe_module(<name>
#     FILE <file name>              image file name (csrsrv.dll)
#     BASE <address>                image base
#     ENTRY <symbol|0>              entry point, as an ELF symbol (_DllMain)
#     SUBSYSTEM <native|console|windows>
#     [DLL]                         build a DLL
#     [OLDNAMES]                    the old C runtime names (wcsicmp), as
#                                   sdk/lib/crt/oldnames.cmake: declared
#                                   for the OBJECTS, imported from msvcrt
#                                   as their "_" names
#     [KERNEL]                      kernel-mode image (driver): its OBJECTS
#                                   are built with the kernel ABI (no
#                                   SH4_USER_MODE) and it links the kernel
#                                   libgcc; it imports from ntoskrnl and hal
#     [SPEC <spec file>]            exports (and -stub entries) of a DLL
#     OBJECTS <targets...>          OBJECT libraries linked whole
#     [LIBRARIES <targets...>]      OBJECT libraries linked as an archive
#                                   (only the members the module needs)
#     [ARCHIVES <targets...>]       STATIC libraries, linked as they are
#     [IMPORTS <names...>]          DLLs it imports from (ntdll csrsrv)
#     [DELAY_IMPORTS <names...>]    DLLs loaded on the first call to one
#                                   of their functions (gen-idata.py,
#                                   sdk/lib/delayimp)
#     [RESOURCES <.rc files...>]    resources, compiled with the include
#                                   directories and definitions of the
#                                   first OBJECTS target (English only)
#     [RC_DEPENDS <targets...>]     targets generating files they include
#     [LDSCRIPT <script>])          linker script (default SH4_PE_LDSCRIPT)
#
# Links a user-mode PE image (target <name>_pe). A DLL with a SPEC gets
# its export directory and an import .def for the modules importing from
# it (target <name>_implib_def). Each DLL in IMPORTS must be defined
# before. Sets the global properties SH4_PE_<name> (the stripped image),
# SH4_IMPLIB_DEF_<name> and SH4_IMPORT_FILE_<name> (the file name importers
# refer to; boot/sh4/ntos sets it for ntoskrnl.exe and hal.dll).
#
include(${CMAKE_CURRENT_LIST_DIR}/bases.cmake)

# The user stack each thread of a program reserves (the linker default is
# 2 MB): 512 KB keeps the stacks of a process with ten threads within two
# 4 MB regions, and so two page tables, in place of five or six. Only a
# few pages of it are ever committed.
set(SH4_PE_STACK_RESERVE 0x80000 CACHE STRING "Stack reserve of the SH-4 user-mode programs")

function(sh4_pe_module NAME)
    cmake_parse_arguments(M "DLL;KERNEL;OLDNAMES" "FILE;BASE;ENTRY;SUBSYSTEM;SPEC;LDSCRIPT"
                          "OBJECTS;LIBRARIES;ARCHIVES;IMPORTS;DELAY_IMPORTS;RESOURCES;RC_DEPENDS" ${ARGN})
    # The packed DLL layout (bases.cmake) takes the place of the module's base
    if(DEFINED SH4_PE_BASE_${NAME})
        set(M_BASE ${SH4_PE_BASE_${NAME}})
    endif()
    set(_bin ${CMAKE_CURRENT_BINARY_DIR}/${NAME})
    file(MAKE_DIRECTORY ${_bin})

    set(_targets ${M_OBJECTS})
    set(_first_inputs)
    set(_depends)

    if(M_OLDNAMES)
        foreach(_target ${M_OBJECTS})
            target_compile_definitions(${_target} PRIVATE
                _CRT_DECLARE_NONSTDC_NAMES=1 _CRT_NONSTDC_NO_DEPRECATE)
        endforeach()
    endif()

    # Exports, stubs and the import .def
    if(M_SPEC)
        set(_def ${_bin}/${NAME}.def)
        set(_stubs ${_bin}/${NAME}_stubs.c)
        sh4_spec2def(${_def} ${_stubs} ${M_SPEC} ${M_FILE})
        add_library(${NAME}_stubs OBJECT ${_stubs})
        if(NOT M_KERNEL)
            set_target_properties(${NAME}_stubs PROPERTIES SH4_USER_MODE TRUE)
        endif()
        add_dependencies(${NAME}_stubs psdk xdk)
        list(APPEND _targets ${NAME}_stubs)

        if(NOT TARGET ${NAME}_implib_def)
            set(_implib_def ${_bin}/${NAME}_implib.def)
            add_custom_command(
                OUTPUT ${_implib_def}
                COMMAND native-spec2def -a=sh4 --version=${DLL_EXPORT_VERSION}
                        -n=${M_FILE} --implib -d=${_implib_def} ${M_SPEC}
                DEPENDS ${M_SPEC} native-spec2def)
            add_custom_target(${NAME}_implib_def DEPENDS ${_implib_def})
            set_property(GLOBAL PROPERTY SH4_IMPLIB_DEF_${NAME} ${_implib_def})
            set_property(GLOBAL PROPERTY SH4_IMPORT_FILE_${NAME} ${M_FILE})
        endif()

        set(_edata ${_bin}/edata.S)
        add_custom_command(
            OUTPUT ${_edata}
            COMMAND python3 ${SH4_PE_DIR}/gen-edata.py --def ${_def}
                    --name ${M_FILE} --output ${_edata}
            DEPENDS ${_def} ${SH4_PE_DIR}/gen-edata.py)
        sh4_pe_assemble(${_bin}/edata.obj ${_edata})
        list(APPEND _first_inputs ${_bin}/edata.obj)
    endif()

    set(_objects)
    foreach(_target ${_targets})
        list(APPEND _objects $<TARGET_OBJECTS:${_target}>)
    endforeach()

    # The delay-load helper (__delayLoadHelper2), from boot/sh4/kernel32
    if(M_DELAY_IMPORTS)
        list(APPEND M_LIBRARIES sh4_um_delayimp)
    endif()

    # The libraries go into one archive
    set(_archive)
    if(M_LIBRARIES)
        set(_archive ${_bin}/lib${NAME}_um.a)
        set(_library_objects)
        foreach(_target ${M_LIBRARIES})
            list(APPEND _library_objects $<TARGET_OBJECTS:${_target}>)
        endforeach()
        # Read-only symbols defined by several objects (the selectany GUIDs)
        # stay global in the first one only: mk-archive.py
        add_custom_command(
            OUTPUT ${_archive}
            COMMAND python3 ${SH4_PE_DIR}/mk-archive.py --nm ${SH4_ELF_NM}
                    --objcopy ${CMAKE_OBJCOPY} --ar ${CMAKE_AR}
                    --workdir ${_bin}/archive --output ${_archive}
                    "--module;$<JOIN:${_objects},;--module;>"
                    ${_library_objects}
            DEPENDS ${_library_objects} ${M_LIBRARIES} ${_targets} ${SH4_PE_DIR}/mk-archive.py
            COMMAND_EXPAND_LISTS
            VERBATIM)
        list(APPEND _depends ${_archive})
    endif()
    set(_static_archives)
    foreach(_target ${M_ARCHIVES})
        list(APPEND _static_archives $<TARGET_FILE:${_target}>)
        list(APPEND _depends ${_target})
    endforeach()

    # The import directory (one file for all the DLLs: see gen-idata.py)
    if(M_IMPORTS)
        set(_import_options)
        set(_import_depends)
        if(M_SPEC)
            list(APPEND _import_options --exports ${_def})
            list(APPEND _import_depends ${_def})
        endif()
        foreach(_import ${M_IMPORTS})
            get_property(_import_def GLOBAL PROPERTY SH4_IMPLIB_DEF_${_import})
            if(NOT _import_def)
                message(FATAL_ERROR "${NAME}: ${_import} has no import .def (define it first)")
            endif()
            get_property(_import_file GLOBAL PROPERTY SH4_IMPORT_FILE_${_import})
            if(NOT _import_file)
                set(_import_file ${_import}.dll)
            endif()
            list(APPEND _import_options --dll ${_import_file} --def ${_import_def})
            list(APPEND _import_depends ${_import}_implib_def ${_import_def})
        endforeach()
        if(M_OLDNAMES)
            # "wcsicmp==_wcsicmp": a second descriptor for msvcrt.dll
            set(_oldnames_def ${REACTOS_SOURCE_DIR}/sdk/lib/crt/moldname-msvcrt.def)
            list(APPEND _import_options --dll msvcrt.dll --def ${_oldnames_def})
            list(APPEND _import_depends ${_oldnames_def})
        endif()
        foreach(_import ${M_DELAY_IMPORTS})
            get_property(_import_def GLOBAL PROPERTY SH4_IMPLIB_DEF_${_import})
            if(NOT _import_def)
                message(FATAL_ERROR "${NAME}: ${_import} has no import .def (define it first)")
            endif()
            get_property(_import_file GLOBAL PROPERTY SH4_IMPORT_FILE_${_import})
            if(NOT _import_file)
                set(_import_file ${_import}.dll)
            endif()
            list(APPEND _import_options --delay-dll ${_import_file} --delay-def ${_import_def})
            list(APPEND _import_depends ${_import}_implib_def ${_import_def})
        endforeach()
        set(_idata ${_bin}/imports.S)
        add_custom_command(
            OUTPUT ${_idata}
            COMMAND python3 ${SH4_PE_DIR}/gen-idata.py --nm ${SH4_ELF_NM}
                    ${_import_options} --output ${_idata} --terminator
                    ${_objects} ${_archive} ${_static_archives}
            DEPENDS ${_objects} ${_targets} ${_archive} ${M_ARCHIVES} ${_import_depends}
                    ${SH4_PE_DIR}/gen-idata.py
            COMMAND_EXPAND_LISTS
            VERBATIM)
        sh4_pe_assemble(${_bin}/imports.obj ${_idata})
        list(APPEND _first_inputs ${_bin}/imports.obj)
    endif()

    # Resources: sh-pe-windres, preprocessed by the target C compiler (the
    # .rc files see the same headers and definitions as the C sources)
    if(M_RESOURCES)
        list(GET M_OBJECTS 0 _rc_target)
        set(_rc_target_definitions $<TARGET_PROPERTY:${_rc_target},COMPILE_DEFINITIONS>)
        set(_rc_includes $<TARGET_PROPERTY:${_rc_target},INCLUDE_DIRECTORIES>)
        set(_rc_index 0)
        foreach(_rc ${M_RESOURCES})
            get_filename_component(_rc ${_rc} ABSOLUTE)
            get_filename_component(_rc_dir ${_rc} DIRECTORY)
            set(_res ${_bin}/resources${_rc_index}.obj)
            add_custom_command(
                OUTPUT ${_res}
                COMMAND ${SH4_PE_WINDRES} -O coff
                    --preprocessor=${CMAKE_C_COMPILER}
                    --preprocessor-arg=-E
                    --preprocessor-arg=-nostdinc
                    --preprocessor-arg=-xc-header
                    --preprocessor-arg=-include
                    --preprocessor-arg=${REACTOS_SOURCE_DIR}/sdk/include/reactos/sh4/sh4gcc.h
                    -I${_rc_dir}
                    "$<$<BOOL:${_rc_includes}>:-I$<JOIN:${_rc_includes},;-I>>"
                    -DRC_INVOKED -D__WIN32__=1 -D__FLAT__=1 -DLANGUAGE_EN_US
                    "$<$<BOOL:${_rc_target_definitions}>:-D$<JOIN:${_rc_target_definitions},;-D>>"
                    ${_rc} ${_res}
                DEPENDS ${_rc} ${M_RC_DEPENDS}
                COMMAND_EXPAND_LISTS
                VERBATIM
                COMMENT "Compiling resources of ${M_FILE}")
            list(APPEND _first_inputs ${_res})
            math(EXPR _rc_index "${_rc_index} + 1")
        endforeach()
    endif()

    set(_dll_option)
    set(_stack_option)
    if(M_DLL)
        set(_dll_option --dll)
    elseif(NOT M_KERNEL)
        set(_stack_option --stack ${SH4_PE_STACK_RESERVE})
    endif()

    set(_libgcc ${SH4_USER_LIBGCC})
    set(_version_options)
    if(M_KERNEL)
        set(_libgcc ${SH4_KERNEL_LIBGCC_PE})
        # NT 5.0 images: the loader write-protects the read-only sections of
        # a driver (MiWriteProtectSystemImage skips NT 4 ones), which lets
        # the trimmer take them (mm/ARM3/sh4/trim.c)
        set(_version_options
            --major-os-version 5 --minor-os-version 0
            --major-subsystem-version 5 --minor-subsystem-version 0)
    endif()

    set(_ldscript ${SH4_PE_LDSCRIPT})
    if(M_LDSCRIPT)
        set(_ldscript ${M_LDSCRIPT})
    endif()

    # GCC writes the pure virtual entries of the vtables as weak references,
    # which do not pull an archive member: ask for __cxa_pure_virtual (of
    # sdk/lib/cpprt, or of libsupc++ for the modules with C++ exceptions)
    set(_undefined)
    if("sh4_um_cpprt" IN_LIST M_LIBRARIES OR "sh4_supcxx" IN_LIST M_ARCHIVES)
        list(APPEND _undefined --undefined=___cxa_pure_virtual)
    endif()
    # The entry point may come from the archive (sh4_um_crtinit). It must
    # exist: ld otherwise only warns and starts the image at its first
    # code byte (an import thunk, for a DLL without DllMain)
    if(M_ENTRY AND NOT M_ENTRY STREQUAL "0")
        list(APPEND _undefined --undefined=${M_ENTRY} --require-defined=${M_ENTRY})
    endif()

    set(_pe ${_bin}/${M_FILE})
    set(_stripped ${_bin}/stripped/${M_FILE})
    add_custom_command(
        OUTPUT ${_pe} ${_stripped}
        COMMAND ${SH4_PE_LD}
            -T ${_ldscript}
            ${_dll_option}
            --subsystem ${M_SUBSYSTEM}
            ${_version_options}
            ${_stack_option}
            --image-base ${M_BASE}
            --section-alignment 0x1000 --file-alignment 0x200
            --entry ${M_ENTRY}
            --dynamicbase
            ${_undefined}
            -Map ${_bin}/${NAME}.map
            -o ${_pe}
            ${_first_inputs}
            -b elf32-shl
            ${_objects}
            --start-group ${_archive} ${_static_archives} ${_libgcc} --end-group
        COMMAND ${CMAKE_COMMAND} -E make_directory ${_bin}/stripped
        COMMAND ${SH4_PE_OBJCOPY} --strip-debug --remove-section=.comment
            ${_pe} ${_stripped}
        DEPENDS ${_first_inputs} ${_objects} ${_targets} ${_depends} ${_ldscript}
        COMMAND_EXPAND_LISTS
        VERBATIM
        COMMENT "Linking ${M_FILE} (PE)")

    add_custom_target(${NAME}_pe DEPENDS ${_stripped})
    set_property(GLOBAL PROPERTY SH4_PE_${NAME} ${_stripped})
endfunction()
