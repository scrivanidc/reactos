/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Declarations PuTTY expects from the Windows SDK, missing in
 *              the ReactOS one (force-included before PuTTY's sources)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The ReactOS branch of wincrypt.h has no CryptProtectMemory: PuTTY loads
 * it from crypt32 at run time (windows/utils/cryptoapi.c) and checks the
 * type of its pointer against the declaration. Plain C types, since this
 * comes before windows.h (BOOL is int, DWORD unsigned long, WINAPI empty
 * on the SH-4).
 */

#pragma once

int CryptProtectMemory(void *pData, unsigned long cbData, unsigned long dwFlags);
int CryptUnprotectMemory(void *pData, unsigned long cbData, unsigned long dwFlags);
