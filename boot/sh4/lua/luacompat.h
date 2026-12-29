/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Included before each source file of Lua
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * math.h makes HUGE_VAL msvcrt's _HUGE, a variable of the DLL: sh-elf-gcc
 * ignores dllimport, so the reference would be to _HUGE itself, not to
 * its import pointer, and the link fails. The compiler's own infinity is
 * the same value (as boot/sh4/puzzles/compat/tgmath.h does).
 */

#include <math.h>

#undef HUGE_VAL
#define HUGE_VAL __builtin_huge_val()
