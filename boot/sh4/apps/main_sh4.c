/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The Hardware tab of main.cpl (Mouse, Keyboard) without devmgr
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * devmgr.dll (Device Manager) comes with the Plug and Play manager
 * (ROADMAP-SH4.md stage 4). main.cpl imports DeviceCreateHardwarePageEx
 * from it for the device list of its Hardware tabs; until devmgr is built
 * the list is not created and the tab stays empty, so the rest of the
 * applet works.
 */

#include <windows.h>

typedef enum
{
    HWPD_STANDARDLIST = 0,
    HWPD_LARGELIST,
    HWPD_MAX = HWPD_LARGELIST
} HWPAGE_DISPLAYMODE;

HWND WINAPI
DeviceCreateHardwarePageEx(HWND hWndParent,
                           LPGUID lpGuids,
                           UINT uNumberOfGuids,
                           HWPAGE_DISPLAYMODE DisplayMode)
{
    UNREFERENCED_PARAMETER(hWndParent);
    UNREFERENCED_PARAMETER(lpGuids);
    UNREFERENCED_PARAMETER(uNumberOfGuids);
    UNREFERENCED_PARAMETER(DisplayMode);
    return NULL;
}
