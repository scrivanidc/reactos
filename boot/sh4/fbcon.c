/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Text console on the 32 bpp framebuffer, with a minimal printf
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

#include "dcldr.h"

static volatile uint32_t *ConFrame;
static uint32_t ConPitchPixels;
static uint32_t ConColumns;
static uint32_t ConRows;
static uint32_t ConColumn;
static uint32_t ConRow;
static uint32_t ConForeground;
static uint32_t ConBackground;
static int ConQuiet;

void DcConInit(const DC_VIDEO_MODE *Mode, uint32_t Foreground, uint32_t Background)
{
    ConFrame = Mode->FrameBuffer;
    ConPitchPixels = Mode->Pitch / 4;
    ConColumns = Mode->Width / DC_FONT_WIDTH;
    ConRows = Mode->Height / DC_FONT_HEIGHT;
    ConForeground = Foreground;
    ConBackground = Background;
    DcConClear();
}

void DcConSetColors(uint32_t Foreground, uint32_t Background)
{
    ConForeground = Foreground;
    ConBackground = Background;
}

uint32_t DcConColumns(void)
{
    return ConColumns;
}

void DcConSetPosition(uint32_t Column, uint32_t Row)
{
    ConColumn = (Column < ConColumns) ? Column : ConColumns - 1;
    ConRow = (Row < ConRows) ? Row : ConRows - 1;
}

static void DcConFillRows(uint32_t FirstRow, uint32_t RowCount, uint32_t Color)
{
    volatile uint32_t *Pixel = ConFrame + (FirstRow * DC_FONT_HEIGHT * ConPitchPixels);
    uint32_t Count = RowCount * DC_FONT_HEIGHT * ConPitchPixels;

    while (Count--)
        *Pixel++ = Color;
}

void DcConClear(void)
{
    DcConFillRows(0, ConRows, ConBackground);
    ConColumn = 0;
    ConRow = 0;
}

void DcConFillLine(uint32_t Row, uint32_t Color)
{
    if (Row < ConRows)
        DcConFillRows(Row, 1, Color);
}

static void DcConScroll(void)
{
    volatile uint32_t *Destination = ConFrame;
    volatile uint32_t *Source = ConFrame + (DC_FONT_HEIGHT * ConPitchPixels);
    uint32_t Count = (ConRows - 1) * DC_FONT_HEIGHT * ConPitchPixels;

    while (Count--)
        *Destination++ = *Source++;

    DcConFillRows(ConRows - 1, 1, ConBackground);
}

static void DcConDrawGlyph(unsigned char Character, uint32_t Column, uint32_t Row)
{
    const unsigned char *Glyph = &BitmapFont8x16[Character * DC_FONT_HEIGHT];
    volatile uint32_t *Line = ConFrame + (Row * DC_FONT_HEIGHT * ConPitchPixels) + (Column * DC_FONT_WIDTH);
    uint32_t y;

    for (y = 0; y < DC_FONT_HEIGHT; y++, Line += ConPitchPixels)
    {
        unsigned char Bits = Glyph[y];
        uint32_t x;

        for (x = 0; x < DC_FONT_WIDTH; x++)
            Line[x] = (Bits & (0x80 >> x)) ? ConForeground : ConBackground;
    }
}

static void DcConNewLine(void)
{
    ConColumn = 0;
    if (++ConRow >= ConRows)
    {
        DcConScroll();
        ConRow = ConRows - 1;
    }
}

/* The clean boot screen: the console prints nothing (the kernel gets no
   early console then either) */
void DcConSetQuiet(int Quiet)
{
    ConQuiet = Quiet;
}

void DcConPutChar(char Character)
{
    if (ConQuiet)
        return;

    switch (Character)
    {
        case '\n':
            DcConNewLine();
            return;

        case '\r':
            ConColumn = 0;
            return;

        case '\t':
            do
            {
                DcConPutChar(' ');
            } while (ConColumn % 4);
            return;

        default:
            DcConDrawGlyph((unsigned char)Character, ConColumn, ConRow);
            if (++ConColumn >= ConColumns)
                DcConNewLine();
            return;
    }
}

static uint32_t DcLe32(const uint8_t *Bytes)
{
    return Bytes[0] | (Bytes[1] << 8) | (Bytes[2] << 16) | ((uint32_t)Bytes[3] << 24);
}

/*
 * A 4-bit bitmap file (BI_RGB or BI_RLE4, bottom-up, as the kernel's boot
 * logo) with its upper left corner at X, Y.
 */
