/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The docking routines of setupapi.dll used by explorer
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

/*
 * explorer delay-loads setupapi for the "Eject PC" item of the Start
 * menu, which it shows when a docking station is present. The Dreamcast
 * has none; the rest of setupapi (device installation, INF files, the
 * Plug and Play manager client) is not built.
 */

#include <windef.h>
#include <winbase.h>
#include <winreg.h>
#include <cfgmgr32.h>

CONFIGRET
WINAPI
CM_Is_Dock_Station_Present(
    _Out_ PBOOL pbPresent)
{
    if (!pbPresent)
        return CR_INVALID_POINTER;
    *pbPresent = FALSE;
    return CR_SUCCESS;
}

CONFIGRET
WINAPI
CM_Request_Eject_PC(VOID)
{
    return CR_FAILURE;
}

BOOL
WINAPI
DllMain(
    _In_ HINSTANCE Instance,
    _In_ DWORD Reason,
    _In_ LPVOID Reserved)
{
    if (Reason == DLL_PROCESS_ATTACH)
        DisableThreadLibraryCalls(Instance);
    return TRUE;
}
