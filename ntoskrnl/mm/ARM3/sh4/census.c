/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     What the physical pages are used for (PFN database census)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Walks the PFN database and prints, in KB, the pages of each list and
 * what the pages in use hold: the private pages of the processes (what
 * ARM3 working set trimming could send to the paging file), page tables,
 * pools, session space, system PTEs (kernel stacks, mappings), pages of
 * the legacy memory manager (sections, cache) and shared ARM3 section
 * pages. The balancer thread prints it every MiSh4CensusInterval ticks of
 * its timer (balance.c), when that is set (from the debugger, or here
 * while working on memory management).
 */

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

#define MODULE_INVOLVED_IN_ARM3
#include "../miarm.h"

/* Balancer timer ticks (2 seconds) between two reports; 0: no reports */
ULONG MiSh4CensusInterval = 15;

typedef enum _MI_SH4_CENSUS_USE
{
    CensusUserPrivate,
    CensusUserLocked,
    CensusPageTables,
    CensusPagedPool,
    CensusNonPagedPool,
    CensusSession,
    CensusSystemPtes,
    CensusSystemCache,
    CensusSystemOther,
    CensusNoPte,
    CensusLegacy,
    CensusShared,
    CensusMaximum
} MI_SH4_CENSUS_USE;

static
BOOLEAN
MiSh4InRange(
    _In_ PVOID Address,
    _In_ PVOID Start,
    _In_ PVOID End)
{
    return (Start != NULL) && (Address >= Start) && (Address <= End);
}

static
MI_SH4_CENSUS_USE
MiSh4ClassifyActivePage(
    _In_ PMMPFN Pfn1)
{
    PMMPTE PointerPte;
    PVOID Address;

    if (MI_IS_ROS_PFN(Pfn1))
        return CensusLegacy;
    if (Pfn1->u3.e1.PrototypePte)
        return CensusShared;

    /* Pages without a PTE in the self map: P1 (images, PFN database) */
    PointerPte = (PMMPTE)((ULONG_PTR)Pfn1->PteAddress & ~(ULONG_PTR)3);
    if (((ULONG_PTR)PointerPte < PTE_BASE) || ((ULONG_PTR)PointerPte > PTE_TOP))
        return CensusNoPte;

    if (((ULONG_PTR)PointerPte >= PDE_BASE) && ((ULONG_PTR)PointerPte <= PDE_TOP))
        return CensusPageTables;

    Address = MiPteToAddress(PointerPte);
    if (Address < MmSystemRangeStart)
    {
        /* Locked pages (I/O, MmProbeAndLockPages) have extra references */
        return (Pfn1->u3.e2.ReferenceCount > 1) ? CensusUserLocked : CensusUserPrivate;
    }
    if (MiSh4InRange(Address, MmPagedPoolStart, MmPagedPoolEnd))
        return CensusPagedPool;
    if (MiSh4InRange(Address, MmNonPagedPoolStart, MmNonPagedPoolEnd))
        return CensusNonPagedPool;
    if (MiSh4InRange(Address, MmSessionBase, MiSessionSpaceEnd))
        return CensusSession;
    if (MiSh4InRange(Address, MiPteToAddress(MmSystemPtesStart[SystemPteSpace]),
                     MiPteToAddress(MmSystemPtesEnd[SystemPteSpace])))
        return CensusSystemPtes;
    if (MiSh4InRange(Address, MmSystemCacheStart, MmSystemCacheEnd))
        return CensusSystemCache;
    return CensusSystemOther;
}

/* Pages of "other system" per 4 MB of system space (one page table) */
static ULONG MiSh4OtherSystemPages[PDE_PER_PAGE];

extern SIZE_T PoolTrackTableSize;

#define MI_SH4_CENSUS_TOP_TAGS 10

/* The pool tags that hold the most bytes of one pool */
static
VOID
MiSh4PrintTopPoolTags(
    _In_ BOOLEAN Paged)
{
    ULONG Top[MI_SH4_CENSUS_TOP_TAGS];
    SIZE_T TopBytes[MI_SH4_CENSUS_TOP_TAGS] = {0};
    SIZE_T Bytes, Total = 0;
    ULONG i, j, Key;
    CHAR Line[MI_SH4_CENSUS_TOP_TAGS * 16 + 1];
    ULONG Length = 0;

    for (i = 0; i < PoolTrackTableSize; i++)
    {
        Bytes = Paged ? PoolTrackTable[i].PagedBytes : PoolTrackTable[i].NonPagedBytes;
        if (!PoolTrackTable[i].Key || !Bytes)
            continue;
        Total += Bytes;

        /* Insert in the sorted top list */
        for (j = MI_SH4_CENSUS_TOP_TAGS; j > 0 && Bytes > TopBytes[j - 1]; j--)
        {
            if (j < MI_SH4_CENSUS_TOP_TAGS)
            {
                Top[j] = Top[j - 1];
                TopBytes[j] = TopBytes[j - 1];
            }
        }
        if (j < MI_SH4_CENSUS_TOP_TAGS)
        {
            Top[j] = i;
            TopBytes[j] = Bytes;
        }
    }

    for (j = 0; j < MI_SH4_CENSUS_TOP_TAGS && TopBytes[j]; j++)
    {
        Key = PoolTrackTable[Top[j]].Key;
        Length += _snprintf(Line + Length, sizeof(Line) - Length, " %c%c%c%c %lu",
                            (CHAR)(Key & 0xFF) >= ' ' ? (CHAR)(Key & 0xFF) : '?',
                            (CHAR)((Key >> 8) & 0xFF) >= ' ' ? (CHAR)((Key >> 8) & 0xFF) : '?',
                            (CHAR)((Key >> 16) & 0xFF) >= ' ' ? (CHAR)((Key >> 16) & 0xFF) : '?',
                            (CHAR)((Key >> 24) & 0x7F) >= ' ' ? (CHAR)((Key >> 24) & 0x7F) : '?',
                            (ULONG)(TopBytes[j] / 1024));
    }
    Line[Length] = ANSI_NULL;
    DPRINT1("Mm census: %s pool %lu KB in tags, top (KB):%s\n",
            Paged ? "paged" : "nonpaged", (ULONG)(Total / 1024), Line);
}

