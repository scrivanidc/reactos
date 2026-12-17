/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     DllMain of iernonce.dll
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * iernonce has no DllMain (the MinGW runtime upstream links gives a
 * default one); the C++ DLL startup of the port (boot/sh4/cpprt) calls it.
 */

#include <windef.h>
#include <winbase.h>

BOOL
WINAPI
DllMain(
    HINSTANCE Instance,
    DWORD Reason,
    LPVOID Reserved)
{
    UNREFERENCED_PARAMETER(Reserved);

    if (Reason == DLL_PROCESS_ATTACH)
        DisableThreadLibraryCalls(Instance);
    return TRUE;
}
