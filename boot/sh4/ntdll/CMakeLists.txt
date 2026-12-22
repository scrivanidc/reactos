#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build ntdll.dll for SH-4 (user mode)
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# The sources and libraries of dll/ntdll/CMakeLists.txt, compiled with the
# user-mode ABI, plus the SH-4 dispatchers and system call stubs
# (dll/ntdll/dispatch/sh4). The export directory is generated from
# ntdll.spec (pe/gen-edata.py) and the sh-pe ld links the DLL.
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

set(NTDLL_DIR ${REACTOS_SOURCE_DIR}/dll/ntdll)

# User-mode builds of the libraries the kernel uses too
sh4_user_mode_clone(sh4_um_rtl rtl)
sh4_user_mode_clone(sh4_um_rtl_vista rtl_vista)
sh4_user_mode_clone(sh4_um_libcntpr libcntpr)
sh4_user_mode_clone(sh4_um_setjmp setjmp)
sh4_user_mode_clone(sh4_um_pseh pseh)
# Bring-up check of the user-mode SEH frame list (sdk/lib/pseh/sh4): off
# since the RtlUnwind fix was confirmed; define _SEH2_SH4_CHECK_FRAMES for
# sh4_um_pseh to bring it back

# Floating point routines of the CRT (sdk/lib/crt/math/math.cmake leaves
# them out on SH-4, whose kernel has no FPU code): the portable C versions,
# the common list plus what arm64 uses
sh4_user_mode_clone(sh4_um_crtmath libcntpr
    math/_chgsignf.c math/_dclass.c math/_dsign.c math/_dtest.c
    math/_fdclass.c math/_fdsign.c math/_fdtest.c math/_finite.c
    math/_finitef.c math/_isnan.c math/_isnanf.c math/_invoke_matherr.c
    math/exp2f.c math/nextafter.c math/nextafterf.c math/nexttowardf.c
    math/round.c math/roundf.c math/scalbn.c math/scalbnf.c math/sincos.c
    math/__math_divzero.c math/__math_invalid.c math/__math_oflow.c
    math/__math_uflow.c math/__math_xflow.c math/__rem_pio2.c
    math/__rem_pio2_large.c math/__tan.c math/atan.c math/ceil.c
    math/ceilf.c math/exp.c math/exp_data.c math/fabs.c math/fabsf.c
    math/floor.c math/floorf.c math/fmod.c math/ldexp.c math/log.c
    math/log_data.c math/log10.c math/pow.c math/pow_data.c math/sqrt.c
    math/sqrt_data.c math/sqrtf.c math/tan.c math/sin.c math/cos.c)

# Exports and stubs
set(NTDLL_DEF ${CMAKE_CURRENT_BINARY_DIR}/ntdll.def)
set(NTDLL_STUBS ${CMAKE_CURRENT_BINARY_DIR}/ntdll_stubs.c)
sh4_spec2def(${NTDLL_DEF} ${NTDLL_STUBS} ${NTDLL_DIR}/def/ntdll.spec ntdll.dll)

# Import library form (-impsym aliases), for the modules importing from ntdll
set(NTDLL_IMPLIB_DEF ${CMAKE_CURRENT_BINARY_DIR}/ntdll_implib.def)
add_custom_command(
    OUTPUT ${NTDLL_IMPLIB_DEF}
    COMMAND native-spec2def -a=sh4 --version=${DLL_EXPORT_VERSION} -n=ntdll.dll
            --implib -d=${NTDLL_IMPLIB_DEF} ${NTDLL_DIR}/def/ntdll.spec
    DEPENDS ${NTDLL_DIR}/def/ntdll.spec native-spec2def)
add_custom_target(ntdll_implib_def DEPENDS ${NTDLL_IMPLIB_DEF})
set(NTDLL_IMPLIB_DEF ${NTDLL_IMPLIB_DEF} PARENT_SCOPE)
set_property(GLOBAL PROPERTY SH4_IMPLIB_DEF_ntdll ${NTDLL_IMPLIB_DEF})

set(NTDLL_EDATA ${CMAKE_CURRENT_BINARY_DIR}/edata.S)
set(NTDLL_EDATA_OBJ ${CMAKE_CURRENT_BINARY_DIR}/edata.obj)
add_custom_command(
    OUTPUT ${NTDLL_EDATA}
    COMMAND python3 ${SH4_PE_DIR}/gen-edata.py --def ${NTDLL_DEF} --name ntdll.dll
            --output ${NTDLL_EDATA}
    DEPENDS ${NTDLL_DEF} ${SH4_PE_DIR}/gen-edata.py)
sh4_pe_assemble(${NTDLL_EDATA_OBJ} ${NTDLL_EDATA})

