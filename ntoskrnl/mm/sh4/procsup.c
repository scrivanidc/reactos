/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Address space creation for SH-4
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Same as mm/i386/procsup.c, except that the new page directory and
 * hyperspace page table are written through uncached P2 instead of a
 * temporary system PTE: page tables are always accessed uncached (see
 * mm/ARM3/sh4/init.c). Their lines in the operand cache, left by zeroing,
 * are written back and dropped first so they cannot overwrite the entries.
 */

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

#define MODULE_INVOLVED_IN_ARM3
#include <mm/ARM3/miarm.h>

/* An uncached view of a page that is about to hold page table entries */
static
PMMPTE
MiSh4MapPageTableUncached(
    _In_ PFN_NUMBER PageFrameIndex)
{
    ULONG_PTR Physical = PageFrameIndex << PAGE_SHIFT;

    KiSh4FlushDcacheRange((PVOID)SH4_P1(Physical), PAGE_SIZE, TRUE, TRUE);
    return (PMMPTE)SH4_P2(Physical);
}

BOOLEAN
MiArchCreateProcessAddressSpace(
    _In_ PEPROCESS Process,
    _In_ PULONG_PTR DirectoryTableBase)
{
    PFN_NUMBER PdeIndex = DirectoryTableBase[0] >> PAGE_SHIFT;
    PFN_NUMBER HyperIndex = DirectoryTableBase[1] >> PAGE_SHIFT;
    PMMPTE PageDirectory, HyperTable;
    MMPTE TempPte;
    ULONG PdeOffset;
    KIRQL OldIrql;

    PageDirectory = MiSh4MapPageTableUncached(PdeIndex);
    HyperTable = MiSh4MapPageTableUncached(HyperIndex);

    /* Map the working set list in hyperspace, uncached if its page does
       not have the cache color of its address */
    TempPte = ValidKernelPteLocal;
    TempPte.u.Hard.PageFrameNumber = Process->WorkingSetPage;
    if ((Process->WorkingSetPage & (MI_SH4_CACHE_COLORS - 1)) !=
        MI_SH4_CACHE_COLOR(MmWorkingSetList))
    {
        KiSh4FlushDcacheRange((PVOID)SH4_P1(Process->WorkingSetPage << PAGE_SHIFT),
                              PAGE_SIZE,
                              TRUE,
                              TRUE);
        TempPte.u.Hard.Cached = 0;
    }
    HyperTable[MiAddressToPteOffset(MmWorkingSetList)] = TempPte;

    /* Copy all the kernel mappings */
    PdeOffset = MiGetPdeOffset(MmSystemRangeStart);
    RtlCopyMemory(&PageDirectory[PdeOffset],
                  MiAddressToPde(MmSystemRangeStart),
                  PAGE_SIZE - PdeOffset * sizeof(MMPTE));

    /* Now write the PDE for hyperspace itself (page tables are uncached) */
    TempPte = ValidKernelPdeLocal;
    TempPte.u.Hard.PageFrameNumber = HyperIndex;
    PdeOffset = MiGetPdeOffset(HYPER_SPACE);
    PageDirectory[PdeOffset] = TempPte;

    /* Sanity check */
    PdeOffset++;
    ASSERT(MiGetPdeOffset(MmHyperSpaceEnd) >= PdeOffset);

    /* Make the page directory a page table of itself (self map) */
    PdeOffset = MiGetPdeOffset(PTE_BASE);
    TempPte.u.Hard.PageFrameNumber = PdeIndex;
    PageDirectory[PdeOffset] = TempPte;

    /* Insert us into the Mm process list */
    OldIrql = MiAcquireExpansionLock();
    InsertTailList(&MmProcessList, &Process->MmProcessLinks);
    MiReleaseExpansionLock(OldIrql);

    return TRUE;
}

/* EOF */
