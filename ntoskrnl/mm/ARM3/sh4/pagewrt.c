/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Paging file for private user pages: modified page writer,
 *              reuse of standby pages
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The working set trimmer (trim.c) puts the private pages that were not
 * used for a while on the modified list. Here:
 *
 *  - the balancer thread writes them to the paging file. The page keeps
 *    the place of its copy in its original PTE (PFN) and goes to the
 *    standby list, where it still counts as available memory;
 *  - MiRemoveAnyPage and MiRemoveZeroPage take a standby page when the
 *    free and zeroed lists are empty: the PTE that still points to it (a
 *    transition PTE, in whatever process) becomes the paging file PTE, and
 *    a fault on it reads the page back (MiResolvePageFileFault);
 *  - the copy is freed when the page is deleted, or written to again.
 *
 * Paging file PTEs: Protection, PageFileLow (the file) and PageFileHigh
 * (the page in the file plus one), Valid, Prototype and Transition clear.
 * Shared (prototype) pages are left alone.
 */

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

#define MODULE_INVOLVED_IN_ARM3
#include "../miarm.h"

/* Pages written in one pass of the balancer */
#define MI_SH4_WRITE_MAX_PAGES      64

/* Write once the modified list holds this many pages (512 KB), or when
   memory gets short */
#define MI_SH4_WRITE_MODIFIED_PAGES 128

/* Standby pages looked at for one page to reuse */
#define MI_SH4_STANDBY_SCAN         64

/* pfnlist.c: the list that the modified pages are linked in */
extern MMPFNLIST MmModifiedPageListByColor[1];

/* Totals since boot */
ULONG MiSh4PagesWritten;
ULONG MiSh4WriteFailures;
ULONG MiSh4StandbyReused;

static
BOOLEAN
MiSh4IsPrivatePage(
    _In_ PMMPFN Pfn1)
{
    return !MI_IS_ROS_PFN(Pfn1) &&
           !Pfn1->u3.e1.PrototypePte &&
           !Pfn1->OriginalPte.u.Soft.Prototype &&
           !Pfn1->OriginalPte.u.Soft.Transition &&
           !MI_IS_PFN_DELETED(Pfn1);
}

/*
 * Frees the copy that a PFN keeps in its original PTE, if any. PFN lock
 * held.
 */
VOID
NTAPI
MiSh4ReleasePageFileCopy(
    _In_ PMMPFN Pfn1)
{
    MMPTE OriginalPte = Pfn1->OriginalPte;

    if (Pfn1->u3.e1.PrototypePte || !MI_SH4_IS_PAGE_FILE_PTE(&OriginalPte))
        return;

    MiSh4FreePageFilePage(OriginalPte.u.Soft.PageFileLow, OriginalPte.u.Soft.PageFileHigh);

    /* Back to a demand-zero PTE with the same protection */
    Pfn1->OriginalPte.u.Long = 0;
    Pfn1->OriginalPte.u.Soft.Protection = OriginalPte.u.Soft.Protection;
}

/*
 * A standby page for MiRemoveAnyPage/MiRemoveZeroPage, preferably of the
 * given color: taken off the list and left as a page from the free list
 * would be. 0 when there is none. PFN lock held.
 */
