/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Private definitions of ke/sh4
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

#pragma once

/* boot.S */
DECLSPEC_NORETURN
VOID
NTAPI
KiSystemStartup(
    _In_ PLOADER_PARAMETER_BLOCK LoaderBlock);

/* kiinit.c */
DECLSPEC_NORETURN
VOID
NTAPI
KiInitializeSystem(
    _In_ PLOADER_PARAMETER_BLOCK LoaderBlock);

/* trap.S */
extern ULONG KiSh4VectorBase[];

/* trapc.c */
VOID
NTAPI
KiSh4ExceptionDispatch(
    _Inout_ PKTRAP_FRAME TrapFrame);

VOID
NTAPI
KiSh4InterruptDispatch(
    _Inout_ PKTRAP_FRAME TrapFrame);

DECLSPEC_NORETURN
VOID
NTAPI
KiSh4FatalTrap(
    _In_ PKTRAP_FRAME TrapFrame,
    _In_z_ PCSTR Reason);

/*
 * bringup.c: services of the partial kernel image (see the file header),
 * replaced by the generic kernel code as it gets linked in.
 */
extern BOOLEAN KiSh4VideoReady;
extern ULONG KiSh4InitialPageWrites;
extern ULONG KiSh4BreakpointCount;

VOID
NTAPI
KiSh4SerialInitialize(VOID);

VOID
NTAPI
KiSh4SerialPutString(
    _In_z_ PCSTR String);

VOID
KiSh4Print(
    _In_ BOOLEAN ToScreen,
    _In_z_ PCSTR Format,
    ...);

VOID
NTAPI
KiSh4StopScreen(VOID);

DECLSPEC_NORETURN
VOID
NTAPI
KiSh4BringupReport(
    _In_ PLOADER_PARAMETER_BLOCK LoaderBlock);

DECLSPEC_NORETURN
VOID
NTAPI
KiSh4Halt(VOID);
