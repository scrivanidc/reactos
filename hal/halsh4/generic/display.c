/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     HAL display routines
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Since Windows XP the boot display belongs to Inbv (bootvid.dll); the HAL
 * routines only forward to it, as in hal/halarm/generic/display.c.
 */

#include <hal.h>

VOID
NTAPI
HalAcquireDisplayOwnership(
    _In_ PHAL_RESET_DISPLAY_PARAMETERS ResetDisplayParameters)
{
    /* Inbv owns the display */
    UNREFERENCED_PARAMETER(ResetDisplayParameters);
}

VOID
NTAPI
HalDisplayString(
    _In_ PCSTR String)
{
    InbvDisplayString(String);
}

VOID
NTAPI
HalQueryDisplayParameters(
    _Out_ PULONG DispSizeX,
    _Out_ PULONG DispSizeY,
    _Out_ PULONG CursorPosX,
    _Out_ PULONG CursorPosY)
{
    /* Inbv owns the display: report the text grid of the 640x480 screen */
    *DispSizeX = 640 / 8;
    *DispSizeY = 480 / 13;
    *CursorPosX = 0;
    *CursorPosY = 0;
}

VOID
NTAPI
HalSetDisplayParameters(
    _In_ ULONG CursorPosX,
    _In_ ULONG CursorPosY)
{
    /* Inbv owns the display */
    UNREFERENCED_PARAMETER(CursorPosX);
    UNREFERENCED_PARAMETER(CursorPosY);
}

/* EOF */
