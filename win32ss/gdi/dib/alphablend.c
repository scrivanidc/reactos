/*
 * PROJECT:         Win32 subsystem
 * LICENSE:         See COPYING in the top level directory
 * FILE:            win32ss/gdi/dib/alphablend.c
 * PURPOSE:         AlphaBlend implementation suitable for all bit depths
 * PROGRAMMERS:     Jérôme Gardou
 */

#include <win32k.h>

#define NDEBUG
#include <debug.h>

typedef union
{
  ULONG ul;
  struct
  {
    UCHAR red;
    UCHAR green;
    UCHAR blue;
    UCHAR alpha;
  } col;
} NICEPIXEL32;

static __inline UCHAR
Clamp8(ULONG val)
{
  return (val > 255) ? 255 : (UCHAR)val;
}

BOOLEAN
DIB_XXBPP_AlphaBlend(SURFOBJ* Dest, SURFOBJ* Source, RECTL* DestRect,
                     RECTL* SourceRect, CLIPOBJ* ClipRegion,
                     XLATEOBJ* ColorTranslation, BLENDOBJ* BlendObj)
{
  INT DstX, DstY, SrcX, SrcY;
  BLENDFUNCTION BlendFunc;
  register NICEPIXEL32 DstPixel32;
  register NICEPIXEL32 SrcPixel32;
  UCHAR Alpha, SrcBpp = BitsPerFormat(Source->iBitmapFormat);
  EXLATEOBJ* pexlo;
  EXLATEOBJ exloSrcRGB, exloDstRGB, exloRGBSrc;
  PFN_DIB_PutPixel pfnDibPutPixel = DibFunctionsForBitmapFormat[Dest->iBitmapFormat].DIB_PutPixel;

  DPRINT("DIB_XXBPP_AlphaBlend: srcRect: (%d,%d)-(%d,%d), dstRect: (%d,%d)-(%d,%d)\n",
    SourceRect->left, SourceRect->top, SourceRect->right, SourceRect->bottom,
    DestRect->left, DestRect->top, DestRect->right, DestRect->bottom);

  BlendFunc = BlendObj->BlendFunction;
  if (BlendFunc.BlendOp != AC_SRC_OVER)
  {
    DPRINT1("BlendOp != AC_SRC_OVER\n");
    return FALSE;
  }
  if (BlendFunc.BlendFlags != 0)
  {
    DPRINT1("BlendFlags != 0\n");
    return FALSE;
  }
  if ((BlendFunc.AlphaFormat & ~AC_SRC_ALPHA) != 0)
  {
    DPRINT1("Unsupported AlphaFormat (0x%x)\n", BlendFunc.AlphaFormat);
    return FALSE;
  }
  if ((BlendFunc.AlphaFormat & AC_SRC_ALPHA) != 0 &&
    SrcBpp != 32)
  {
    DPRINT1("Source bitmap must be 32bpp when AC_SRC_ALPHA is set\n");
    return FALSE;
  }

  if (!ColorTranslation)
  {
    DPRINT1("ColorTranslation must not be NULL!\n");
    return FALSE;
  }

  pexlo = CONTAINING_RECORD(ColorTranslation, EXLATEOBJ, xlo);
  EXLATEOBJ_vInitialize(&exloSrcRGB, pexlo->ppalSrc, &gpalRGB, 0, 0, 0);
  EXLATEOBJ_vInitialize(&exloDstRGB, pexlo->ppalDst, &gpalRGB, 0, 0, 0);
  EXLATEOBJ_vInitialize(&exloRGBSrc, &gpalRGB, pexlo->ppalSrc, 0, 0, 0);

  SrcY = SourceRect->top;
  DstY = DestRect->top;
  while ( DstY < DestRect->bottom )
  {
    SrcX = SourceRect->left;
    DstX = DestRect->left;
    while(DstX < DestRect->right)
    {
      SrcPixel32.ul = DIB_GetSource(Source, SrcX, SrcY, &exloSrcRGB.xlo);
      SrcPixel32.col.red = (SrcPixel32.col.red * BlendFunc.SourceConstantAlpha) / 255;
      SrcPixel32.col.green = (SrcPixel32.col.green * BlendFunc.SourceConstantAlpha) / 255;
      SrcPixel32.col.blue = (SrcPixel32.col.blue * BlendFunc.SourceConstantAlpha) / 255;

      Alpha = ((BlendFunc.AlphaFormat & AC_SRC_ALPHA) != 0) ?
           (SrcPixel32.col.alpha * BlendFunc.SourceConstantAlpha) / 255 :
           BlendFunc.SourceConstantAlpha ;

      DstPixel32.ul = DIB_GetSource(Dest, DstX, DstY, &exloDstRGB.xlo);
      DstPixel32.col.red = Clamp8((DstPixel32.col.red * (255 - Alpha)) / 255 + SrcPixel32.col.red) ;
      DstPixel32.col.green = Clamp8((DstPixel32.col.green * (255 - Alpha)) / 255 + SrcPixel32.col.green) ;
      DstPixel32.col.blue = Clamp8((DstPixel32.col.blue * (255 - Alpha)) / 255 + SrcPixel32.col.blue) ;
      DstPixel32.ul = XLATEOBJ_iXlate(&exloRGBSrc.xlo, DstPixel32.ul);
      pfnDibPutPixel(Dest, DstX, DstY, XLATEOBJ_iXlate(ColorTranslation, DstPixel32.ul));

      DstX++;
      SrcX = SourceRect->left + ((DstX-DestRect->left)*(SourceRect->right - SourceRect->left))
                                            /(DestRect->right-DestRect->left);
    }
    DstY++;
    SrcY = SourceRect->top + ((DstY-DestRect->top)*(SourceRect->bottom - SourceRect->top))
                                            /(DestRect->bottom-DestRect->top);
  }

  EXLATEOBJ_vCleanup(&exloDstRGB);
  EXLATEOBJ_vCleanup(&exloRGBSrc);
  EXLATEOBJ_vCleanup(&exloSrcRGB);

  return TRUE;
}

