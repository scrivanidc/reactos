/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Fills and copies to the screen through the SH-4 store queues
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The video RAM takes single writes at about 32 MB/s whatever their width:
 * the bus is limited by transactions, not bytes. A store queue sends 32
 * bytes in one burst, at about 81 MB/s (measured by the boot stub's
 * diagnostic screen). dcvideo maps the video RAM in the store queue area
 * (the TLB miss handler gives it 1 MB pages) and, if its self-test passed,
 * tells us where the frame buffer is there. We then take solid fills and
 * plain source copies to the screen, and inversions (DSTINVERT, PATINVERT
 * with a solid brush): the 32 byte aligned middle of every row goes out
 * through the store queues, the two ends with ordinary stores. Every other
 * operation is left to EngBitBlt. Rows read from the screen are read
 * through the cache a line ahead (pref).
 *
 * The frame buffer mapping is cached write-through, so the cache may hold
 * the old contents of a line written through the store queues: each such
 * line is invalidated (ocbi). Waiting for the last bursts by writing to
 * both queues follows KallistiOS (sq_wait).
 *
 * The video RAM drops byte writes: every store here is 16 or 32 bits.
 */

#include "framebuf.h"
#include <drivers/sh4/dcvideo.h>

#define DCSQ_LINE               32
#define DCSQ_AREA               0xE0000000UL

/* Engine ROP4 values (a ROP3 in both bytes: no mask) */
#define DCSQ_ROP4_BLACKNESS     0x0000
#define DCSQ_ROP4_WHITENESS     0xFFFF
#define DCSQ_ROP4_PATCOPY       0xF0F0
#define DCSQ_ROP4_SRCCOPY       0xCCCC
#define DCSQ_ROP4_DSTINVERT     0x5555
#define DCSQ_ROP4_PATINVERT     0x5A5A

typedef struct _DCSQ_BLT
{
    PPDEV ppdev;
    ULONG Bpp;              /* Bytes per pixel: 2 or 4 */
    ULONG Pattern;          /* Fill, XOR: the colour repeated over 32 bits */
    BOOLEAN Xor;            /* The target XOR Pattern, not Pattern */
    SURFOBJ *psoSrc;        /* Copy: the source; NULL for a fill */
    LONG dx, dy;            /* Copy: target position minus source position */
    BOOLEAN Up;             /* Rows from the bottom one up */
    BOOLEAN ViaBuffer;      /* Source and target share rows: read each first */
} DCSQ_BLT;

typedef struct _DCSQ_ENUMRECTS
{
    ULONG c;
    RECTL arcl[8];
} DCSQ_ENUMRECTS;

static __inline VOID
DcSqFlush(volatile ULONG *Queue)
{
    __asm__ __volatile__("pref @%0" : : "r"(Queue) : "memory");
}

static __inline VOID
DcSqInvalidate(PVOID Address)
{
    __asm__ __volatile__("ocbi @%0" : : "r"(Address) : "memory");
}

/* A write to a queue waits until its previous burst has gone out */
static __inline VOID
DcSqWait(VOID)
{
    volatile ULONG *Queue = (volatile ULONG *)DCSQ_AREA;

    Queue[0] = 0;
    Queue[8] = 0;
}

/* 32 bits from a source that may be only 16 bit aligned */
static __inline ULONG
DcSqLoad32(const BYTE *Src)
{
    if ((ULONG_PTR)Src & 2)
        return ((const USHORT *)Src)[0] | ((ULONG)((const USHORT *)Src)[1] << 16);
    return *(const ULONG *)Src;
}

/* Bytes bytes (even) at Dst, the cached mapping, and Sq, its store queue
   alias */