/* The drivers mapped in system space (system PTEs) */
static
VOID
MiSh4PrintSystemImages(VOID)
{
    PLIST_ENTRY Entry;
    PLDR_DATA_TABLE_ENTRY LdrEntry;
    ULONG Total = 0;

    KeEnterCriticalRegion();
    ExAcquireResourceSharedLite(&PsLoadedModuleResource, TRUE);
    for (Entry = PsLoadedModuleList.Flink;
         Entry != &PsLoadedModuleList;
         Entry = Entry->Flink)
    {
        LdrEntry = CONTAINING_RECORD(Entry, LDR_DATA_TABLE_ENTRY, InLoadOrderLinks);
        if ((ULONG_PTR)LdrEntry->DllBase < (ULONG_PTR)MI_SYSTEM_CACHE_WS_START)
            continue;
        Total += LdrEntry->SizeOfImage;
        DPRINT1("Mm census: image %wZ at %p, %lu KB\n",
                &LdrEntry->BaseDllName, LdrEntry->DllBase, LdrEntry->SizeOfImage / 1024);
    }
    ExReleaseResourceLite(&PsLoadedModuleResource);
    KeLeaveCriticalRegion();
    DPRINT1("Mm census: images in system PTEs %lu KB\n", Total / 1024);
}

VOID
NTAPI
MiSh4PrintMemoryCensus(VOID)
{
    ULONG Lists[TransitionPage + 1] = {0};
    ULONG Uses[CensusMaximum] = {0};
    PFN_NUMBER PageFrameIndex;
    PMMPFN Pfn1;
    KIRQL OldIrql;
    MI_SH4_CENSUS_USE Use;
    ULONG i;
    static BOOLEAN ImagesPrinted;

    RtlZeroMemory(MiSh4OtherSystemPages, sizeof(MiSh4OtherSystemPages));

    OldIrql = MiAcquirePfnLock();
    for (PageFrameIndex = MmLowestPhysicalPage;
         PageFrameIndex <= MmHighestPhysicalPage;
         PageFrameIndex++)
    {
        Pfn1 = MiGetPfnEntry(PageFrameIndex);
        if (!Pfn1)
            continue;

        if (Pfn1->u3.e1.PageLocation <= TransitionPage)
            Lists[Pfn1->u3.e1.PageLocation]++;
        if (Pfn1->u3.e1.PageLocation == ActiveAndValid)
        {
            Use = MiSh4ClassifyActivePage(Pfn1);
            Uses[Use]++;
            if (Use == CensusSystemOther)
            {
                /* The PTE address gives the 4 MB region of the page */
                i = MiGetPdeOffset(MiPteToAddress((PMMPTE)((ULONG_PTR)Pfn1->PteAddress &
                                                          ~(ULONG_PTR)3)));
                MiSh4OtherSystemPages[i]++;
            }
        }
    }
    MiReleasePfnLock(OldIrql);

#define KB(Pages) ((ULONG)(Pages) * (PAGE_SIZE / 1024))
    DPRINT1("Mm census: available %lu KB (zeroed %lu, free %lu, standby %lu), modified %lu KB, "
            "commit %lu KB, in use %lu KB, in transition %lu KB\n",
            KB(MmAvailablePages), KB(Lists[ZeroedPageList]), KB(Lists[FreePageList]),
            KB(Lists[StandbyPageList]), KB(Lists[ModifiedPageList]),
            KB(MmTotalCommittedPages), KB(Lists[ActiveAndValid]), KB(Lists[TransitionPage]));
    DPRINT1("Mm census: user private %lu KB (locked %lu), page tables %lu, paged pool %lu, "
            "nonpaged pool %lu, session %lu, system PTEs %lu, system cache %lu, other system %lu\n",
            KB(Uses[CensusUserPrivate]), KB(Uses[CensusUserLocked]), KB(Uses[CensusPageTables]),
            KB(Uses[CensusPagedPool]), KB(Uses[CensusNonPagedPool]), KB(Uses[CensusSession]),
            KB(Uses[CensusSystemPtes]), KB(Uses[CensusSystemCache]), KB(Uses[CensusSystemOther]));
    DPRINT1("Mm census: no PTE (P1) %lu KB, legacy Mm (sections, cache) %lu KB, "
            "shared ARM3 sections %lu KB\n",
            KB(Uses[CensusNoPte]), KB(Uses[CensusLegacy]), KB(Uses[CensusShared]));
    for (i = 0; i < PDE_PER_PAGE; i++)
    {
        if (MiSh4OtherSystemPages[i] >= 16)
        {
            DPRINT1("Mm census: other system at %p: %lu KB\n",
                    (PVOID)(i * PDE_MAPPED_VA), KB(MiSh4OtherSystemPages[i]));
        }
    }
#undef KB

    MiSh4PrintTopPoolTags(TRUE);
    MiSh4PrintTopPoolTags(FALSE);
    if (!ImagesPrinted)
    {
        ImagesPrinted = TRUE;
        MiSh4PrintSystemImages();
    }
}
