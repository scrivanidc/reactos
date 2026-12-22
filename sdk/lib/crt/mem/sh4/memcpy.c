/*
 * PROJECT:     ReactOS CRT library
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     memcpy and memmove for SH-4
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The generic C versions copy one byte at a time. Besides being slow,
 * that breaks on the Dreamcast: its video RAM does not take 8-bit writes,
 * so a byte loop into a framebuffer surface only updates part of each
 * pixel. These copy aligned 32-bit words, and 16-bit halves at the edges,
 * so that a span of 16-bit pixels is never written a byte at a time:
 * bytes are left only for odd addresses and odd lengths. When the two
 * pointers do not share 2-byte alignment, each half written is put
 * together from two bytes of the source.
 * Both handle overlapping buffers, like the generic memcpy did.
 */

#include <string.h>

/* Keep GCC from turning these loops back into memcpy/memset calls */
#pragma GCC optimize("no-tree-loop-distribute-patterns")

typedef unsigned int MEM_WORD;
typedef unsigned short MEM_HALF;

static
void
MemCopyForward(unsigned char *d, const unsigned char *s, size_t n)
{
    if ((n >= 2) && ((size_t)d & 1))
    {
        *d++ = *s++;
        n--;
    }

    if ((((size_t)d ^ (size_t)s) & 3) == 0)
    {
        MEM_WORD *dw;
        const MEM_WORD *sw;

        /* d is even here */
        if (((size_t)d & 2) && (n >= 2))
        {
            *(MEM_HALF *)d = *(const MEM_HALF *)s;
            d += 2;
            s += 2;
            n -= 2;
        }
        dw = (MEM_WORD *)d;
        sw = (const MEM_WORD *)s;
        /* A cache line at a time, the next line of the source prefetched:
           reads of video RAM (scrolls, saving what a menu covers) otherwise
           wait for each line fill. The prefetch stays inside the source, so
           it never touches an address the copy would not read. */
        while (n >= 32)
        {
            MEM_WORD w0, w1, w2, w3, w4, w5, w6, w7;

            if (n >= 64)
                __builtin_prefetch(sw + 8);
            w0 = sw[0];
            w1 = sw[1];
            w2 = sw[2];
            w3 = sw[3];
            w4 = sw[4];
            w5 = sw[5];
            w6 = sw[6];
            w7 = sw[7];
            dw[0] = w0;
            dw[1] = w1;
            dw[2] = w2;
            dw[3] = w3;
            dw[4] = w4;
            dw[5] = w5;
            dw[6] = w6;
            dw[7] = w7;
            dw += 8;
            sw += 8;
            n -= 32;
        }
        while (n >= 16)
        {
            MEM_WORD w0 = sw[0], w1 = sw[1], w2 = sw[2], w3 = sw[3];
            dw[0] = w0;
            dw[1] = w1;
            dw[2] = w2;
            dw[3] = w3;
            dw += 4;
            sw += 4;
            n -= 16;
        }
        while (n >= 4)
        {
            *dw++ = *sw++;
            n -= 4;
        }
        d = (unsigned char *)dw;
        s = (const unsigned char *)sw;
        if (n >= 2)
        {
            *(MEM_HALF *)d = *(const MEM_HALF *)s;
            d += 2;
            s += 2;
            n -= 2;
        }
    }
    else if ((((size_t)d ^ (size_t)s) & 1) == 0)
    {
        MEM_HALF *dh = (MEM_HALF *)d;
        const MEM_HALF *sh = (const MEM_HALF *)s;

        while (n >= 2)
        {
            *dh++ = *sh++;
            n -= 2;
        }
        d = (unsigned char *)dh;
        s = (const unsigned char *)sh;
    }
    else if (!((size_t)d & 1))
    {
        /* Even destination, odd source (little endian halves) */
        MEM_HALF *dh = (MEM_HALF *)d;

        while (n >= 2)
        {
            *dh++ = (MEM_HALF)(s[0] | (s[1] << 8));
            s += 2;
            n -= 2;
        }
        d = (unsigned char *)dh;
    }

    while (n > 0)
    {
        *d++ = *s++;
        n--;
    }
}

static
void
MemCopyBackward(unsigned char *d, const unsigned char *s, size_t n)
{
    /* d and s point past the end of the buffers */
    if ((n >= 2) && ((size_t)d & 1))
    {
        *--d = *--s;
        n--;
    }

    if ((((size_t)d ^ (size_t)s) & 3) == 0)
    {
        MEM_WORD *dw;
        const MEM_WORD *sw;

        /* d is even here */
        if (((size_t)d & 2) && (n >= 2))
        {
            d -= 2;
            s -= 2;
            *(MEM_HALF *)d = *(const MEM_HALF *)s;
            n -= 2;
        }
        dw = (MEM_WORD *)d;
        sw = (const MEM_WORD *)s;
        /* As in MemCopyForward, downwards */
        while (n >= 32)
        {
            MEM_WORD w0, w1, w2, w3, w4, w5, w6, w7;

            if (n >= 64)
                __builtin_prefetch(sw - 16);
            w0 = sw[-1];
            w1 = sw[-2];
            w2 = sw[-3];
            w3 = sw[-4];
            w4 = sw[-5];
            w5 = sw[-6];
            w6 = sw[-7];
            w7 = sw[-8];
            dw[-1] = w0;
            dw[-2] = w1;
            dw[-3] = w2;
            dw[-4] = w3;
            dw[-5] = w4;
            dw[-6] = w5;
            dw[-7] = w6;
            dw[-8] = w7;
            dw -= 8;
            sw -= 8;
            n -= 32;
        }
        while (n >= 16)
        {
            MEM_WORD w0 = sw[-1], w1 = sw[-2], w2 = sw[-3], w3 = sw[-4];
            dw[-1] = w0;
            dw[-2] = w1;
            dw[-3] = w2;
            dw[-4] = w3;
            dw -= 4;
            sw -= 4;
            n -= 16;
        }
        while (n >= 4)
        {
            *--dw = *--sw;
            n -= 4;
        }
        d = (unsigned char *)dw;
        s = (const unsigned char *)sw;
        if (n >= 2)
        {
            d -= 2;
            s -= 2;
            *(MEM_HALF *)d = *(const MEM_HALF *)s;
            n -= 2;
        }
    }
    else if ((((size_t)d ^ (size_t)s) & 1) == 0)
    {
        MEM_HALF *dh = (MEM_HALF *)d;
        const MEM_HALF *sh = (const MEM_HALF *)s;

        while (n >= 2)
        {
            *--dh = *--sh;
            n -= 2;
        }
        d = (unsigned char *)dh;
        s = (const unsigned char *)sh;
    }
    else if (!((size_t)d & 1))
    {
        /* Even destination, odd source (little endian halves) */
        MEM_HALF *dh = (MEM_HALF *)d;

        while (n >= 2)
        {
            s -= 2;
            *--dh = (MEM_HALF)(s[0] | (s[1] << 8));
            n -= 2;
        }
        d = (unsigned char *)dh;
    }

    while (n > 0)
    {
        *--d = *--s;
        n--;
    }
}

void * __cdecl memmove(void *dest, const void *src, size_t count)
{
    unsigned char *d = (unsigned char *)dest;
    const unsigned char *s = (const unsigned char *)src;

    if ((d <= s) || (d >= s + count))
        MemCopyForward(d, s, count);
    else
        MemCopyBackward(d + count, s + count, count);

    return dest;
}

void * __cdecl memcpy(void *dest, const void *src, size_t count)
{
    return memmove(dest, src, count);
}
