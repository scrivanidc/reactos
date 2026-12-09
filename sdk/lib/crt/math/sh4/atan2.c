/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     atan2 for user mode on SH-4
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The other architectures use assembly or SSE2 code. This is a portable
 * double precision version: atan on [0, 1] by an odd polynomial after the
 * reduction atan(x) = pi/4 + atan((x - 1) / (x + 1)) for x > tan(pi/8),
 * then unfolded to the four quadrants.
 */

#include <math.h>

#define ATAN2_PI        3.14159265358979323846
#define ATAN2_HALF_PI   1.57079632679489661923
#define ATAN2_QUARTER_PI 0.78539816339744830962
#define ATAN2_TAN_PI_8  0.41421356237309504880

/* atan(x) for |x| <= tan(pi/8): Taylor series to x^21 (error < 1e-11) */
static double atan_small(double x)
{
    double x2 = x * x;
    double sum = 0.0;
    int k;

    for (k = 21; k >= 1; k -= 2)
        sum = ((k & 2) ? -1.0 : 1.0) / k + x2 * sum;
    /* Terms alternate +1/1, -1/3, +1/5...: (k & 2) is set for 3, 7, 11... */
    return x * sum;
}

/* atan(x) for 0 <= x <= 1 */
static double atan_unit(double x)
{
    if (x <= ATAN2_TAN_PI_8)
        return atan_small(x);
    return ATAN2_QUARTER_PI + atan_small((x - 1.0) / (x + 1.0));
}

double atan2(double y, double x)
{
    double ay = (y < 0) ? -y : y;
    double ax = (x < 0) ? -x : x;
    double a;

    if ((x != x) || (y != y))
        return x + y;   /* NaN */
    if ((ax == 0.0) && (ay == 0.0))
        return (x < 0 || (x == 0.0 && 1.0 / x < 0)) ? ((y < 0 || (y == 0.0 && 1.0 / y < 0)) ? -ATAN2_PI : ATAN2_PI) : y;

    /* First octant, then unfold */
    if (ay <= ax)
        a = atan_unit(ay / ax);
    else
        a = ATAN2_HALF_PI - atan_unit(ax / ay);
    if (x < 0)
        a = ATAN2_PI - a;
    return (y < 0) ? -a : a;
}
