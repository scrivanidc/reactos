/*
 * PROJECT:     ReactOS SH-4 port (Dreamcast)
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     C runtime functions Notepad++ calls that our msvcrt.dll lacks
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The msvcrt.dll of the port is the one of Windows Server 2003, and these
 * came with that of Windows Vista: Buffer.cpp takes the size of the file
 * it opens with _fseeki64 and _ftelli64, difftime is _difftime64 with the
 * 64-bit time_t. The files of the card are far below 2 GB: the 32-bit
 * calls do.
 */
#include <stdio.h>
#include <time.h>

int __cdecl _fseeki64(FILE *stream, __int64 offset, int origin)
{
    return fseek(stream, (long)offset, origin);
}

__int64 __cdecl _ftelli64(FILE *stream)
{
    return ftell(stream);
}

double __cdecl _difftime64(__time64_t time1, __time64_t time0)
{
    return (double)(time1 - time0);
}
