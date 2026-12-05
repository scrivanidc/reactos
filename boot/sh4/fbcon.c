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

void DcConPutChar(char Character)
{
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
