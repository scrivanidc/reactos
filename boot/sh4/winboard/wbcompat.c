/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     What WinBoard needs of the C runtime that msvcrt lacks
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * time.h makes difftime _difftime64 (time_t is 64 bits), which msvcrt
 * exports from the Vista version only; its other 64-bit time functions
 * (_time64, _localtime64, _mktime64) are there.
 */

#include <time.h>

double __cdecl
_difftime64(__time64_t Time1, __time64_t Time2)
{
    return (double)(Time1 - Time2);
}
