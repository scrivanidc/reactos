/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Entry point of an ANSI GUI program (WinMain)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

/*
 * The ANSI counterpart of wwinmaincrt_sh4.c: what msvcrtex's
 * WinMainCRTStartup does.
 */

#include <windef.h>
#include <winbase.h>
#include <winuser.h>

VOID Sh4CrtInitialize(VOID);
VOID Sh4CrtTerminate(VOID);

void __cdecl WinMainCRTStartup(void);

void __cdecl WinMainCRTStartup(void)
{
    LPSTR Line = GetCommandLineA();
    STARTUPINFOA StartupInfo;
    INT ShowCommand = SW_SHOWDEFAULT;
    INT Result;

    /* The program name ends at a blank, or at the closing quote */
    if (*Line == '"')
    {
        Line++;
        while (*Line && *Line != '"')
            Line++;
        if (*Line == '"')
            Line++;
    }
    else
    {
        while ((UCHAR)*Line > ' ')
            Line++;
    }
    while (*Line && (UCHAR)*Line <= ' ')
        Line++;

    StartupInfo.cb = sizeof(StartupInfo);
    GetStartupInfoA(&StartupInfo);
    if (StartupInfo.dwFlags & STARTF_USESHOWWINDOW)
        ShowCommand = StartupInfo.wShowWindow;

    Sh4CrtInitialize();
    Result = WinMain(GetModuleHandleA(NULL), NULL, Line, ShowCommand);
    Sh4CrtTerminate();
    ExitProcess((UINT)Result);
}