PFN_NUMBER
NTAPI
MiSh4RemoveStandbyPage(
    _In_ ULONG Color)
{
    PFN_NUMBER PageIndex, Found = 0, PageTableIndex;
    PMMPFN Pfn1, Found1 = NULL;
    PMMPTE OwnerPte;
    MMPTE TempPte, NewPte;
    USHORT OldColor, OldCache;
    ULONG Priority, Scanned;

    MI_ASSERT_PFN_LOCK_HELD();

    /* The oldest pages are at the back of each list */
    for (Priority = 0; (Priority < 8) && !Found; Priority++)
    {
        PageIndex = MmStandbyPageListByPriority[Priority].Blink;
        for (Scanned = 0;
             (PageIndex != LIST_HEAD) && (Scanned < MI_SH4_STANDBY_SCAN);
             Scanned++, PageIndex = Pfn1->u2.Blink)
        {
            Pfn1 = MI_PFN_ELEMENT(PageIndex);
            if (!MiSh4IsPrivatePage(Pfn1) ||
                !MI_SH4_IS_PAGE_FILE_PTE(&Pfn1->OriginalPte) ||
                Pfn1->u3.e2.ReferenceCount ||
                Pfn1->u3.e1.ReadInProgress ||
                Pfn1->u3.e1.WriteInProgress)
            {
                continue;
            }

            if (!Found1)
            {
                Found = PageIndex;
                Found1 = Pfn1;
            }
            if ((PageIndex & MmSecondaryColorMask) == Color)
            {
                Found = PageIndex;
                Found1 = Pfn1;
                break;
            }
        }
    }

    if (!Found)
        return 0;

    PageIndex = Found;
    Pfn1 = Found1;
    PageTableIndex = Pfn1->u4.PteFrame;

    /* The PTE that points to the page, in whatever process: through the
       uncached physical alias of its page table (page tables are mapped
       uncached, see MiSh4PrepareValidPte) */
    OwnerPte = (PMMPTE)SH4_P2((PageTableIndex << PAGE_SHIFT) |
                             ((ULONG_PTR)Pfn1->PteAddress & (PAGE_SIZE - 1)));
    TempPte = *OwnerPte;
    if (TempPte.u.Hard.Valid ||
        !TempPte.u.Soft.Transition ||
        TempPte.u.Soft.Prototype ||
        (TempPte.u.Trans.PageFrameNumber != PageIndex))
    {
        KeBugCheckEx(MEMORY_MANAGEMENT, 0x5E01, PageIndex, TempPte.u.Long,
                     (ULONG_PTR)Pfn1->PteAddress);
    }

    MiUnlinkPageFromList(Pfn1);

    /* From now on a fault on it reads it from the paging file. The PTE
       keeps its own protection (a protection change updates it) */
    NewPte = Pfn1->OriginalPte;
    NewPte.u.Soft.Protection = TempPte.u.Trans.Protection;
    MI_WRITE_INVALID_PTE(OwnerPte, NewPte);

    /* Transition PTEs count in the share count of their page table, paging
       file PTEs do not */
    MiDecrementShareCount(MI_PFN_ELEMENT(PageTableIndex), PageTableIndex);

    /* What MiRemovePageByColor leaves */
    OldColor = Pfn1->u3.e1.PageColor;
    OldCache = Pfn1->u3.e1.CacheAttribute;
    Pfn1->u3.e2.ShortFlags = 0;
    Pfn1->u3.e1.PageColor = OldColor;
    Pfn1->u3.e1.CacheAttribute = OldCache;
    Pfn1->OriginalPte.u.Long = 0;
    ASSERT(Pfn1->u3.e2.ReferenceCount == 0);
    ASSERT(Pfn1->u2.ShareCount == 0);

    MiSh4StandbyReused++;
    return PageIndex;
}

/*
 * The oldest private page of the modified list, taken off the list for a
 * write. PFN lock held.
 */
static
PMMPFN
MiSh4TakeModifiedPage(
    _Out_ PPFN_NUMBER PageFrameIndex)
{
    PFN_NUMBER PageIndex;
    PMMPFN Pfn1;
    ULONG Scanned;

    PageIndex = MmModifiedPageListByColor[0].Flink;
    for (Scanned = 0;
         (PageIndex != LIST_HEAD) && (Scanned < MI_SH4_STANDBY_SCAN);
         Scanned++, PageIndex = Pfn1->u1.Flink)
    {
        Pfn1 = MI_PFN_ELEMENT(PageIndex);
        if (!MiSh4IsPrivatePage(Pfn1) ||
            Pfn1->u3.e2.ReferenceCount ||
            Pfn1->u3.e1.ReadInProgress ||
            Pfn1->u3.e1.WriteInProgress)
        {
            continue;
        }

        /* A modified page has no valid copy: the trimmer frees it */
        ASSERT(!MI_SH4_IS_PAGE_FILE_PTE(&Pfn1->OriginalPte));

        MiUnlinkPageFromList(Pfn1);

        /* Off the lists while it is written. A fault on it waits for the
           write (MiResolveTransitionFault), a deletion leaves the page to
           be freed here */
        Pfn1->u3.e2.ReferenceCount = 1;
        Pfn1->u3.e1.PageLocation = TransitionPage;
        Pfn1->u3.e1.WriteInProgress = 1;
        Pfn1->u3.e1.Modified = 0;
        Pfn1->u1.Event = NULL;

        *PageFrameIndex = PageIndex;
        return Pfn1;
    }

    return NULL;
}