static VOID
DcSqFillRow(PBYTE Dst, ULONG_PTR Sq, ULONG Bytes, ULONG Pattern)
{
    if (((ULONG_PTR)Dst & 2) && Bytes >= 2)
    {
        *(volatile USHORT *)Dst = (USHORT)Pattern;
        Dst += 2;
        Sq += 2;
        Bytes -= 2;
    }
    while (((ULONG_PTR)Dst & (DCSQ_LINE - 1)) && Bytes >= 4)
    {
        *(volatile ULONG *)Dst = Pattern;
        Dst += 4;
        Sq += 4;
        Bytes -= 4;
    }

    /* Dst is on a line boundary here whenever a whole line is left */
    while (Bytes >= DCSQ_LINE)
    {
        volatile ULONG *Queue = (volatile ULONG *)Sq;

        Queue[0] = Pattern;
        Queue[1] = Pattern;
        Queue[2] = Pattern;
        Queue[3] = Pattern;
        Queue[4] = Pattern;
        Queue[5] = Pattern;
        Queue[6] = Pattern;
        Queue[7] = Pattern;
        DcSqFlush(Queue);
        DcSqInvalidate(Dst);
        Dst += DCSQ_LINE;
        Sq += DCSQ_LINE;
        Bytes -= DCSQ_LINE;
    }

    while (Bytes >= 4)
    {
        *(volatile ULONG *)Dst = Pattern;
        Dst += 4;
        Bytes -= 4;
    }
    if (Bytes >= 2)
        *(volatile USHORT *)Dst = (USHORT)Pattern;
}

/* The target XOR Pattern, Bytes bytes (even) at Dst and Sq */
static VOID
DcSqXorRow(PBYTE Dst, ULONG_PTR Sq, ULONG Bytes, ULONG Pattern)
{
    if (((ULONG_PTR)Dst & 2) && Bytes >= 2)
    {
        *(volatile USHORT *)Dst ^= (USHORT)Pattern;
        Dst += 2;
        Sq += 2;
        Bytes -= 2;
    }
    while (((ULONG_PTR)Dst & (DCSQ_LINE - 1)) && Bytes >= 4)
    {
        *(volatile ULONG *)Dst ^= Pattern;
        Dst += 4;
        Sq += 4;
        Bytes -= 4;
    }

    while (Bytes >= DCSQ_LINE)
    {
        volatile ULONG *Queue = (volatile ULONG *)Sq;
        const ULONG *S = (const ULONG *)Dst;

        /* The next line of the row comes into the cache meanwhile */
        if (Bytes >= 2 * DCSQ_LINE)
            __asm__ __volatile__("pref @%0" : : "r"(Dst + DCSQ_LINE));
        Queue[0] = S[0] ^ Pattern;
        Queue[1] = S[1] ^ Pattern;
        Queue[2] = S[2] ^ Pattern;
        Queue[3] = S[3] ^ Pattern;
        Queue[4] = S[4] ^ Pattern;
        Queue[5] = S[5] ^ Pattern;
        Queue[6] = S[6] ^ Pattern;
        Queue[7] = S[7] ^ Pattern;
        DcSqFlush(Queue);
        DcSqInvalidate(Dst);
        Dst += DCSQ_LINE;
        Sq += DCSQ_LINE;
        Bytes -= DCSQ_LINE;
    }

    while (Bytes >= 4)
    {
        *(volatile ULONG *)Dst ^= Pattern;
        Dst += 4;
        Bytes -= 4;
    }
    if (Bytes >= 2)
        *(volatile USHORT *)Dst ^= (USHORT)Pattern;
}

