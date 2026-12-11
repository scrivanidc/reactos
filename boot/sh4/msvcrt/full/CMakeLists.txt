#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the full (Wine-based) msvcrt.dll of dll/win32/msvcrt
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# The C runtime of explorer, its DLLs and cmd.exe, with the libraries
# upstream links into it (crtmath, setjmp of vcruntime).
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../../pe/sh4pe.cmake)

set(MSVCRT_DIR ${REACTOS_SOURCE_DIR}/dll/win32/msvcrt)

# As dll/win32/msvcrt does: its own CRT headers instead of the global ones
get_property(_include_dirs DIRECTORY . PROPERTY INCLUDE_DIRECTORIES)
list(REMOVE_ITEM _include_dirs "${REACTOS_SOURCE_DIR}/sdk/include/crt")
set_property(DIRECTORY . PROPERTY INCLUDE_DIRECTORIES ${_include_dirs})

set(MSVCRT_DEFINITIONS
    _CRTIMP=
    ARRAY_SIZE=_countof
    I64_MIN=_I64_MIN
    I64_MAX=_I64_MAX
    UI64_MAX=_UI64_MAX
    x87_asin=asin
    math_error=_invoke_matherr
    asm_sqrt=sqrt
    asm_sqrtf=sqrtf
    _MSVCR_VER=0
    # The Wine vadefs.h does not define it (vcruntime.h packs with it)
    _CRT_PACKING=8
    SH4_SDK_INTRIN_H="${REACTOS_SOURCE_DIR}/sdk/include/vcruntime/intrin.h")

set(MSVCRT_SOURCE
    cpp.c
    except.c
    handler4.c
    undname.c
    reactos/misc.c
    concurrency.c
    console.c
    ctype.c
    data.c
    dir.c
    environ.c
    errno.c
    exit.c
    file.c
    heap.c
    locale.c
    lock.c
    main.c
    math.c
    mbcs.c
    misc.c
    process.c
    scanf.c
    sincos.c
    string.c
    thread.c
    time.c
    wcs.c)
list(TRANSFORM MSVCRT_SOURCE PREPEND ${MSVCRT_DIR}/)
list(APPEND MSVCRT_SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/msvcrt_full_sh4.c)

add_library(sh4_msvcrt_full_objs OBJECT ${MSVCRT_SOURCE})
target_compile_definitions(sh4_msvcrt_full_objs PRIVATE ${MSVCRT_DEFINITIONS})
# This requires NT6 (C only: the assembler puts the definitions last)
target_compile_options(sh4_msvcrt_full_objs PRIVATE
    "$<$<COMPILE_LANGUAGE:C>:-U_WIN32_WINNT>" "$<$<COMPILE_LANGUAGE:C>:-D_WIN32_WINNT=0x601>"
    "$<$<COMPILE_LANGUAGE:C>:-UWINVER>" "$<$<COMPILE_LANGUAGE:C>:-DWINVER=0x601>")
target_include_directories(sh4_msvcrt_full_objs BEFORE PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${REACTOS_SOURCE_DIR}/sdk/include/wine
    ${MSVCRT_DIR}/include
    ${MSVCRT_DIR})
set_target_properties(sh4_msvcrt_full_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_msvcrt_full_objs psdk xdk)

# crtmath and vcruntime (setjmp): the static libraries upstream msvcrt
# links. sdk/lib/crt/math/math.cmake has only the integer routines for
# SH-4 (its kernel ABI has no floating point): this is the C code of the
# arm64 list, with math/sh4/atan2.c and the portable sin/cos.
set(CRT_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/crt)
set(CRTMATH_SOURCE
    float/chgsign.c float/copysign.c float/fpclass.c float/scalb.c
    math/_chgsignf.c math/_dclass.c math/_dsign.c math/_dtest.c
    math/_fdclass.c math/_fdsign.c math/_fdtest.c math/_finite.c
    math/_finitef.c math/_isnan.c math/_isnanf.c math/_invoke_matherr.c
    math/abs.c math/div.c math/exp2f.c math/labs.c math/nextafter.c
    math/nextafterf.c math/nexttowardf.c math/round.c math/roundf.c
    math/scalbn.c math/scalbnf.c
    math/__math_divzero.c math/__math_invalid.c math/__math_oflow.c
    math/__math_uflow.c math/__math_xflow.c math/__rem_pio2.c
    math/__rem_pio2_large.c math/__tan.c math/atan.c math/ceil.c
    math/ceilf.c math/cos.c math/exp.c math/exp_data.c math/fabs.c
    math/fabsf.c math/floor.c math/floorf.c math/fmod.c math/ldexp.c
    math/log.c math/log_data.c math/log10.c math/pow.c math/pow_data.c
    math/sin.c math/sqrt.c math/sqrt_data.c math/sqrtf.c math/tan.c
    math/_hypotf.c math/_logb.c math/_logbf.c math/acosf.c math/asinf.c
    math/atan2f.c math/atanf.c math/coshf.c math/expf.c math/fmodf.c
    math/ilogb.c math/logb.c math/modff.c math/sinf.c math/sinhf.c
    math/tanf.c math/tanhf.c
    math/_copysignf.c math/log10f.c
    math/acos.c math/asin.c math/cosh.c math/cosf.c math/exp2.c
    math/hypot.c math/modf.c math/s_modf.c math/sinh.c math/tanh.c
    math/adjust.c math/cabs.c math/fdivbug.c math/frexp.c math/huge_val.c
    math/ieee754/j0_y0.c math/ieee754/j1_y1.c math/ieee754/jn_yn.c
    math/j0_y0.c math/j1_y1.c math/jn_yn.c math/ldiv.c math/logf.c
    math/powf.c math/trunc.c math/truncf.c
    math/sh4/atan2.c)
list(TRANSFORM CRTMATH_SOURCE PREPEND ${CRT_DIR}/)

add_library(sh4_msvcrt_crtmath_objs OBJECT ${CRTMATH_SOURCE})
target_compile_definitions(sh4_msvcrt_crtmath_objs PRIVATE
    _CRTBLD USE_MSVCRT_PREFIX __fma3_lib_init=__acrt_initialize_fma3)
target_include_directories(sh4_msvcrt_crtmath_objs BEFORE PRIVATE
    ${CRT_DIR} ${CRT_DIR}/include ${REACTOS_SOURCE_DIR}/sdk/include/crt)
set_target_properties(sh4_msvcrt_crtmath_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_msvcrt_crtmath_objs psdk xdk)

set(VCRT_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/vcruntime)
add_library(sh4_msvcrt_setjmp_objs OBJECT
    ${VCRT_DIR}/sh4/longjmp.c ${VCRT_DIR}/sh4/setjmp.S)
target_include_directories(sh4_msvcrt_setjmp_objs BEFORE PRIVATE
    ${REACTOS_SOURCE_DIR}/sdk/include/vcruntime ${REACTOS_SOURCE_DIR}/sdk/include/crt)
set_target_properties(sh4_msvcrt_setjmp_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_msvcrt_setjmp_objs psdk xdk)

sh4_pe_module(msvcrt
    DLL
    FILE msvcrt.dll
    BASE 0x77C10000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${MSVCRT_DIR}/msvcrt.spec
    OBJECTS sh4_msvcrt_full_objs
    LIBRARIES sh4_msvcrt_crtmath_objs sh4_msvcrt_setjmp_objs sh4_um_wine sh4_um_pseh
    IMPORTS user32 advapi32 kernel32_vista kernel32 ntdll)
