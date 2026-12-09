/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Math routines for win32k
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The kernel CRT of the SH-4 port has no floating point routines (the
 * kernel ABI reserves the FPU). win32k, built with the FPU (SH4_KERNEL_FPU),
 * needs a few for arcs, ellipses and transforms. In the kernel ABI
 * (-m4-single-only) double is single precision, so these are single
 * precision routines, accurate enough for drawing.
 */

#include <stddef.h>

#define DC_PI           3.14159265358979f
#define DC_HALF_PI      1.57079632679490f
#define DC_TWO_PI       6.28318530717959f

/* 2^23: from there on every float is an integer */
#define DC_INTEGRAL     8388608.0f

double __cdecl floor(double x);
double __cdecl ceil(double x);
float __cdecl sqrtf(float x);
double __cdecl sqrt(double x);
double __cdecl sin(double x);
double __cdecl cos(double x);
double __cdecl tan(double x);
double __cdecl atan2(double y, double x);
unsigned int __cdecl _rotl(unsigned int value, int shift);

double __cdecl floor(double x)
{
    float f = (float)x, t;

    if ((f >= DC_INTEGRAL) || (f <= -DC_INTEGRAL) || (f != f))
        return x;
    t = (float)(long)f;
    return (t > f) ? t - 1.0f : t;
}

double __cdecl ceil(double x)
{
    float f = (float)x, t;

    if ((f >= DC_INTEGRAL) || (f <= -DC_INTEGRAL) || (f != f))
        return x;
    t = (float)(long)f;
    return (t < f) ? t + 1.0f : t;
}

float __cdecl sqrtf(float x)
{
    /* FSQRT (the builtin would call sqrtf for errno) */
    __asm__("fsqrt %0" : "+f" (x));
    return x;
}

double __cdecl sqrt(double x)
{
    return sqrtf((float)x);
}

/* sin(x) for x in [-pi/2, pi/2]: odd polynomial (error below 1e-6) */
static float DcSinCore(float x)
{
    float x2 = x * x;

    return x * (1.0f + x2 * (-1.6666667e-1f + x2 * (8.3333310e-3f +
           x2 * (-1.9840874e-4f + x2 * 2.7525562e-6f))));
}

double __cdecl sin(double x)
{
    float f = (float)x;

    /* Down to [-pi, pi], then to [-pi/2, pi/2] with sin(pi - x) = sin(x) */
    f -= DC_TWO_PI * (float)floor((f + DC_PI) / DC_TWO_PI);
    if (f > DC_HALF_PI)
        f = DC_PI - f;
    else if (f < -DC_HALF_PI)
        f = -DC_PI - f;
    return DcSinCore(f);
}

double __cdecl cos(double x)
{
    return sin((float)x + DC_HALF_PI);
}

double __cdecl tan(double x)
{
    return (float)sin(x) / (float)cos(x);
}

/* atan(x) for x in [0, 1]: polynomial in x (error below 1e-5 rad) */
static float DcAtanCore(float x)
{
    float x2 = x * x;

    return x * (0.99997726f + x2 * (-0.33262347f + x2 * (0.19354346f +
           x2 * (-0.11643287f + x2 * (0.05265332f + x2 * -0.01172120f)))));
}

double __cdecl atan2(double y, double x)
{
    float fy = (float)y, fx = (float)x;
    float ay = (fy < 0) ? -fy : fy, ax = (fx < 0) ? -fx : fx;
    float a;

    if ((ax == 0.0f) && (ay == 0.0f))
        return 0.0f;

    /* atan in the first octant, then unfold */
    if (ay <= ax)
        a = DcAtanCore(ay / ax);
    else
        a = DC_HALF_PI - DcAtanCore(ax / ay);
    if (fx < 0)
        a = DC_PI - a;
    return (fy < 0) ? -a : a;
}

unsigned int __cdecl _rotl(unsigned int value, int shift)
{
    shift &= 31;
    return shift ? (value << shift) | (value >> (32 - shift)) : value;
}

/* EOF */
