/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Cache and TLB maintenance
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

#include <ntoskrnl.h>

/* cachea.S: leaf routines executed through their uncached P2 alias */
VOID KiSh4EnableMmuUncached(ULONG PageDirectory);
VOID KiSh4FlushTlbUncached(VOID);
VOID KiSh4FlushTlbEntryUncached(ULONG VpnAndAsid);
VOID KiSh4InvalidateIcacheUncached(VOID);
VOID KiSh4FlushDcacheUncached(VOID);

typedef VOID (*PKI_SH4_UNCACHED_ROUTINE)(ULONG Argument);

/* Run a cachea.S routine from P2 with interrupts masked */
static
VOID
KiSh4CallUncached(
    _In_ PVOID Routine,
    _In_ ULONG Argument)
{
    PKI_SH4_UNCACHED_ROUTINE Uncached =
        (PKI_SH4_UNCACHED_ROUTINE)SH4_P2((ULONG_PTR)Routine);
    ULONG Sr = __sh4_read_sr();

    __sh4_write_sr(Sr | SH4_SR_IMASK);
    Uncached(Argument);
    __sh4_write_sr(Sr);
}

VOID
NTAPI
KiSh4EnableMmu(
    _In_ PVOID PageDirectory)
{
    KiSh4CallUncached((PVOID)KiSh4EnableMmuUncached, (ULONG)(ULONG_PTR)PageDirectory);
}

VOID
NTAPI
KiSh4FlushTlb(VOID)
{
    KiSh4CallUncached((PVOID)KiSh4FlushTlbUncached, 0);
}

VOID
NTAPI
KiSh4FlushTlbEntry(
    _In_ PVOID Address)
{
    ULONG Data = ((ULONG_PTR)Address & ~(ULONG)0x3FF) | KeSh4GetAsid();

    KiSh4CallUncached((PVOID)KiSh4FlushTlbEntryUncached, Data);
}

VOID
NTAPI
KiSh4InvalidateIcache(VOID)
{
    KiSh4CallUncached((PVOID)KiSh4InvalidateIcacheUncached, 0);
}

VOID
NTAPI
KiSh4FlushDcache(VOID)
{
    KiSh4CallUncached((PVOID)KiSh4FlushDcacheUncached, 0);
}

VOID
NTAPI
KiSh4FlushDcacheRange(
    _In_ PVOID BaseAddress,
    _In_ SIZE_T Length,
    _In_ BOOLEAN WriteBack,
    _In_ BOOLEAN Invalidate)
{
    ULONG_PTR Line = (ULONG_PTR)BaseAddress & ~(ULONG_PTR)(SH4_CACHE_LINE_SIZE - 1);
    ULONG_PTR End = (ULONG_PTR)BaseAddress + Length;

    /* Past the cache size, walking the whole cache is cheaper. It writes
       back as well: discarding would lose other buffers' dirty lines. */
    if ((WriteBack || Invalidate) && (Length >= 16 * 1024))
    {
        KiSh4FlushDcache();
        return;
    }

    for (; Line < End; Line += SH4_CACHE_LINE_SIZE)
    {
        if (WriteBack && Invalidate)
            __sh4_ocbp((PVOID)Line);
        else if (WriteBack)
            __sh4_ocbwb((PVOID)Line);
        else if (Invalidate)
            __sh4_ocbi((PVOID)Line);
    }
}

/* EOF */