#if defined(_M_SH)
/*
 * The common case on the SH-4 port: a 32 bpp source with or without a
 * per-pixel alpha (icons, image lists) onto a 565 or 0888 surface, not
 * stretched. The same arithmetic as DIB_16BPP_AlphaBlend and
 * DIB_32BPP_AlphaBlend (truncating divisions by 255), done on whole rows
 * and without a division: the SH-4 has none, every / 255 was a library
 * call, eight or more for each pixel. The 565 blend is done in 8 bits.
 * FALSE when it does not apply.
 */

/* x / 255, truncated, for x <= 255 * 255 */
#define DIB_SH_DIV255(x) (((x) + 1 + ((x) >> 8)) >> 8)

/* Pixels of a 565 row handled a pass, through a buffer on the stack */
#define DIB_SH_CHUNK 64

/* A palette of bit fields (BGR, 565, BITFIELDS) with these masks */
#define DIB_SH_PALETTE_IS(Palette, Red, Green, Blue) \
    ((Palette) && !((Palette)->flFlags & PAL_INDEXED) && \
     (Palette)->RedMask == (Red) && (Palette)->GreenMask == (Green) && \
     (Palette)->BlueMask == (Blue))

/* The cache lines of Bytes bytes at Address come in meanwhile */
static __inline VOID
DibSh4Prefetch(const BYTE *Address, ULONG Bytes)
{
    ULONG_PTR Line = (ULONG_PTR)Address & ~31UL;
    ULONG_PTR End = (ULONG_PTR)Address + Bytes;

    for (; Line < End; Line += 32)
        __asm__ __volatile__("pref @%0" : : "r"(Line));
}

