/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     What the 7-Zip File Manager links from the Windows SDK
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

/*
 * htmlhelp.lib: HtmlHelp loads hhctrl.ocx, which the SH-4 build does not
 * have (nor 7-zip.chm): Help shows nothing, as when the file is missing.
 */

#include <windef.h>

HWND WINAPI HtmlHelpW(HWND Caller, LPCWSTR File, UINT Command, DWORD_PTR Data)
{
    (void)Caller; (void)File; (void)Command; (void)Data;
    return NULL;
}

HWND WINAPI HtmlHelpA(HWND Caller, LPCSTR File, UINT Command, DWORD_PTR Data)
{
    (void)Caller; (void)File; (void)Command; (void)Data;
    return NULL;
}
