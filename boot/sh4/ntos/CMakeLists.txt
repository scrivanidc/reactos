#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the kernel image (ntoskrnl.exe) for SH-4
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# Reuses the source lists of ntoskrnl/ntos.cmake (in its own directory scope,
# so its definitions do not leak into the boot stub), including the ke/sh4,
# mm/ARM3/sh4 and kd64/sh4 architecture code. sh-elf-gcc compiles them and
# the sh-pe linker links the ELF objects into a PE image, ntoskrnl.exe,
# together with the HAL, the boot video driver and the boot disk drivers
# (one image for now: no imports between them, which sh-elf-gcc could not
# express for data). The boot stub carries the stripped image and loads it.
#

include(${REACTOS_SOURCE_DIR}/ntoskrnl/ntos.cmake)

add_library(sh4_ntos_full OBJECT ${SOURCE} ${ASM_SOURCE})
target_include_directories(sh4_ntos_full PRIVATE
    ${REACTOS_SOURCE_DIR}/ntoskrnl/include
    ${REACTOS_SOURCE_DIR}/ntoskrnl/include/internal
    ${REACTOS_SOURCE_DIR}/ntoskrnl
    ${REACTOS_SOURCE_DIR}/sdk/lib/cmlib
    ${REACTOS_SOURCE_DIR}/sdk/lib/drivers/arbiter
    ${REACTOS_SOURCE_DIR}/sdk/include/reactos/libs)
target_compile_options(sh4_ntos_full PRIVATE ${SH4_KERNEL_OPTIONS})
add_dependencies(sh4_ntos_full xdk psdk bugcodes)

# Kernel-mode reader of the application compatibility database (the rest of
# dll/appcompat/apphelp is user mode)
add_library(sdbread_km STATIC ${REACTOS_SOURCE_DIR}/dll/appcompat/apphelp/sdbread.c)
target_compile_options(sdbread_km PRIVATE ${SH4_KERNEL_OPTIONS})
add_dependencies(sdbread_km psdk)

# Export table: ntoskrnl, HAL and boot video exports
set(KERNEL_SPECS
    ${REACTOS_SOURCE_DIR}/ntoskrnl/ntoskrnl.spec
    ${REACTOS_SOURCE_DIR}/hal/hal.spec
    ${REACTOS_SOURCE_DIR}/drivers/base/bootvid/bootvid.spec)
set(KERNEL_DEFS)
foreach(SPEC ${KERNEL_SPECS})
    get_filename_component(NAME ${SPEC} NAME_WE)
    set(DEF ${CMAKE_CURRENT_BINARY_DIR}/${NAME}.def)
    add_custom_command(
        OUTPUT ${DEF}
        COMMAND native-spec2def -a=sh4 -n=${NAME} -d=${DEF} ${SPEC}
        DEPENDS ${SPEC} native-spec2def)
    list(APPEND KERNEL_DEFS ${DEF})
endforeach()

set(KERNEL_DEF ${CMAKE_CURRENT_BINARY_DIR}/kernel.def)
string(REPLACE ";" "|" KERNEL_DEFS_ARG "${KERNEL_DEFS}")
add_custom_command(
    OUTPUT ${KERNEL_DEF}
    COMMAND ${CMAKE_COMMAND} "-DOUTPUT=${KERNEL_DEF}" "-DINPUTS=${KERNEL_DEFS_ARG}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/merge-def.cmake
    DEPENDS ${KERNEL_DEFS} ${CMAKE_CURRENT_SOURCE_DIR}/merge-def.cmake
    VERBATIM)

