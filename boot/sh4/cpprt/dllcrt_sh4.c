/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Entry point of a C++ DLL
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

/*
 * _DllMainCRTStartup runs the global constructors (crtinit_sh4.c) before
 * DllMain and the destructors after it.
 */

#include <windef.h>
#include <winbase.h>

VOID Sh4CrtInitialize(VOID);
VOID Sh4CrtTerminate(VOID);

BOOL WINAPI DllMain(HINSTANCE Instance, DWORD Reason, LPVOID Reserved);

BOOL
WINAPI
_DllMainCRTStartup(
    HINSTANCE Instance,
    DWORD Reason,
    LPVOID Reserved)
{
    BOOL Result;

    if (Reason == DLL_PROCESS_ATTACH)
    {
        Sh4CrtInitialize();
        Result = DllMain(Instance, Reason, Reserved);
        if (!Result)
            Sh4CrtTerminate();
        return Result;
    }

    Result = DllMain(Instance, Reason, Reserved);
    if (Reason == DLL_PROCESS_DETACH)
        Sh4CrtTerminate();
    return Result;
}