/* The same with the pixels of Src (at least 16 bit aligned) */
static VOID
DcSqCopyRow(PBYTE Dst, ULONG_PTR Sq, const BYTE *Src, ULONG Bytes)
{
    if (((ULONG_PTR)Dst & 2) && Bytes >= 2)
    {
        *(volatile USHORT *)Dst = *(const USHORT *)Src;
        Dst += 2;
        Sq += 2;
        Src += 2;
        Bytes -= 2;
    }
    while (((ULONG_PTR)Dst & (DCSQ_LINE - 1)) && Bytes >= 4)
    {
        *(volatile ULONG *)Dst = DcSqLoad32(Src);
        Dst += 4;
        Sq += 4;
        Src += 4;
        Bytes -= 4;
    }

    if (!((ULONG_PTR)Src & 3))
    {
        while (Bytes >= DCSQ_LINE)
        {
            volatile ULONG *Queue = (volatile ULONG *)Sq;
            const ULONG *S = (const ULONG *)Src;

            /* Only inside the source: a prefetch can fault */
            if (Bytes >= 2 * DCSQ_LINE)
                __asm__ __volatile__("pref @%0" : : "r"(Src + DCSQ_LINE));
            Queue[0] = S[0];
            Queue[1] = S[1];
            Queue[2] = S[2];
            Queue[3] = S[3];
            Queue[4] = S[4];
            Queue[5] = S[5];
            Queue[6] = S[6];
            Queue[7] = S[7];
            DcSqFlush(Queue);
            DcSqInvalidate(Dst);
            Dst += DCSQ_LINE;
            Sq += DCSQ_LINE;
            Src += DCSQ_LINE;
            Bytes -= DCSQ_LINE;
        }
    }
    else
    {
        while (Bytes >= DCSQ_LINE)
        {
            volatile ULONG *Queue = (volatile ULONG *)Sq;
            const USHORT *S = (const USHORT *)Src;
            ULONG i;

            if (Bytes >= 2 * DCSQ_LINE)
                __asm__ __volatile__("pref @%0" : : "r"(Src + DCSQ_LINE));
            for (i = 0; i < 8; i++)
                Queue[i] = S[2 * i] | ((ULONG)S[2 * i + 1] << 16);
            DcSqFlush(Queue);
            DcSqInvalidate(Dst);
            Dst += DCSQ_LINE;
            Sq += DCSQ_LINE;
            Src += DCSQ_LINE;
            Bytes -= DCSQ_LINE;
        }
    }

    while (Bytes >= 4)
    {
        *(volatile ULONG *)Dst = DcSqLoad32(Src);
        Dst += 4;
        Src += 4;
        Bytes -= 4;
    }
    if (Bytes >= 2)
        *(volatile USHORT *)Dst = *(const USHORT *)Src;
}

/* A screen row (at least 16 bit aligned, Bytes even) into the row buffer,
   a cache line ahead: word loads from the screen, word or halfword stores
   to the buffer as its alignment allows */
static VOID
DcSqReadRow(PBYTE Buffer, const BYTE *Src, ULONG Bytes)
{
    if (((ULONG_PTR)Src & 2) && Bytes >= 2)
    {
        *(USHORT *)Buffer = *(const USHORT *)Src;
        Buffer += 2;
        Src += 2;
        Bytes -= 2;
    }

    if (!((ULONG_PTR)Buffer & 3))
    {
        while (Bytes >= DCSQ_LINE)
        {
            const ULONG *S = (const ULONG *)Src;
            ULONG *D = (ULONG *)Buffer;

            if (Bytes >= 2 * DCSQ_LINE)
                __asm__ __volatile__("pref @%0" : : "r"(Src + DCSQ_LINE));
            D[0] = S[0];
            D[1] = S[1];
            D[2] = S[2];
            D[3] = S[3];
            D[4] = S[4];
            D[5] = S[5];
            D[6] = S[6];
            D[7] = S[7];
            Buffer += DCSQ_LINE;
            Src += DCSQ_LINE;
            Bytes -= DCSQ_LINE;
        }
        while (Bytes >= 4)
        {
            *(ULONG *)Buffer = *(const ULONG *)Src;
            Buffer += 4;
            Src += 4;
            Bytes -= 4;
        }
    }
    else
    {
        while (Bytes >= 4)
        {
            ULONG Word;
            ULONG i, n = min(Bytes, DCSQ_LINE) / 4;

            if (Bytes >= 2 * DCSQ_LINE)
                __asm__ __volatile__("pref @%0" : : "r"(Src + DCSQ_LINE));
            for (i = 0; i < n; i++)
            {
                Word = ((const ULONG *)Src)[i];
                ((USHORT *)Buffer)[2 * i] = (USHORT)Word;
                ((USHORT *)Buffer)[2 * i + 1] = (USHORT)(Word >> 16);
            }
            Buffer += 4 * n;
            Src += 4 * n;
            Bytes -= 4 * n;
        }
    }
    if (Bytes >= 2)
        *(USHORT *)Buffer = *(const USHORT *)Src;
}