# ntdll proper (dll/ntdll: ntdll, rtl_um, etwtrace)
add_library(sh4_ntdll_objs OBJECT
    ${NTDLL_DIR}/dbg/dbgui.c
    ${NTDLL_DIR}/ldr/ldrapi.c
    ${NTDLL_DIR}/ldr/ldrinit.c
    ${NTDLL_DIR}/ldr/ldrpe.c
    ${NTDLL_DIR}/ldr/ldrutils.c
    ${NTDLL_DIR}/ldr/verifier.c
    ${NTDLL_DIR}/dispatch/dispatch.c
    ${NTDLL_DIR}/dispatch/sh4/dispatch.S
    ${NTDLL_DIR}/dispatch/sh4/syscall.S
    ${NTDLL_DIR}/rtl/libsupp.c
    ${NTDLL_DIR}/rtl/uilist.c
    ${NTDLL_DIR}/rtl/version.c
    ${NTDLL_DIR}/etw/trace.c
    ${NTDLL_STUBS}
    guids.c)
target_compile_definitions(sh4_ntdll_objs PRIVATE __NTDLL__ _NTOSKRNL_ CRTDLL)
target_include_directories(sh4_ntdll_objs BEFORE PRIVATE
    ${NTDLL_DIR}/include
    ${REACTOS_SOURCE_DIR}/sdk/include/reactos/subsys
    ${REACTOS_SOURCE_DIR}/sdk/lib/apisets
    ${REACTOS_SOURCE_DIR}/sdk/lib/pseh/include
    ${REACTOS_SOURCE_DIR}/ntoskrnl/include)
set_target_properties(sh4_ntdll_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_ntdll_objs psdk xdk ntstatus)

# ntdll_vista_static (dll/ntdll/nt_0600)
add_library(sh4_ntdll_vista_objs OBJECT
    ${NTDLL_DIR}/nt_0600/ldr/ldrinit.c
    ${NTDLL_DIR}/nt_0600/ldr/ldrnotify.c)
target_compile_definitions(sh4_ntdll_vista_objs PRIVATE __NTDLL__ _NTOSKRNL_ CRTDLL)
target_include_directories(sh4_ntdll_vista_objs BEFORE PRIVATE
    ${NTDLL_DIR}/nt_0600
    ${NTDLL_DIR}/nt_0600/include
    ${REACTOS_SOURCE_DIR}/sdk/include/reactos/subsys
    ${REACTOS_SOURCE_DIR}/sdk/lib/pseh/include)
set_target_properties(sh4_ntdll_vista_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_ntdll_vista_objs psdk xdk)

# csrlib (subsystems/csr/csrlib)
set(CSRLIB_DIR ${REACTOS_SOURCE_DIR}/subsystems/csr/csrlib)
add_library(sh4_csrlib_objs OBJECT
    ${CSRLIB_DIR}/api.c
    ${CSRLIB_DIR}/capture.c
    ${CSRLIB_DIR}/connect.c)
target_compile_definitions(sh4_csrlib_objs PRIVATE _NTSYSTEM_)
target_include_directories(sh4_csrlib_objs PRIVATE
    ${CSRLIB_DIR}
    ${REACTOS_SOURCE_DIR}/sdk/include/reactos/subsys/csr
    ${REACTOS_SOURCE_DIR}/sdk/lib/pseh/include)
set_target_properties(sh4_csrlib_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_csrlib_objs psdk xdk)

# apisets (sdk/lib/apisets)
set(APISETS_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/apisets)
add_library(sh4_apisets_objs OBJECT
    ${APISETS_DIR}/apisets.c
    ${APISETS_DIR}/apisets.table.c)
target_compile_definitions(sh4_apisets_objs PRIVATE _NTSYSTEM_)
target_include_directories(sh4_apisets_objs PRIVATE ${APISETS_DIR})
set_target_properties(sh4_apisets_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_apisets_objs psdk xdk)

set(NTDLL_OBJECT_LIBS sh4_ntdll_objs sh4_ntdll_vista_objs sh4_csrlib_objs sh4_apisets_objs)
set(NTDLL_OBJECTS)
foreach(LIB ${NTDLL_OBJECT_LIBS})
    list(APPEND NTDLL_OBJECTS $<TARGET_OBJECTS:${LIB}>)
endforeach()

# The library objects go into one archive, so that only what ntdll needs
# is linked (as with the static libraries of the normal build)
set(NTDLL_LIBS sh4_um_rtl sh4_um_rtl_vista sh4_um_libcntpr sh4_um_crtmath sh4_um_setjmp sh4_um_pseh)
set(NTDLL_LIB_OBJECTS)
foreach(LIB ${NTDLL_LIBS})
    list(APPEND NTDLL_LIB_OBJECTS $<TARGET_OBJECTS:${LIB}>)
