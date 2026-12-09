/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     HAL precompiled header
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

#pragma once

#include <ntifs.h>
#include <ndk/ntndk.h>
#include <ndk/halfuncs.h>
#include <ndk/inbvfuncs.h>
#include <arc/arc.h>
#include <sh4/dreamcast.h>

/* Stall loop calibration before the TMU is programmed: about one loop
   iteration per nanosecond at 200 MHz is far too optimistic, so start
   with a conservative value of 50 iterations per microsecond. */
#define HALP_SH4_INITIAL_STALL_FACTOR 50

/* timer.c */
extern volatile KIRQL HalpClockInterruptIrql;

VOID
NTAPI
HalpInitializeClock(VOID);

VOID
NTAPI
HalpSetClockIncrement(VOID);

VOID
NTAPI
HalpInitializePerformanceCounter(VOID);

/* Exported by the kernel */
VOID
FASTCALL
KeUpdateSystemTime(
    _In_ PKTRAP_FRAME TrapFrame,
    _In_ ULONG Increment,
    _In_ KIRQL OldIrql);

/* bus.c */
BOOLEAN
NTAPI
HalpFindBusAddressTranslation(
    _In_ PHYSICAL_ADDRESS BusAddress,
    _Inout_ PULONG AddressSpace,
    _Out_ PPHYSICAL_ADDRESS TranslatedAddress,
    _Inout_ PULONG_PTR Context,
    _In_ BOOLEAN NextBus);