/*
 * Called by the balancer thread on every pass, at PASSIVE_LEVEL.
 */
VOID
NTAPI
MiSh4WriteModifiedPages(
    _In_ ULONG MinimumAvailablePages)
{
    static ULONG Reports;
    PFN_NUMBER PageIndex;
    ULONG PageFileIndex;
    ULONG_PTR PageFileOffset;
    ULONG Written = 0, Protection;
    NTSTATUS Status;
    BOOLEAN FreeCopy;
    PMMPFN Pfn1;
    KIRQL OldIrql;

    ASSERT(KeGetCurrentIrql() == PASSIVE_LEVEL);

    while ((Written < MI_SH4_WRITE_MAX_PAGES) &&
           MmModifiedPageListHead.Total &&
           ((MmModifiedPageListHead.Total >= MI_SH4_WRITE_MODIFIED_PAGES) ||
            (MmAvailablePages < 2 * MinimumAvailablePages)))
    {
        /* A place in the paging file first (this may wait) */
        if (!MiSh4AllocatePageFilePage(&PageFileIndex, &PageFileOffset))
            break;

        OldIrql = MiAcquirePfnLock();
        Pfn1 = MiSh4TakeModifiedPage(&PageIndex);
        MiReleasePfnLock(OldIrql);
        if (!Pfn1)
        {
            MiSh4FreePageFilePage(PageFileIndex, PageFileOffset);
            break;
        }

        /* The trimmer left no line of the page in the cache, and nothing
           maps it: make sure, since the SD card driver reads it through its
           physical address */
        KiSh4FlushDcacheRange((PVOID)SH4_P1(PageIndex << PAGE_SHIFT),
                              PAGE_SIZE,
                              TRUE,
                              TRUE);

        Status = MiSh4WritePageFile(PageIndex, PageFileIndex, PageFileOffset);

        OldIrql = MiAcquirePfnLock();
        ASSERT(Pfn1->u3.e1.WriteInProgress == 1);
        ASSERT(Pfn1->u3.e2.ReferenceCount == 1);
        Pfn1->u3.e1.WriteInProgress = 0;

        /* Wake up the faults that waited for the write */
        if (Pfn1->u1.Event)
            KeSetEvent(Pfn1->u1.Event, IO_NO_INCREMENT, FALSE);
        Pfn1->u1.Event = NULL;

        FreeCopy = TRUE;
        if (MI_IS_PFN_DELETED(Pfn1))
        {
            /* Freed meanwhile: the page goes to the free list below */
        }
        else if (!NT_SUCCESS(Status))
        {
            /* Back to the modified list */
            Pfn1->u3.e1.Modified = 1;
            MiSh4WriteFailures++;
        }
        else
        {
            /* The copy is good: the page goes to the standby list */
            Protection = Pfn1->OriginalPte.u.Soft.Protection;
            Pfn1->OriginalPte.u.Long = 0;
            Pfn1->OriginalPte.u.Soft.Protection = Protection;
            Pfn1->OriginalPte.u.Soft.PageFileLow = PageFileIndex;
            Pfn1->OriginalPte.u.Soft.PageFileHigh = PageFileOffset;
            FreeCopy = FALSE;
            MiSh4PagesWritten++;
            Written++;
        }

        MiDecrementReferenceCount(Pfn1, PageIndex);
        MiReleasePfnLock(OldIrql);

        if (FreeCopy)
            MiSh4FreePageFilePage(PageFileIndex, PageFileOffset);

        if (!NT_SUCCESS(Status))
            break;
    }

    if (Written && ((++Reports % 8) == 1))
    {
        DPRINT1("Mm page writer: %lu pages written (total %lu, failed %lu), standby pages "
                "reused %lu, modified list %lu KB, available %lu KB\n",
                Written, MiSh4PagesWritten, MiSh4WriteFailures, MiSh4StandbyReused,
                (ULONG)(MmModifiedPageListHead.Total * (PAGE_SIZE / 1024)),
                (ULONG)(MmAvailablePages * (PAGE_SIZE / 1024)));
    }
}