endforeach()

set(NTDLL_LIBARCHIVE ${CMAKE_CURRENT_BINARY_DIR}/libntdll_um.a)
add_custom_command(
    OUTPUT ${NTDLL_LIBARCHIVE}
    COMMAND ${CMAKE_COMMAND} -E rm -f ${NTDLL_LIBARCHIVE}
    COMMAND ${CMAKE_AR} rcs ${NTDLL_LIBARCHIVE} ${NTDLL_LIB_OBJECTS}
    DEPENDS ${NTDLL_LIB_OBJECTS} ${NTDLL_LIBS}
    COMMAND_EXPAND_LISTS
    VERBATIM)

# Link
set(NTDLL_PE ${CMAKE_CURRENT_BINARY_DIR}/ntdll.dll)
set(NTDLL_PE_STRIPPED ${CMAKE_CURRENT_BINARY_DIR}/ntdll.stripped.dll)
set(NTDLL_PE_STRIPPED ${NTDLL_PE_STRIPPED} PARENT_SCOPE)
set(NTDLL_IMAGE_BASE 0x7C900000)
include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/bases.cmake)
if(DEFINED SH4_PE_BASE_ntdll)
    set(NTDLL_IMAGE_BASE ${SH4_PE_BASE_ntdll})
endif()

add_custom_command(
    OUTPUT ${NTDLL_PE} ${NTDLL_PE_STRIPPED}
    COMMAND ${SH4_PE_LD}
        -T ${SH4_PE_LDSCRIPT}
        --dll
        --subsystem console
        --image-base ${NTDLL_IMAGE_BASE}
        --section-alignment 0x1000 --file-alignment 0x200
        --entry 0
        --dynamicbase
        -Map ${CMAKE_CURRENT_BINARY_DIR}/ntdll.map
        -o ${NTDLL_PE}
        ${NTDLL_EDATA_OBJ}
        -b elf32-shl
        ${NTDLL_OBJECTS}
        --start-group ${NTDLL_LIBARCHIVE} ${SH4_USER_LIBGCC} --end-group
    COMMAND ${SH4_PE_OBJCOPY} --strip-debug --remove-section=.comment
        ${NTDLL_PE} ${NTDLL_PE_STRIPPED}
    DEPENDS
        ${SH4_PE_LDSCRIPT}
        ${NTDLL_EDATA_OBJ}
        ${NTDLL_OBJECTS}
        ${NTDLL_OBJECT_LIBS}
        ${NTDLL_LIBARCHIVE}
    COMMAND_EXPAND_LISTS
    VERBATIM
    COMMENT "Linking ntdll.dll (PE)")

add_custom_target(ntdll_pe DEPENDS ${NTDLL_PE_STRIPPED})

# ntdll_vista.dll (dll/ntdll/nt_0600): the NT 6 Rtl functions (SRW locks,
# condition variables, run once, thread pools, locale names), which
# kernel32_vista.dll forwards to or imports
add_library(sh4_ntdll_vista_dll_objs OBJECT
    ${NTDLL_DIR}/nt_0600/DllMain.c
    ntdll_vista_sh4.c
    ${REACTOS_SOURCE_DIR}/sdk/lib/smlib/smclient.c)
target_compile_definitions(sh4_ntdll_vista_dll_objs PRIVATE __NTDLL__ _NTOSKRNL_ CRTDLL)
target_compile_options(sh4_ntdll_vista_dll_objs PRIVATE
    -U_WIN32_WINNT -D_WIN32_WINNT=0x600 -UWINVER -DWINVER=0x600)
target_include_directories(sh4_ntdll_vista_dll_objs BEFORE PRIVATE
    ${NTDLL_DIR}/nt_0600
    ${NTDLL_DIR}/nt_0600/include
    ${REACTOS_SOURCE_DIR}/sdk/lib/smlib
    ${REACTOS_SOURCE_DIR}/sdk/include/reactos/subsys
    ${REACTOS_SOURCE_DIR}/sdk/lib/pseh/include)
set_target_properties(sh4_ntdll_vista_dll_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_ntdll_vista_dll_objs psdk xdk)

sh4_pe_module(ntdll_vista
    DLL
    FILE ntdll_vista.dll
    BASE 0x7c8c0000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${NTDLL_DIR}/nt_0600/ntdll_vista.spec
    OBJECTS sh4_ntdll_vista_dll_objs
    LIBRARIES sh4_ntdll_vista_objs sh4_um_rtl_vista sh4_um_pseh
    IMPORTS ntdll)
