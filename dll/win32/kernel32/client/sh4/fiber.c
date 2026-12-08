/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Fiber context switch for SH-4 (not implemented yet)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * As on amd64 and ARM, fibers can be created but not switched to yet.
 */

#include <k32.h>

#define NDEBUG
#include <debug.h>

DECLSPEC_NORETURN
VOID
WINAPI
BaseFiberStartup(VOID)
{
    /* Only reached through SwitchToFiber */
    UNIMPLEMENTED;
    ExitThread(0);
}

VOID
WINAPI
SwitchToFiber(
    _In_ LPVOID lpFiber)
{
    UNIMPLEMENTED;
}

/* EOF */
