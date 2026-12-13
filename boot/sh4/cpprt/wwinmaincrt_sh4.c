/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Entry point of a Unicode GUI program (wWinMain)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

/*
 * What msvcrtex's wWinMainCRTStartup does: run the global constructors
 * (crtinit_sh4.c), pass wWinMain the command line without the program
 * name and the show command of the STARTUPINFO, run the destructors and
 * exit the process with what wWinMain returns.
 */

#include <windef.h>
#include <winbase.h>
#include <winuser.h>

VOID Sh4CrtInitialize(VOID);
VOID Sh4CrtTerminate(VOID);

void __cdecl wWinMainCRTStartup(void);

void __cdecl wWinMainCRTStartup(void)
{
    LPWSTR Line = GetCommandLineW();
    STARTUPINFOW StartupInfo;
    INT ShowCommand = SW_SHOWDEFAULT;
    INT Result;

    /* The program name ends at a blank, or at the closing quote */
    if (*Line == L'"')
    {
        Line++;
        while (*Line && *Line != L'"')
            Line++;
        if (*Line == L'"')
            Line++;
    }
    else
    {
        while (*Line > L' ')
            Line++;
    }
    while (*Line && *Line <= L' ')
        Line++;

    StartupInfo.cb = sizeof(StartupInfo);
    GetStartupInfoW(&StartupInfo);
    if (StartupInfo.dwFlags & STARTF_USESHOWWINDOW)
        ShowCommand = StartupInfo.wShowWindow;

    Sh4CrtInitialize();
    Result = wWinMain(GetModuleHandleW(NULL), NULL, Line, ShowCommand);
    Sh4CrtTerminate();
    ExitProcess((UINT)Result);
}
