/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Console test program (the console server, consrv)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * A console-subsystem program without a C runtime: dcwin32 starts it with
 * a new console. It writes in a few colors, reports the screen buffer, then
 * reads lines typed on the keyboard (line input with echo, done by
 * consrv) and answers each one. Every step is also reported on the serial
 * port with OutputDebugString.
 */

#include <stdarg.h>

#define WIN32_NO_STATUS
#include <windows.h>

/* From ntdll.dll */
int __cdecl _vsnprintf(char *Buffer, size_t Count, const char *Format, va_list Arguments);
int __cdecl _vsnwprintf(wchar_t *Buffer, size_t Count, const wchar_t *Format, va_list Arguments);

static HANDLE DcOutput;

/* Report on the serial port */
static
VOID
DcLog(
    _In_ PCSTR Format,
    ...)
{
    CHAR Buffer[256];
    va_list Arguments;
    int Length;

    va_start(Arguments, Format);
    Length = _vsnprintf(Buffer, sizeof(Buffer) - 1, Format, Arguments);
    va_end(Arguments);
    if (Length < 0)
        Length = sizeof(Buffer) - 1;
    Buffer[Length] = ANSI_NULL;
    OutputDebugStringA(Buffer);
}

/* Write to the console */
static
VOID
DcWrite(
    _In_ PCWSTR Format,
    ...)
{
    WCHAR Buffer[256];
    va_list Arguments;
    int Length;
    DWORD Written;

    va_start(Arguments, Format);
    Length = _vsnwprintf(Buffer, RTL_NUMBER_OF(Buffer) - 1, Format, Arguments);
    va_end(Arguments);
    if (Length < 0)
        Length = RTL_NUMBER_OF(Buffer) - 1;
    Buffer[Length] = UNICODE_NULL;
    if (!WriteConsoleW(DcOutput, Buffer, Length, &Written, NULL))
        DcLog("dccon: WriteConsole failed, error %lu\r\n", GetLastError());
}

VOID
WINAPI
DcConStartup(VOID)
{
    static const struct
    {
        WORD Attributes;
        PCWSTR Name;
    } Colors[] =
    {
        { FOREGROUND_RED | FOREGROUND_INTENSITY, L"red" },
        { FOREGROUND_GREEN | FOREGROUND_INTENSITY, L"green" },
        { FOREGROUND_BLUE | FOREGROUND_GREEN | FOREGROUND_INTENSITY, L"cyan" },
        { FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_INTENSITY, L"yellow" },
        { BACKGROUND_BLUE | FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE |
          FOREGROUND_INTENSITY, L"white on blue" },
    };
    CONSOLE_SCREEN_BUFFER_INFO Info;
    HANDLE Input;
    WCHAR Line[128];
    DWORD Read, Mode;
    ULONG i, Count = 0;

    DcLog("dccon: console program started, process %lu\r\n", GetCurrentProcessId());

    DcOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    Input = GetStdHandle(STD_INPUT_HANDLE);
    DcLog("dccon: input %p output %p\r\n", Input, DcOutput);

    SetConsoleTitleW(L"ReactOS console on the Dreamcast");
    DcWrite(L"ReactOS console on the Sega Dreamcast\r\n\r\n");

    if (GetConsoleScreenBufferInfo(DcOutput, &Info))
    {
        DcWrite(L"Screen buffer %d x %d, window %d x %d, attributes %02X\r\n",
                Info.dwSize.X, Info.dwSize.Y,
                Info.srWindow.Right - Info.srWindow.Left + 1,
                Info.srWindow.Bottom - Info.srWindow.Top + 1,
                Info.wAttributes);
        DcLog("dccon: buffer %dx%d window %dx%d\r\n", Info.dwSize.X, Info.dwSize.Y,
              Info.srWindow.Right - Info.srWindow.Left + 1,
              Info.srWindow.Bottom - Info.srWindow.Top + 1);
    }
    else
    {
        DcLog("dccon: GetConsoleScreenBufferInfo failed, error %lu\r\n", GetLastError());
        Info.wAttributes = FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE;
    }

    DcWrite(L"Colors:");
    for (i = 0; i < RTL_NUMBER_OF(Colors); i++)
    {
        DcWrite(L" ");
        SetConsoleTextAttribute(DcOutput, Colors[i].Attributes);
        DcWrite(L"%s", Colors[i].Name);
        SetConsoleTextAttribute(DcOutput, Info.wAttributes);
    }
    DcWrite(L"\r\n\r\n");

    if (GetConsoleMode(Input, &Mode))
        DcLog("dccon: input mode %lx\r\n", Mode);
    else
        DcLog("dccon: GetConsoleMode failed, error %lu\r\n", GetLastError());

    DcWrite(L"Type a line and press Enter (\"exit\" closes the console).\r\n");
    for (;;)
    {
        DcWrite(L"dc> ");
        if (!ReadConsoleW(Input, Line, RTL_NUMBER_OF(Line) - 1, &Read, NULL))
        {
            DcLog("dccon: ReadConsole failed, error %lu\r\n", GetLastError());
            Sleep(10000);
            continue;
        }

        /* Drop the CR LF */
        while (Read && ((Line[Read - 1] == L'\n') || (Line[Read - 1] == L'\r')))
            Read--;
        Line[Read] = UNICODE_NULL;
        Count++;
        DcLog("dccon: line %lu: %S\r\n", Count, Line);

        if (!lstrcmpiW(Line, L"exit"))
            break;
        DcWrite(L"Line %lu, %lu characters: %s\r\n", Count, Read, Line);
    }

    DcLog("dccon: exit\r\n");
    ExitProcess(0);
}

/* EOF */
