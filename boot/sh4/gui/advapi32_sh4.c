/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Entry point of the reduced advapi32.dll of the SH-4 port
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The SH-4 port's advapi32.dll holds only the registry API (reg/reg.c,
 * reg/hkcr.c), what user32 and gdi32 need: the full DLL brings RPC, the
 * service control manager and cryptography, too large for 16 MB for now.
 * Its exports are the Reg* entries of advapi32.spec (boot/sh4/gui).
 */

#include <windef.h>
#include <winbase.h>

BOOL WINAPI RegInitialize(VOID);
BOOL WINAPI RegCleanup(VOID);

BOOL
WINAPI
DllMain(
    _In_ HINSTANCE Instance,
    _In_ DWORD Reason,
    _In_ LPVOID Reserved)
{
    switch (Reason)
    {
        case DLL_PROCESS_ATTACH:
            DisableThreadLibraryCalls(Instance);
            return RegInitialize();

        case DLL_PROCESS_DETACH:
            RegCleanup();
            break;
    }
    return TRUE;
}
