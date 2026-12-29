/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     msvcrt data that ftp.exe uses, through their import pointers
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * sh-elf-gcc ignores dllimport, and the import directory (gen-idata.py)
 * gives data only as __imp_ pointers: name the variables through them.
 * Force-included, so the CRT headers' declarations read the same way.
 */

#pragma once

extern int *__imp__fmode;
extern long *__imp__timezone;
extern int *__imp__daylight;

#define _fmode (*__imp__fmode)
#define _timezone (*__imp__timezone)
#define _daylight (*__imp__daylight)