# The sh-pe linker ignores .def files (no DLL support for SH): build the
# export directory as an .edata section instead, with the import pointers
# and export aliases the built-in drivers link against
set(KERNEL_EDATA ${CMAKE_CURRENT_BINARY_DIR}/edata.S)
set(KERNEL_ALIASES ${CMAKE_CURRENT_BINARY_DIR}/aliases.ld)
add_custom_command(
    OUTPUT ${KERNEL_EDATA} ${KERNEL_ALIASES}
    COMMAND ${CMAKE_COMMAND} "-DDEF=${KERNEL_DEF}" "-DOUTPUT=${KERNEL_EDATA}"
            "-DALIASES=${KERNEL_ALIASES}"
            -DIMAGE_NAME=ntoskrnl.exe "-DIMAGE_BASE=${SH4_KERNEL_IMAGE_BASE}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/gen-edata.cmake
    DEPENDS ${KERNEL_DEF} ${CMAKE_CURRENT_SOURCE_DIR}/gen-edata.cmake
    VERBATIM)
add_library(sh4_kernel_exports OBJECT ${KERNEL_EDATA})

# Import .defs for drivers loaded from disk (boot/sh4/pe/sh4pe.cmake): hal.dll
# is the same image, listed twice in the loaded module list
foreach(_module ntoskrnl:ntoskrnl.exe:ntoskrnl/ntoskrnl.spec hal:hal.dll:hal/hal.spec)
    string(REPLACE ":" ";" _module ${_module})
    list(GET _module 0 _name)
    list(GET _module 1 _file)
    list(GET _module 2 _spec)
    set(_implib_def ${CMAKE_CURRENT_BINARY_DIR}/${_name}_implib.def)
    add_custom_command(
        OUTPUT ${_implib_def}
        COMMAND native-spec2def -a=sh4 -n=${_file} --implib -d=${_implib_def}
                ${REACTOS_SOURCE_DIR}/${_spec}
        DEPENDS ${REACTOS_SOURCE_DIR}/${_spec} native-spec2def)
    add_custom_target(${_name}_implib_def DEPENDS ${_implib_def})
    set_property(GLOBAL PROPERTY SH4_IMPLIB_DEF_${_name} ${_implib_def})
    set_property(GLOBAL PROPERTY SH4_IMPORT_FILE_${_name} ${_file})
endforeach()

# libgcc of the kernel-mode ABI
execute_process(
    COMMAND ${CMAKE_C_COMPILER} -ml -m4-single-only -print-libgcc-file-name
    OUTPUT_VARIABLE SH4_KERNEL_LIBGCC
    OUTPUT_STRIP_TRAILING_WHITESPACE)

# Libraries made only of (weak) GUID definitions: the PE linker does not pull
# archive members for weak definitions, so link them whole
set(KERNEL_GUID_LIBS poguid wdmguid ioevent)
set(KERNEL_LIBS rtl rtl_vista libcntpr cmlib cportlib arbiter csq
    ntoskrnl_vista ntlsalib sdbread_km setjmp pseh)

# Resources: version data and the boot logo bitmaps (ntoskrnl-sh4.rc),
# compiled like the user-mode modules' resources in sh4pe.cmake
set(KERNEL_RC ${CMAKE_CURRENT_SOURCE_DIR}/ntoskrnl-sh4.rc)
set(KERNEL_RES ${CMAKE_CURRENT_BINARY_DIR}/ntoskrnl-res.obj)
set(_rc_includes $<TARGET_PROPERTY:sh4_ntos_full,INCLUDE_DIRECTORIES>)
set(_rc_definitions $<TARGET_PROPERTY:sh4_ntos_full,COMPILE_DEFINITIONS>)
add_custom_command(
    OUTPUT ${KERNEL_RES}
    COMMAND ${SH4_PE_WINDRES} -O coff
        --preprocessor=${CMAKE_C_COMPILER}
        --preprocessor-arg=-E
        --preprocessor-arg=-nostdinc
        --preprocessor-arg=-xc-header
        --preprocessor-arg=-include
        --preprocessor-arg=${REACTOS_SOURCE_DIR}/sdk/include/reactos/sh4/sh4gcc.h
        -I${REACTOS_SOURCE_DIR}/ntoskrnl
        "$<$<BOOL:${_rc_includes}>:-I$<JOIN:${_rc_includes},;-I>>"
        -DRC_INVOKED -D__WIN32__=1 -D__FLAT__=1 -DLANGUAGE_EN_US
        "$<$<BOOL:${_rc_definitions}>:-D$<JOIN:${_rc_definitions},;-D>>"
        ${KERNEL_RC} ${KERNEL_RES}
    DEPENDS ${KERNEL_RC}
        ${REACTOS_SOURCE_DIR}/ntoskrnl/include/resource.h
        ${REACTOS_SOURCE_DIR}/ntoskrnl/inbv/resources/shutdown.bmp
        ${REACTOS_SOURCE_DIR}/ntoskrnl/inbv/resources/logo.bmp
        ${REACTOS_SOURCE_DIR}/ntoskrnl/inbv/resources/line.bmp
        ${REACTOS_SOURCE_DIR}/ntoskrnl/inbv/resources/progress.bmp
        ${REACTOS_SOURCE_DIR}/ntoskrnl/inbv/resources/copyright.bmp
    COMMAND_EXPAND_LISTS
    VERBATIM
    COMMENT "Compiling resources of ntoskrnl.exe")

