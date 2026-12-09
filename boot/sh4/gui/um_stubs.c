/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Stand-ins for what user32 delay-loads (usp10, libpng) and C
 *              runtime routines neither ntdll nor msvcrt export
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * user32 delay-loads usp10.dll (Uniscribe, edit controls) and libpng.dll
 * (PNG cursors). The SH-4 port has neither yet, and its PE tools have no
 * delay-load support, so these routines take their place:
 * - Uniscribe fails: the edit control then lays text out without it
 *   (EDIT_UpdateUniscribeData_linedef leaves ssa NULL).
 * - libpng is never called: cursoricon.c only uses it after loading
 *   libpng.dll, which is not there.
 */

#include <stddef.h>

#define E_NOTIMPL_HR    ((long)0x80004001L)

/* C runtime ------------------------------------------------------------ */

size_t strnlen(const char *String, size_t MaxCount)
{
    size_t Length = 0;

    while ((Length < MaxCount) && String[Length])
        Length++;
    return Length;
}

size_t wcsnlen(const unsigned short *String, size_t MaxCount)
{
    size_t Length = 0;

    while ((Length < MaxCount) && String[Length])
        Length++;
    return Length;
}

/* usp10 ------------------------------------------------------------------ */

long ScriptStringAnalyse(void *hdc, const void *pString, int cString, int cGlyphs,
                         int iCharset, unsigned long dwFlags, int iReqWidth,
                         void *psControl, void *psState, const int *piDx,
                         void *pTabdef, const unsigned char *pbInClass, void **pssa)
{
    if (pssa)
        *pssa = NULL;
    return E_NOTIMPL_HR;
}

long ScriptStringFree(void **pssa)
{
    if (pssa)
        *pssa = NULL;
    return 0;
}

const void *ScriptString_pSize(void *ssa)
{
    return NULL;
}

const int *ScriptString_pcOutChars(void *ssa)
{
    return NULL;
}

long ScriptStringCPtoX(void *ssa, int icp, int fTrailing, int *pX)
{
    if (pX)
        *pX = 0;
    return E_NOTIMPL_HR;
}

long ScriptStringXtoCP(void *ssa, int iX, int *piCh, int *piTrailing)
{
    if (piCh)
        *piCh = 0;
    if (piTrailing)
        *piTrailing = 0;
    return E_NOTIMPL_HR;
}

long ScriptStringOut(void *ssa, int iX, int iY, unsigned int uOptions,
                     const void *prc, int iMinSel, int iMaxSel, int fDisabled)
{
    return E_NOTIMPL_HR;
}

long ScriptStringGetLogicalWidths(void *ssa, int *piDx)
{
    return E_NOTIMPL_HR;
}

long ScriptBreak(const void *pwcChars, int cChars, const void *psa, void *psla)
{
    return E_NOTIMPL_HR;
}

/* libpng ------------------------------------------------------------------- */

void *png_create_read_struct(const char *ver, void *err, void *errfn, void *warnfn) { return NULL; }
void *png_create_info_struct(void *png) { return NULL; }
void png_destroy_read_struct(void **png, void **info, void **end) { }
void png_set_read_fn(void *png, void *io, void *fn) { }
void png_set_sig_bytes(void *png, int n) { }
int png_sig_cmp(const void *sig, size_t start, size_t n) { return 1; }
void png_read_info(void *png, void *info) { }
void png_read_update_info(void *png, void *info) { }
void png_read_image(void *png, void *rows) { }
void png_read_end(void *png, void *info) { }
void png_set_rows(void *png, void *info, void *rows) { }
void png_set_scale_16(void *png) { }
void png_set_palette_to_rgb(void *png) { }
void png_set_gray_to_rgb(void *png) { }
void *png_get_io_ptr(void *png) { return NULL; }
unsigned char png_get_color_type(void *png, void *info) { return 0; }
unsigned char png_get_channels(void *png, void *info) { return 0; }
size_t png_get_rowbytes(void *png, void *info) { return 0; }
unsigned int png_get_IHDR(void *png, void *info, void *w, void *h, void *bd,
                          void *ct, void *im, void *cm, void *fm) { return 0; }
void *png_malloc(void *png, size_t size) { return NULL; }
void png_free(void *png, void *ptr) { }
void png_error(void *png, const char *msg) { for (;;); }

/* msvcrt: the few routines user32 takes from it ---------------------------
   (the SH-4 port has no msvcrt.dll yet): the process heap, and the ANSI
   code page for the multibyte conversions. user32 only. */

void *__stdcall GetProcessHeap(void);
void *__stdcall HeapAlloc(void *Heap, unsigned long Flags, size_t Size);
void *__stdcall HeapReAlloc(void *Heap, unsigned long Flags, void *Memory, size_t Size);
int __stdcall HeapFree(void *Heap, unsigned long Flags, void *Memory);
int __stdcall MultiByteToWideChar(unsigned int CodePage, unsigned long Flags, const char *Source,
                                  int SourceLength, unsigned short *Destination, int DestinationLength);
int __stdcall WideCharToMultiByte(unsigned int CodePage, unsigned long Flags, const unsigned short *Source,
                                  int SourceLength, char *Destination, int DestinationLength,
                                  const char *Default, int *UsedDefault);

#define UM_HEAP_ZERO_MEMORY 0x00000008
#define UM_CP_ACP           0

void *malloc(size_t Size)
{
    return HeapAlloc(GetProcessHeap(), 0, Size ? Size : 1);
}

void *calloc(size_t Count, size_t Size)
{
    size_t Total = Count * Size;

    if (Size && (Total / Size != Count))
        return NULL;
    return HeapAlloc(GetProcessHeap(), UM_HEAP_ZERO_MEMORY, Total ? Total : 1);
}

void *realloc(void *Memory, size_t Size)
{
    if (!Memory)
        return malloc(Size);
    if (!Size)
    {
        HeapFree(GetProcessHeap(), 0, Memory);
        return NULL;
    }
    return HeapReAlloc(GetProcessHeap(), 0, Memory, Size);
}

void free(void *Memory)
{
    if (Memory)
        HeapFree(GetProcessHeap(), 0, Memory);
}

int mbtowc(unsigned short *WideChar, const char *Multibyte, size_t Count)
{
    unsigned short Char;
    int Length;

    if (!Multibyte)
        return 0;
    if (!Count || !*Multibyte)
    {
        if (WideChar && Count)
            *WideChar = 0;
        return 0;
    }
    Length = (Count >= 2) ? 2 : 1;
    while (Length > 0)
    {
        if (MultiByteToWideChar(UM_CP_ACP, 8 /* MB_ERR_INVALID_CHARS */, Multibyte, Length, &Char, 1) == 1)
        {
            if (WideChar)
                *WideChar = Char;
            return Length;
        }
        Length--;
    }
    return -1;
}

int wctomb(char *Multibyte, unsigned short WideChar)
{
    int Length;

    if (!Multibyte)
        return 0;
    Length = WideCharToMultiByte(UM_CP_ACP, 0, &WideChar, 1, Multibyte, 2, NULL, NULL);
    return Length ? Length : -1;
}
