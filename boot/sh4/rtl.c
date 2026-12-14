/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Freestanding C runtime routines for the boot stub
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * GCC may emit calls to these even in freestanding code (structure copies,
 * zero initialization), so the stub must provide them.
 */

#include "dcldr.h"

void *memset(void *Destination, int Value, size_t Count)
{
    unsigned char *Byte = Destination;

    while (Count--)
        *Byte++ = (unsigned char)Value;

    return Destination;
}

void *memcpy(void *Destination, const void *Source, size_t Count)
{
    unsigned char *To = Destination;
    const unsigned char *From = Source;

    while (Count--)
        *To++ = *From++;

    return Destination;
}

void *memmove(void *Destination, const void *Source, size_t Count)
{
    unsigned char *To = Destination;
    const unsigned char *From = Source;

    if (To == From || Count == 0)
        return Destination;

    if (To < From)
    {
        while (Count--)
            *To++ = *From++;
    }
    else
    {
        To += Count;
        From += Count;
        while (Count--)
            *--To = *--From;
    }

    return Destination;
}

int memcmp(const void *Buffer1, const void *Buffer2, size_t Count)
{
    const unsigned char *Left = Buffer1, *Right = Buffer2;

    for (; Count; Count--, Left++, Right++)
    {
        if (*Left != *Right)
            return *Left - *Right;
    }
    return 0;
}

size_t strlen(const char *String)
{
    const char *End = String;

    while (*End)
        End++;

    return (size_t)(End - String);
}

int _stricmp(const char *String1, const char *String2)
{
    for (;; String1++, String2++)
    {
        int c1 = (unsigned char)*String1;
        int c2 = (unsigned char)*String2;

        if (c1 >= 'A' && c1 <= 'Z')
            c1 += 'a' - 'A';
        if (c2 >= 'A' && c2 <= 'Z')
            c2 += 'a' - 'A';
        if (c1 != c2 || c1 == 0)
            return c1 - c2;
    }
}

/* EOF */
