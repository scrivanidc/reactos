/*
 * PROJECT:     ReactOS CRT library
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     memset for SH-4
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Fills with aligned 32-bit words and uses bytes only at the edges: the
 * Dreamcast video RAM does not take 8-bit writes (see memcpy.c), and a
 * word loop is much faster than the generic byte loop.
 */

#include <string.h>

/* Keep GCC from turning these loops back into memcpy/memset calls */
#pragma GCC optimize("no-tree-loop-distribute-patterns")

void * __cdecl memset(void *dest, int value, size_t count)
{
    unsigned char *d = (unsigned char *)dest;
    unsigned char c = (unsigned char)value;

    if (count >= 8)
    {
        unsigned int w = c * 0x01010101U;
        unsigned int *dw;

        while ((size_t)d & 3)
        {
            *d++ = c;
            count--;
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
    }

    while (count > 0)
    {
        *d++ = c;
        count--;
    }

    return dest;
}
