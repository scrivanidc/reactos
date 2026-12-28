/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     <tgmath.h> for the puzzle collection
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The collection includes <tgmath.h> so that its math on floats stays in
 * float, the fast precision of the SH-4's FPU. The port's C headers have
 * none (GCC's own is not on the include path of the build), so this one
 * does the same with C11 _Generic for the functions the collection calls:
 * a float argument takes the float function of msvcrt (sqrtf, sinf...),
 * anything else the double one. fabs is GCC's built-in (the FPU's fabs
 * instruction), and round, which msvcrt does not have, is made here from
 * floor and ceil (halfway cases away from zero, as C99's). HUGE_VAL is
 * GCC's constant: math.h makes it msvcrt's _HUGE, a data export.
 */

#ifndef DC_PUZZLES_TGMATH_H
#define DC_PUZZLES_TGMATH_H

#include <math.h>

#undef HUGE_VAL
#define HUGE_VAL __builtin_huge_val()

static __inline float dc_roundf(float x)
{
    return x >= 0.0f ? floorf(x + 0.5f) : ceilf(x - 0.5f);
}

static __inline double dc_round(double x)
{
    return x >= 0.0 ? floor(x + 0.5) : ceil(x - 0.5);
}

/* <name>(x): <name>f for a float x (a macro does not expand itself) */
#define DC_TG1(fn, fnf, x) _Generic((x), float: fnf, default: fn)(x)
#define DC_TG2(fn, fnf, x, y) _Generic((x) + (y), float: fnf, default: fn)((x), (y))

#define sqrt(x)     DC_TG1(sqrt, sqrtf, x)
#define sin(x)      DC_TG1(sin, sinf, x)
#define cos(x)      DC_TG1(cos, cosf, x)
#define tan(x)      DC_TG1(tan, tanf, x)
#define asin(x)     DC_TG1(asin, asinf, x)
#define acos(x)     DC_TG1(acos, acosf, x)
#define atan(x)     DC_TG1(atan, atanf, x)
#define floor(x)    DC_TG1(floor, floorf, x)
#define ceil(x)     DC_TG1(ceil, ceilf, x)
#define exp(x)      DC_TG1(exp, expf, x)
#define log(x)      DC_TG1(log, logf, x)
#define log10(x)    DC_TG1(log10, log10f, x)
#define atan2(y, x) DC_TG2(atan2, atan2f, y, x)
#define pow(x, y)   DC_TG2(pow, powf, x, y)
#define fmod(x, y)  DC_TG2(fmod, fmodf, x, y)
#define fabs(x)     _Generic((x), float: __builtin_fabsf, default: __builtin_fabs)(x)
#define round(x)    _Generic((x), float: dc_roundf, default: dc_round)(x)

#endif
