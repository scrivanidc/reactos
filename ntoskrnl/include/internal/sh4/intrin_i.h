/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Kernel internal SH-4 processor control helpers
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The basic register accessors (SR, VBR, GBR, FPSCR, cache line operations)
 * are compiler intrinsics in intrin_sh4.h. This header adds the memory
 * mapped control registers and the operations that must run from uncached
 * P2 code, which are implemented in ke/sh4/cache.S.
 */

#pragma once

#include <sh4/dreamcast.h>

#ifdef __cplusplus
extern "C" {
#endif

FORCEINLINE
ULONG
KeSh4ReadControlRegister(
    _In_ ULONG_PTR Address)
{
    return *(volatile ULONG *)Address;
}

FORCEINLINE
VOID
KeSh4WriteControlRegister(
    _In_ ULONG_PTR Address,
    _In_ ULONG Value)
{
    *(volatile ULONG *)Address = Value;
}

/* Enter the sleep state until the next unmasked interrupt */
FORCEINLINE
VOID
KeSh4HaltProcessor(VOID)
{
    __halt();
}

/* Current address space identifier (PTEH.ASID) */
FORCEINLINE
UCHAR
KeSh4GetAsid(VOID)
{
    return (UCHAR)(KeSh4ReadControlRegister(SH4_REG_PTEH) & 0xFF);
}

/* Faulting address of the last TLB or address error exception */
FORCEINLINE
ULONG_PTR
KeSh4GetFaultAddress(VOID)
{
    return KeSh4ReadControlRegister(SH4_REG_TEA);
}

/* Operations implemented in ke/sh4/cache.c and cachea.S (from P2) */

/* Load TTB with the page directory (P1 address) and turn translation on */
VOID
NTAPI
KiSh4EnableMmu(
    _In_ PVOID PageDirectory);

/* Invalidate the whole instruction cache */
VOID
NTAPI
KiSh4InvalidateIcache(VOID);

/* Write back and invalidate the whole operand cache */
VOID
NTAPI
KiSh4FlushDcache(VOID);

/* Write back and/or invalidate the operand cache for a buffer */
VOID
NTAPI
KiSh4FlushDcacheRange(
    _In_ PVOID BaseAddress,
    _In_ SIZE_T Length,
    _In_ BOOLEAN WriteBack,
    _In_ BOOLEAN Invalidate);

/* Invalidate every UTLB and ITLB entry (MMUCR.TI) */
VOID
NTAPI
KiSh4FlushTlb(VOID);

/* Invalidate the UTLB/ITLB entries mapping one page of the current ASID */
VOID
NTAPI
KiSh4FlushTlbEntry(
    _In_ PVOID Address);

#ifdef __cplusplus
} // extern "C"
#endif