static VOID
DcSqBltRect(DCSQ_BLT *Blt, const RECTL *prcl)
{
    PPDEV ppdev = Blt->ppdev;
    LONG Delta = (LONG)ppdev->ScreenDelta;
    ULONG Bytes = (ULONG)(prcl->right - prcl->left) * Blt->Bpp;
    LONG Rows = prcl->bottom - prcl->top;
    LONG Offset = prcl->top * Delta + prcl->left * (LONG)Blt->Bpp;
    LONG Step = Delta;
    const BYTE *Src = NULL;
    LONG SrcStep = 0;

    if (Blt->psoSrc)
    {
        SrcStep = Blt->psoSrc->lDelta;
        Src = (const BYTE *)Blt->psoSrc->pvScan0 +
              (prcl->top - Blt->dy) * SrcStep +
              (prcl->left - Blt->dx) * (LONG)Blt->Bpp;
    }
    if (Blt->Up)
    {
        Offset += (Rows - 1) * Delta;
        Step = -Delta;
        if (Src)
        {
            Src += (Rows - 1) * SrcStep;
            SrcStep = -SrcStep;
        }
    }

    for (; Rows > 0; Rows--)
    {
        PBYTE Dst = (PBYTE)ppdev->ScreenPtr + Offset;
        ULONG_PTR Sq = ppdev->SqFrameBuffer + Offset;

        if (Blt->Xor)
        {
            DcSqXorRow(Dst, Sq, Bytes, Blt->Pattern);
        }
        else if (!Src)
        {
            DcSqFillRow(Dst, Sq, Bytes, Blt->Pattern);
        }
        else if (Blt->ViaBuffer)
        {
            /* Aligned like the target, for whole word loads */
            PBYTE Buffer = (PBYTE)ppdev->SqRow + ((ULONG_PTR)Dst & 3);

            DcSqReadRow(Buffer, Src, Bytes);
            DcSqCopyRow(Dst, Sq, Buffer, Bytes);
        }
        else
        {
            DcSqCopyRow(Dst, Sq, Src, Bytes);
        }

        Offset += Step;
        if (Src)
            Src += SrcStep;
    }
}

static __inline BOOLEAN
DcSqIntersect(RECTL *Out, const RECTL *A, const RECTL *B)
{
    Out->left = max(A->left, B->left);
    Out->top = max(A->top, B->top);
    Out->right = min(A->right, B->right);
    Out->bottom = min(A->bottom, B->bottom);
    return (Out->left < Out->right) && (Out->top < Out->bottom);
}

