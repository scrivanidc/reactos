/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     What 7-Zip needs of the Windows SDK and ReactOS's lacks
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

/*
 * Included in every C++ file of 7-Zip after Bundles/Fm/StdAfx.h
 * (boot/sh4/7zip/CMakeLists.txt). mpr.dll exports WNetGetResourceParent,
 * which ReactOS's winnetwk.h does not declare.
 */

#ifndef SH4_7ZSDK_H
#define SH4_7ZSDK_H

#include <winnetwk.h>

extern "C" {
DWORD WINAPI WNetGetResourceParentA(LPNETRESOURCEA Resource, LPVOID Buffer, LPDWORD Size);
DWORD WINAPI WNetGetResourceParentW(LPNETRESOURCEW Resource, LPVOID Buffer, LPDWORD Size);
}
#ifdef UNICODE
#define WNetGetResourceParent WNetGetResourceParentW
#else
#define WNetGetResourceParent WNetGetResourceParentA
#endif

#endif