set(NTOSKRNL_PE ${CMAKE_CURRENT_BINARY_DIR}/ntoskrnl.exe)
set(NTOSKRNL_PE_STRIPPED ${CMAKE_CURRENT_BINARY_DIR}/ntoskrnl.stripped.exe)
set(NTOSKRNL_PE_STRIPPED ${NTOSKRNL_PE_STRIPPED} PARENT_SCOPE)

set(KERNEL_LIB_FILES)
foreach(LIB ${KERNEL_LIBS})
    list(APPEND KERNEL_LIB_FILES $<TARGET_FILE:${LIB}>)
endforeach()
set(KERNEL_GUID_LIB_FILES)
foreach(LIB ${KERNEL_GUID_LIBS})
    list(APPEND KERNEL_GUID_LIB_FILES $<TARGET_FILE:${LIB}>)
endforeach()

add_custom_command(
    OUTPUT ${NTOSKRNL_PE} ${NTOSKRNL_PE_STRIPPED}
    COMMAND ${SH4_PE_LD}
        -T ${SH4_PE_LDSCRIPT}
        --subsystem native
        --image-base ${SH4_KERNEL_IMAGE_BASE}
        --section-alignment 0x1000 --file-alignment 0x1000
        --entry _KiSystemStartup
        --dynamicbase
        -Map ${CMAKE_CURRENT_BINARY_DIR}/ntoskrnl.map
        -o ${NTOSKRNL_PE}
        ${KERNEL_RES}
        -b elf32-shl
        $<TARGET_OBJECTS:sh4_kernel_exports>
        $<TARGET_OBJECTS:sh4_ntos_full>
        $<TARGET_OBJECTS:sh4_hal>
        $<TARGET_OBJECTS:sh4_bootvid>
        $<TARGET_OBJECTS:sh4_drivers>
        $<TARGET_OBJECTS:sh4_fastfat>
        --whole-archive ${KERNEL_GUID_LIB_FILES} --no-whole-archive
        --start-group ${KERNEL_LIB_FILES} ${SH4_KERNEL_LIBGCC} --end-group
        ${KERNEL_ALIASES}
    COMMAND ${SH4_PE_OBJCOPY} --strip-debug --remove-section=.comment
        ${NTOSKRNL_PE} ${NTOSKRNL_PE_STRIPPED}
    DEPENDS
        ${SH4_PE_LDSCRIPT}
        ${KERNEL_RES}
        $<TARGET_OBJECTS:sh4_kernel_exports>
        $<TARGET_OBJECTS:sh4_ntos_full>
        $<TARGET_OBJECTS:sh4_hal>
        $<TARGET_OBJECTS:sh4_bootvid>
        $<TARGET_OBJECTS:sh4_drivers>
        $<TARGET_OBJECTS:sh4_fastfat>
        ${KERNEL_GUID_LIBS} ${KERNEL_LIBS} ${KERNEL_ALIASES}
    COMMAND_EXPAND_LISTS
    VERBATIM
    COMMENT "Linking ntoskrnl.exe (PE)")

add_custom_target(ntoskrnl_pe DEPENDS ${NTOSKRNL_PE_STRIPPED})