void DcConDrawBitmap(const uint8_t *File, uint32_t X, uint32_t Y)
{
    const uint8_t *Info = File + 14;
    const uint8_t *Bits = File + DcLe32(File + 10);
    const uint8_t *Palette = Info + DcLe32(Info);
    int32_t Width = (int32_t)DcLe32(Info + 4);
    int32_t Height = (int32_t)DcLe32(Info + 8);
    uint32_t BitCount = Info[14] | (Info[15] << 8);
    uint32_t Compression = DcLe32(Info + 16);
    uint32_t Colors[16];
    int32_t Column = 0, Row;
    unsigned i;

    if (File[0] != 'B' || File[1] != 'M' || BitCount != 4 || Width <= 0 || Height <= 0 ||
        X + Width > ConPitchPixels || Y + Height > ConRows * DC_FONT_HEIGHT)
    {
        return;
    }
    for (i = 0; i < 16; i++)
        Colors[i] = DC_RGB(Palette[i * 4 + 2], Palette[i * 4 + 1], Palette[i * 4]);

#define DC_BMP_PIXEL(Index)                                                       \
    do {                                                                          \
        if (Column < Width && Row >= 0)                                           \
            ConFrame[(Y + Row) * ConPitchPixels + X + Column] = Colors[(Index) & 15]; \
        Column++;                                                                 \
    } while (0)

    Row = Height - 1;
    if (Compression == 0)
    {
        uint32_t Stride = ((Width * 4 + 31) / 32) * 4;

        for (; Row >= 0; Row--, Bits += Stride)
        {
            for (Column = 0; Column < Width;)
            {
                uint8_t Pair = Bits[Column / 2];
                DC_BMP_PIXEL((Column & 1) ? Pair : (Pair >> 4));
            }
        }
        return;
    }
    if (Compression != 2)
        return;

    /* RLE4: runs of two alternating pixels, or escapes */
    while (Row >= 0)
    {
        uint8_t Count = *Bits++;
        uint8_t Value = *Bits++;

        if (Count)
        {
            for (i = 0; i < Count; i++)
                DC_BMP_PIXEL((i & 1) ? Value : (Value >> 4));
        }
        else if (Value == 0)            /* End of line */
        {
            Row--;
            Column = 0;
        }
        else if (Value == 1)            /* End of bitmap */
        {
            break;
        }
        else if (Value == 2)            /* Delta */
        {
            Column += Bits[0];
            Row -= Bits[1];
            Bits += 2;
        }
        else                            /* Absolute: Value pixels, word aligned */
        {
            for (i = 0; i < Value; i++)
                DC_BMP_PIXEL((i & 1) ? Bits[i / 2] : (Bits[i / 2] >> 4));
            Bits += (((Value + 1) / 2) + 1) & ~1u;
        }
    }
#undef DC_BMP_PIXEL
}

void DcConPuts(const char *String)
{
    while (*String)
        DcConPutChar(*String++);
}

/* printf subset: %s %c %d %i %u %x %X %p %%, with optional '0' flag,
   field width and 'l' length modifier (long is 32 bits on SH-4) */
static void DcPrintNumber(uint32_t Value, unsigned Base, int Negative,
                          unsigned Width, int ZeroPad, int Upper)
{
    const char *Digits = Upper ? "0123456789ABCDEF" : "0123456789abcdef";
    char Buffer[12];
    unsigned Length = 0;

    do
    {
        Buffer[Length++] = Digits[Value % Base];
        Value /= Base;
    } while (Value);

    if (Negative)
    {
        if (ZeroPad)
        {
            DcConPutChar('-');
            if (Width)
                Width--;
        }
        else
        {
            Buffer[Length++] = '-';
        }
    }

    while (Width > Length)
    {
        DcConPutChar(ZeroPad ? '0' : ' ');
        Width--;
    }

    while (Length)
        DcConPutChar(Buffer[--Length]);
}

void DcVPrintf(const char *Format, va_list Args)
{
    while (*Format)
    {
        unsigned Width = 0;
        int ZeroPad = 0;
        char Character = *Format++;

        if (Character != '%')
        {
            DcConPutChar(Character);
            continue;
        }

        if (*Format == '0')
        {
            ZeroPad = 1;
            Format++;
        }

        while (*Format >= '0' && *Format <= '9')
            Width = (Width * 10) + (unsigned)(*Format++ - '0');

        if (*Format == 'l')
            Format++;

        Character = *Format++;
        switch (Character)
        {
            case 's':
            {
                const char *String = va_arg(Args, const char *);
                size_t Length;

                if (!String)
                    String = "(null)";
                Length = strlen(String);
                while (Width > Length)
                {
                    DcConPutChar(' ');
                    Width--;
                }
                DcConPuts(String);
                break;
            }

            case 'c':
                DcConPutChar((char)va_arg(Args, int));
                break;

            case 'd':
            case 'i':
            {
                int32_t Value = va_arg(Args, int32_t);
                if (Value < 0)
                    DcPrintNumber((uint32_t)0 - (uint32_t)Value, 10, 1, Width, ZeroPad, 0);
                else
                    DcPrintNumber((uint32_t)Value, 10, 0, Width, ZeroPad, 0);
                break;
            }

            case 'u':
                DcPrintNumber(va_arg(Args, uint32_t), 10, 0, Width, ZeroPad, 0);
                break;

            case 'x':
            case 'X':
                DcPrintNumber(va_arg(Args, uint32_t), 16, 0, Width, ZeroPad, Character == 'X');
                break;

            case 'p':
                DcConPuts("0x");
                DcPrintNumber((uint32_t)(uintptr_t)va_arg(Args, void *), 16, 0, 8, 1, 0);
                break;

            case '%':
                DcConPutChar('%');
                break;

            case '\0':
                return;

            default:
                DcConPutChar('%');
                DcConPutChar(Character);
                break;
        }
    }
}

void DcPrintf(const char *Format, ...)
{
    va_list Args;

    va_start(Args, Format);
    DcVPrintf(Format, Args);
    va_end(Args);
}

/* EOF */
