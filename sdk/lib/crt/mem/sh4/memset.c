/*
 * PROJECT:     ReactOS CRT library
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     memset for SH-4
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Fills with aligned 32-bit words, and 16-bit halves at the edges: the
 * Dreamcast video RAM does not take 8-bit writes (see memcpy.c), so bytes
 * are left only for an odd start or an odd length. A word loop is also
 * much faster than the generic byte loop.
 */

#include <string.h>

/* Keep GCC from turning these loops back into memcpy/memset calls */
#pragma GCC optimize("no-tree-loop-distribute-patterns")

void * __cdecl memset(void *dest, int value, size_t count)
{
    unsigned char *d = (unsigned char *)dest;
    unsigned char c = (unsigned char)value;
    unsigned short h = (unsigned short)(c * 0x0101U);
    unsigned int w = c * 0x01010101U;
    unsigned int *dw;

    if (((size_t)d & 1) && (count > 0))
    {
        *d++ = c;
        count--;
    }
    if (((size_t)d & 2) && (count >= 2))
    {
        *(unsigned short *)d = h;
        d += 2;
        count -= 2;
    }

    dw = (unsigned int *)d;
    while (count >= 16)
    {
        dw[0] = w;
        dw[1] = w;
        dw[2] = w;
        dw[3] = w;
        dw += 4;
        count -= 16;
    }
    while (count >= 4)
    {
        *dw++ = w;
        count -= 4;
    }
    d = (unsigned char *)dw;

    if (count >= 2)
    {
        *(unsigned short *)d = h;
        d += 2;
        count -= 2;
    }
    if (count > 0)
        *d = c;

    return dest;
}