BOOLEAN
DIB_SH_FastAlphaBlend(SURFOBJ* Dest, SURFOBJ* Source, RECTL* DestRect,
                      RECTL* SourceRect, XLATEOBJ* ColorTranslation,
                      BLENDFUNCTION BlendFunc)
{
    LONG Width = DestRect->right - DestRect->left;
    LONG Height = DestRect->bottom - DestRect->top;
    LONG DestLeft = DestRect->left;
    LONG DestDelta = Dest->lDelta;
    LONG SourceDelta = Source->lDelta;
    ULONG Sca = BlendFunc.SourceConstantAlpha;
    BOOLEAN PerPixel = (BlendFunc.AlphaFormat & AC_SRC_ALPHA) != 0;
    BOOLEAN Dest565;
    PEXLATEOBJ pexlo;
    const ULONG *SrcLine;
    PBYTE DstLine;
    LONG x, y;

    if (BlendFunc.BlendOp != AC_SRC_OVER || BlendFunc.BlendFlags != 0 ||
        (BlendFunc.AlphaFormat & ~AC_SRC_ALPHA) != 0 || !ColorTranslation ||
        Source->iBitmapFormat != BMF_32BPP || Width <= 0 || Height <= 0 ||
        Width != SourceRect->right - SourceRect->left ||
        Height != SourceRect->bottom - SourceRect->top)
    {
        return FALSE;
    }

    /* Blue in the low byte of the source, and a destination of the same
       order (0888) or 565 */
    pexlo = CONTAINING_RECORD(ColorTranslation, EXLATEOBJ, xlo);
    if (!DIB_SH_PALETTE_IS(pexlo->ppalSrc, 0xFF0000, 0x00FF00, 0x0000FF))
        return FALSE;
    if (Dest->iBitmapFormat == BMF_16BPP &&
        DIB_SH_PALETTE_IS(pexlo->ppalDst, 0xF800, 0x07E0, 0x001F))
        Dest565 = TRUE;
    else if (Dest->iBitmapFormat == BMF_32BPP &&
             DIB_SH_PALETTE_IS(pexlo->ppalDst, 0xFF0000, 0x00FF00, 0x0000FF))
        Dest565 = FALSE;
    else
        return FALSE;

    SrcLine = (const ULONG *)((PBYTE)Source->pvScan0 + SourceRect->top * SourceDelta) +
              SourceRect->left;
    DstLine = (PBYTE)Dest->pvScan0 + DestRect->top * DestDelta +
              DestLeft * (Dest565 ? 2 : 4);
    DibSh4Prefetch(DstLine, Width * (Dest565 ? 2 : 4));

    for (y = 0; y < Height; y++,
         SrcLine = (const ULONG *)((const BYTE *)SrcLine + SourceDelta),
         DstLine += DestDelta)
    {
        /* The next destination row (the screen: slow to read) comes into
           the cache while this one is blended */
        if (y + 1 < Height)
            DibSh4Prefetch(DstLine + DestDelta, Width * (Dest565 ? 2 : 4));

        if (Dest565)
        {
            ULONG Buffer[DIB_SH_CHUNK / 2 + 1];
            LONG First, Count;

            for (First = 0; First < Width; First += Count)
            {
                PUSHORT Pixels = (PUSHORT)DstLine + First;
                PULONG Words = (PULONG)((ULONG_PTR)Pixels & ~3UL);
                ULONG Lead = ((ULONG_PTR)Pixels & 2) ? 1 : 0;
                ULONG WordCount, i;
                PUSHORT Out;
                BOOLEAN Changed = FALSE;

                Count = Width - First;
                if (Count > DIB_SH_CHUNK)
                    Count = DIB_SH_CHUNK;
                WordCount = (Lead + Count + 1) / 2;
                for (i = 0; i < WordCount; i++)
                    Buffer[i] = Words[i];
                Out = (PUSHORT)Buffer + Lead;

                for (x = 0; x < Count; x++)
                {
                    ULONG s = SrcLine[First + x];
                    ULONG r = (s >> 16) & 0xFF, g = (s >> 8) & 0xFF, b = s & 0xFF;
                    ULONG a, ia;

                    if (Sca != 255)
                    {
                        r = DIB_SH_DIV255(r * Sca);
                        g = DIB_SH_DIV255(g * Sca);
                        b = DIB_SH_DIV255(b * Sca);
                        a = PerPixel ? DIB_SH_DIV255((s >> 24) * Sca) : Sca;
                    }
                    else
                    {
                        a = PerPixel ? (s >> 24) : 255;
                    }

                    /* Nothing to add: the pixel stays */
                    if (a == 0 && !(r | g | b))
                        continue;
                    ia = 255 - a;
                    if (ia)
                    {
                        ULONG d = Out[x];
                        ULONG dr = (d >> 11) & 0x1F, dg = (d >> 5) & 0x3F, db = d & 0x1F;

                        dr = (dr << 3) | (dr >> 2);
                        dg = (dg << 2) | (dg >> 4);
                        db = (db << 3) | (db >> 2);
                        r += DIB_SH_DIV255(dr * ia);
                        g += DIB_SH_DIV255(dg * ia);
                        b += DIB_SH_DIV255(db * ia);
                        if (r > 255) r = 255;
                        if (g > 255) g = 255;
                        if (b > 255) b = 255;
                    }
                    Out[x] = (USHORT)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
                    Changed = TRUE;
                }

                /* Whole words back, the pixels around the piece as they were */
                if (Changed)
                {
                    for (i = 0; i < WordCount; i++)
                        Words[i] = Buffer[i];
                }
            }
        }
        else
        {
            PULONG Pixels = (PULONG)DstLine;

            for (x = 0; x < Width; x++)
            {
                ULONG s = SrcLine[x];
                ULONG r = (s >> 16) & 0xFF, g = (s >> 8) & 0xFF, b = s & 0xFF;
                ULONG a, ia, da;

                if (Sca != 255)
                {
                    r = DIB_SH_DIV255(r * Sca);
                    g = DIB_SH_DIV255(g * Sca);
                    b = DIB_SH_DIV255(b * Sca);
                    a = PerPixel ? DIB_SH_DIV255((s >> 24) * Sca) : Sca;
                }
                else
                {
                    a = PerPixel ? (s >> 24) : 255;
                }

                /* Nothing to add: the pixel stays */
                if (a == 0 && !(r | g | b))
                    continue;
                ia = 255 - a;
                da = s >> 24;
                if (ia)
                {
                    ULONG d = Pixels[x];

                    r += DIB_SH_DIV255(((d >> 16) & 0xFF) * ia);
                    g += DIB_SH_DIV255(((d >> 8) & 0xFF) * ia);
                    b += DIB_SH_DIV255((d & 0xFF) * ia);
                    da += DIB_SH_DIV255((d >> 24) * ia);
                    if (r > 255) r = 255;
                    if (g > 255) g = 255;
                    if (b > 255) b = 255;
                    if (da > 255) da = 255;
                }
                Pixels[x] = (da << 24) | (r << 16) | (g << 8) | b;
            }
        }
    }
    return TRUE;
}
#endif