/* The operation through the store queues, or FALSE for EngBitBlt */
static BOOLEAN
DcSqBitBlt(
    SURFOBJ *psoTrg,
    SURFOBJ *psoSrc,
    SURFOBJ *psoMask,
    CLIPOBJ *pco,
    XLATEOBJ *pxlo,
    RECTL *prclTrg,
    POINTL *pptlSrc,
    BRUSHOBJ *pbo,
    ROP4 rop4)
{
    PPDEV ppdev = (PPDEV)psoTrg->dhpdev;
    DCSQ_BLT Blt;
    RECTL Screen, Target, Part;
    ULONG Direction = CD_RIGHTDOWN;

    if (!ppdev || !ppdev->SqFrameBuffer || psoTrg->pvScan0 != ppdev->ScreenPtr ||
        psoMask || prclTrg->left >= prclTrg->right || prclTrg->top >= prclTrg->bottom)
    {
        return FALSE;
    }

    RtlZeroMemory(&Blt, sizeof(Blt));
    Blt.ppdev = ppdev;
    Blt.Bpp = ppdev->BitsPerPixel / 8;

    switch (rop4 & 0xFFFF)
    {
        case DCSQ_ROP4_PATCOPY:
            if (!pbo || pbo->iSolidColor == 0xFFFFFFFF)
                return FALSE;
            Blt.Pattern = pbo->iSolidColor;
            break;

        case DCSQ_ROP4_BLACKNESS:
            Blt.Pattern = 0;
            break;

        case DCSQ_ROP4_WHITENESS:
            Blt.Pattern = 0xFFFFFFFF;
            break;

        case DCSQ_ROP4_DSTINVERT:
            Blt.Pattern = 0xFFFFFFFF;
            Blt.Xor = TRUE;
            break;

        case DCSQ_ROP4_PATINVERT:
            if (!pbo || pbo->iSolidColor == 0xFFFFFFFF)
                return FALSE;
            Blt.Pattern = pbo->iSolidColor;
            Blt.Xor = TRUE;
            break;

        case DCSQ_ROP4_SRCCOPY:
            if (!psoSrc || !pptlSrc || psoSrc->iType != STYPE_BITMAP || !psoSrc->pvScan0 ||
                psoSrc->iBitmapFormat != psoTrg->iBitmapFormat ||
                (pxlo && !(pxlo->flXlate & XO_TRIVIAL)))
            {
                return FALSE;
            }
            Blt.psoSrc = psoSrc;
            Blt.dx = prclTrg->left - pptlSrc->x;
            Blt.dy = prclTrg->top - pptlSrc->y;
            if (psoSrc->pvScan0 == psoTrg->pvScan0)
            {
                if (!Blt.dx && !Blt.dy)
                    return TRUE;
                /* Rows away from the overlap, rectangles likewise */
                Blt.Up = (Blt.dy > 0);
                Blt.ViaBuffer = (Blt.dy == 0);
                if (Blt.dy > 0)
                    Direction = (Blt.dx > 0) ? CD_LEFTUP : CD_RIGHTUP;
                else
                    Direction = (Blt.dx > 0) ? CD_LEFTDOWN : CD_RIGHTDOWN;
            }
            break;

        default:
            return FALSE;
    }

    if (Blt.Bpp == 2)
        Blt.Pattern = (Blt.Pattern & 0xFFFF) | (Blt.Pattern << 16);

    Screen.left = 0;
    Screen.top = 0;
    Screen.right = ppdev->ScreenWidth;
    Screen.bottom = ppdev->ScreenHeight;
    if (!DcSqIntersect(&Target, prclTrg, &Screen))
        return TRUE;

    if (!pco || pco->iDComplexity == DC_TRIVIAL)
    {
        DcSqBltRect(&Blt, &Target);
    }
    else if (pco->iDComplexity == DC_RECT)
    {
        if (DcSqIntersect(&Part, &Target, &pco->rclBounds))
            DcSqBltRect(&Blt, &Part);
    }
    else
    {
        DCSQ_ENUMRECTS Enum;
        BOOL More;
        ULONG i;

        CLIPOBJ_cEnumStart(pco, FALSE, CT_RECTANGLES, Direction, 0);
        do
        {
            More = CLIPOBJ_bEnum(pco, sizeof(Enum), (ULONG *)&Enum);
            for (i = 0; i < Enum.c; i++)
            {
                if (DcSqIntersect(&Part, &Target, &Enum.arcl[i]))
                    DcSqBltRect(&Blt, &Part);
            }
        } while (More);
    }

    DcSqWait();
    return TRUE;
}

BOOL APIENTRY
DrvBitBlt(
    SURFOBJ *psoTrg,
    SURFOBJ *psoSrc,
    SURFOBJ *psoMask,
    CLIPOBJ *pco,
    XLATEOBJ *pxlo,
    RECTL *prclTrg,
    POINTL *pptlSrc,
    POINTL *pptlMask,
    BRUSHOBJ *pbo,
    POINTL *pptlBrush,
    ROP4 rop4)
{
    if (DcSqBitBlt(psoTrg, psoSrc, psoMask, pco, pxlo, prclTrg, pptlSrc, pbo, rop4))
        return TRUE;

    return EngBitBlt(psoTrg, psoSrc, psoMask, pco, pxlo, prclTrg, pptlSrc, pptlMask,
                     pbo, pptlBrush, rop4);
}

/* Asks dcvideo for the store queue alias of the frame buffer: TRUE when
   the screen is to be hooked */
BOOL
DcSqEnable(PPDEV ppdev)
{
    DCVIDEO_STORE_QUEUES Queues;
    ULONG Returned;

    ppdev->SqFrameBuffer = 0;
    if ((ppdev->BitsPerPixel != 16 && ppdev->BitsPerPixel != 32) ||
        ppdev->ScreenWidth * (ppdev->BitsPerPixel / 8) > DCSQ_MAX_ROW)
    {
        return FALSE;
    }

    if (EngDeviceIoControl(ppdev->hDriver, IOCTL_DCVIDEO_QUERY_STORE_QUEUES,
                           NULL, 0, &Queues, sizeof(Queues), &Returned) ||
        Returned < sizeof(Queues) || !Queues.FrameBuffer)
    {
        return FALSE;
    }

    ppdev->SqFrameBuffer = Queues.FrameBuffer;
    return TRUE;
}
