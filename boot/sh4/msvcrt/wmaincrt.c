/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Entry point of the Unicode console programs (wmain)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * What msvcrtex's wmainCRTStartup does with __wgetmainargs, reduced to the
 * arguments: split the command line the way the Microsoft C runtime does,
 * call wmain, exit the process with what it returns. The environment
 * argument is NULL (the programs built so far read it through kernel32).
 */

#include <windows.h>

int __cdecl wmain(int argc, wchar_t **argv, wchar_t **envp);
void __cdecl wmainCRTStartup(void);

/*
 * The Microsoft rules: arguments are separated by blanks outside quotes;
 * 2n backslashes before a quote give n backslashes and the quote opens or
 * closes a quoted part, 2n+1 give n backslashes and a literal quote; other
 * backslashes are literal; "" inside a quoted part is a literal quote.
 * Fills Argv and the characters at Buffer when they are given; returns the
 * argument count, *Chars the characters used (with the terminators).
 */
static int CrtSplitCommandLine(const WCHAR *Line, WCHAR **Argv, WCHAR *Buffer, SIZE_T *Chars)
{
    int Count = 0;
    SIZE_T Used = 0;

    for (;;)
    {
        BOOL Quoted = FALSE;

        while (*Line == L' ' || *Line == L'\t')
            Line++;
        if (!*Line)
            break;

        if (Argv)
            Argv[Count] = &Buffer[Used];
        Count++;

        while (*Line && (Quoted || (*Line != L' ' && *Line != L'\t')))
        {
            if (*Line == L'\\')
            {
                SIZE_T Slashes = 0;

                while (*Line == L'\\')
                {
                    Slashes++;
                    Line++;
                }
                if (*Line == L'"')
                {
                    SIZE_T Index;

                    for (Index = 0; Index < Slashes / 2; Index++)
                    {
                        if (Buffer)
                            Buffer[Used] = L'\\';
                        Used++;
                    }
                    if (Slashes & 1)
                    {
                        if (Buffer)
                            Buffer[Used] = L'"';
                        Used++;
                        Line++;
                    }
                }
                else
                {
                    while (Slashes--)
                    {
                        if (Buffer)
                            Buffer[Used] = L'\\';
                        Used++;
                    }
                }
            }
            else if (*Line == L'"')
            {
                Line++;
                if (Quoted && *Line == L'"')
                {
                    if (Buffer)
                        Buffer[Used] = L'"';
                    Used++;
                    Line++;
                }
                else
                {
                    Quoted = !Quoted;
                }
            }
            else
            {
                if (Buffer)
                    Buffer[Used] = *Line;
                Used++;
                Line++;
            }
        }

        if (Buffer)
            Buffer[Used] = L'\0';
        Used++;
    }

    if (Argv)
        Argv[Count] = NULL;
    *Chars = Used;
    return Count;
}

void __cdecl wmainCRTStartup(void)
{
    const WCHAR *Line = GetCommandLineW();
    SIZE_T Chars;
    int Argc;
    WCHAR **Argv;
    int Result;

    Argc = CrtSplitCommandLine(Line, NULL, NULL, &Chars);
    Argv = HeapAlloc(GetProcessHeap(), 0,
                     (Argc + 1) * sizeof(WCHAR *) + Chars * sizeof(WCHAR));
    if (!Argv)
        ExitProcess(ERROR_NOT_ENOUGH_MEMORY);
    CrtSplitCommandLine(Line, Argv, (WCHAR *)&Argv[Argc + 1], &Chars);

    Result = wmain(Argc, Argv, NULL);
    ExitProcess((UINT)Result);
}
