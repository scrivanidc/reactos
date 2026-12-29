/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     C runtime functions PuTTY uses that the Windows Server 2003
 *              msvcrt does not export (they are -version=0x600+ in its spec)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * mbrtowc and wcrtomb (utils/stripctrl.c) on the msvcrt's mbtowc and
 * wctomb: the code pages of the console's system (1252, 437) have one byte
 * per character, so there is no shift state to keep. _difftime64 (pscp.c,
 * through difftime with a 64-bit time_t).
 */

#include <limits.h>
#include <stdlib.h>
#include <time.h>
#include <wchar.h>

size_t __cdecl mbrtowc(wchar_t *pwc, const char *s, size_t n, mbstate_t *ps)
{
    int result;

    (void)ps;
    if (!s)
        return 0;
    if (!n)
        return (size_t)-2;
    result = mbtowc(pwc, s, n);
    if (result < 0)
        return (size_t)-1;
    return (size_t)result;
}

size_t __cdecl wcrtomb(char *s, wchar_t wc, mbstate_t *ps)
{
    char buffer[MB_LEN_MAX];
    int result;

    (void)ps;
    if (!s)
    {
        s = buffer;
        wc = L'\0';
    }
    result = wctomb(s, wc);
    if (result < 0)
        return (size_t)-1;
    return (size_t)result;
}

double __cdecl _difftime64(__time64_t Time1, __time64_t Time2)
{
    return (double)(Time1 - Time2);
}
