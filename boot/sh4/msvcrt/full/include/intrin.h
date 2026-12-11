/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The MSVC intrinsics of the SDK for the Wine-based msvcrt
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * dll/win32/msvcrt/include/intrin.h (Wine) only knows x86 and ARM, and it
 * hides the SDK header that has the SH-4 ones (interlocked operations,
 * barriers, GBR) which winnt.h uses. SH4_SDK_INTRIN_H is its full path.
 */

#include SH4_SDK_INTRIN_H
