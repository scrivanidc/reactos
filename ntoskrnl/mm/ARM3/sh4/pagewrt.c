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
 *  - a thread of its own writes them to the paging file, up to 16 pages
 *    to consecutive places in one request (one multiple block write of
 *    the SD card). The page keeps the place of its copy in its original
 *    PTE (PFN) and goes to the standby list, where it still counts as
 *    available memory. The balancer thread wakes it up on every pass. The
 *    SD card driver moves the data with the CPU (about 100 KB/s), so the
 *    thread runs below the threads of the user interface, which take the
 *    CPU back in the middle of a write; when the available memory falls
 *    under the minimum it runs at the priority of the balancer instead;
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

/* Pages written in one pass of the balancer, in requests of up to
   MI_SH4_PAGE_FILE_RUN consecutive pages of the paging file */
#define MI_SH4_WRITE_MAX_PAGES      128

/* Write once the modified list holds this many pages (512 KB), or when
   memory gets short */
#define MI_SH4_WRITE_MODIFIED_PAGES 128

/* Standby pages looked at for one page to reuse */
#define MI_SH4_STANDBY_SCAN         64

/* pfnlist.c: the list that the modified pages are linked in */
extern MMPFNLIST MmModifiedPageListByColor[1];

/* Priorities of the page writer thread: below the user interface (normal
   8, csrss 13), or as the balancer when memory is short */
#define MI_SH4_WRITER_PRIORITY          7
#define MI_SH4_WRITER_URGENT_PRIORITY   (LOW_REALTIME_PRIORITY + 1)

/* Totals since boot */
ULONG MiSh4PagesWritten;
ULONG MiSh4WriteFailures;
ULONG MiSh4StandbyReused;

/* The page writer thread and what wakes it up */
static KEVENT MiSh4PageWriterEvent;
static PKTHREAD MiSh4WriterThread;
static ULONG MiSh4WriterMinimumPages;
static KPRIORITY MiSh4WriterPriority;
ULONG MiSh4UrgentWrites;

/* Time spent in the writes, 100 ns units */
static ULONGLONG MiSh4WriteTime;

/* Diagnostic: the last events of the pages the trimmer and the page writer
   handled, to tell where a page that went wrong came from */
#define MI_SH4_PFN_TRACE            1024

static struct
{
    ULONG PageFrameIndex;
    ULONG Event;
} MiSh4PfnTrace[MI_SH4_PFN_TRACE];
static ULONG MiSh4PfnTraceNext;

/* Diagnostic: the last four events of each page of the 16 MB, the newest
   in the low byte. The trace above holds the trims, writes and reuses of
   all pages and turns over in a trim pass; this keeps a page's own. */
#define MI_SH4_PFN_HISTORY_FIRST    (0x0C000000UL >> PAGE_SHIFT)
#define MI_SH4_PFN_HISTORY_PAGES    ((16 * 1024 * 1024) >> PAGE_SHIFT)
static ULONG MiSh4PfnHistory[MI_SH4_PFN_HISTORY_PAGES];

VOID
NTAPI
MiSh4NotePfn(
    _In_ PFN_NUMBER PageFrameIndex,
    _In_ ULONG Event)
{
    ULONG_PTR Index = PageFrameIndex - MI_SH4_PFN_HISTORY_FIRST;

    if (Index < MI_SH4_PFN_HISTORY_PAGES)
        MiSh4PfnHistory[Index] = (MiSh4PfnHistory[Index] << 8) | (UCHAR)Event;
}

VOID
NTAPI
MiSh4TracePfn(
    _In_ PFN_NUMBER PageFrameIndex,
    _In_ ULONG Event)
{
    ULONG i = MiSh4PfnTraceNext++ % MI_SH4_PFN_TRACE;

    MiSh4PfnTrace[i].PageFrameIndex = (ULONG)PageFrameIndex;
    MiSh4PfnTrace[i].Event = Event;
    MiSh4NotePfn(PageFrameIndex, Event);
}

VOID
NTAPI
MiSh4ReportPfn(
    _In_ PFN_NUMBER PageFrameIndex)
{
    PMMPFN Pfn1 = MiGetPfnEntry(PageFrameIndex);
    ULONG_PTR Index = PageFrameIndex - MI_SH4_PFN_HISTORY_FIRST;
    ULONG n, i, Found = 0, History;
    CHAR Events[5];

    if (Pfn1)
    {
        DbgPrint("  page %lx: location %lu, references %u, shares %lu, PTE %p, frame %lx, original %08lx, ROS %u, modified %u\n",
                 PageFrameIndex,
                 (ULONG)Pfn1->u3.e1.PageLocation,
                 Pfn1->u3.e2.ReferenceCount,
                 (ULONG)Pfn1->u2.ShareCount,
                 Pfn1->PteAddress,
                 (ULONG)Pfn1->u4.PteFrame,
                 Pfn1->OriginalPte.u.Long,
                 (ULONG)MI_IS_ROS_PFN(Pfn1),
                 (ULONG)Pfn1->u3.e1.Modified);
    }

    /* Its own last events, oldest first: T trimmed, W written to the
       paging file, R reused from standby, Z/z/Y zeroed, P read from the
       paging file, t taken back from a list, d first write, C protection
       changed, M/m mapped by the kernel cached/uncached */
    if (Index < MI_SH4_PFN_HISTORY_PAGES)
    {
        History = MiSh4PfnHistory[Index];
        for (i = 0; i < 4; i++)
        {
            Events[i] = (CHAR)(History >> (24 - 8 * i));
            if (!Events[i])
                Events[i] = '-';
        }
        Events[4] = 0;
        DbgPrint("  page %lx: history %s\n", PageFrameIndex, Events);
    }

    /* Newest first */
    for (n = 0; n < MI_SH4_PFN_TRACE; n++)
    {
        i = (MiSh4PfnTraceNext - 1 - n) % MI_SH4_PFN_TRACE;
        if (MiSh4PfnTrace[i].Event && (MiSh4PfnTrace[i].PageFrameIndex == PageFrameIndex))
        {
            DbgPrint("  page %lx: %c, %lu events ago\n", PageFrameIndex, (CHAR)MiSh4PfnTrace[i].Event, n);
            if (++Found == 8)
                break;
        }
    }
    if (!Found)
        DbgPrint("  page %lx: not among the last %u trims, writes and reuses\n", PageFrameIndex, MI_SH4_PFN_TRACE);
}

/*
 * Diagnostic, for the report of a user exception (ke/sh4/exp.c): the PTE
 * of a user address of the current process and the story of its page.
 */
VOID
NTAPI
MmSh4ReportUserPage(
    _In_ PVOID Address)
{
    PMMPTE PointerPte;
    MMPTE TempPte;
    PFN_NUMBER PageFrameIndex;

    if (Address > MM_HIGHEST_USER_ADDRESS)
        return;

    if (!MiAddressToPde(Address)->u.Hard.Valid)
    {
        DbgPrint("  user page %p: no page table\n", PAGE_ALIGN(Address));
        return;
    }

    PointerPte = MiAddressToPte(Address);
    TempPte = *PointerPte;
    if (TempPte.u.Hard.Valid)
    {
        PageFrameIndex = TempPte.u.Hard.PageFrameNumber;
        DbgPrint("  user page %p: PTE %08lx, %s, %s, color %lu, frame color %lu\n",
                 PAGE_ALIGN(Address), TempPte.u.Long,
                 TempPte.u.Hard.Cached ? "cached" : "uncached",
                 TempPte.u.Hard.Dirty ? "dirty" : "clean",
                 (ULONG)MI_SH4_CACHE_COLOR(Address),
                 (ULONG)(PageFrameIndex & (MI_SH4_CACHE_COLORS - 1)));
        MiSh4ReportPfn(PageFrameIndex);
    }
    else if (TempPte.u.Soft.Transition && !TempPte.u.Soft.Prototype)
    {
        DbgPrint("  user page %p: PTE %08lx, transition\n", PAGE_ALIGN(Address), TempPte.u.Long);
        MiSh4ReportPfn(TempPte.u.Trans.PageFrameNumber);
    }
    else
    {
        DbgPrint("  user page %p: PTE %08lx, not valid\n", PAGE_ALIGN(Address), TempPte.u.Long);
    }
}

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
 * Whether a standby page can go to another use: a private page that the
 * paging file holds a copy of, with no I/O and no reference. The other
 * standby pages stay where they are. PFN lock held.
 */
BOOLEAN
NTAPI
MiSh4IsReusableStandbyPage(
    _In_ PMMPFN Pfn1)
{
    return (Pfn1->u3.e1.PageLocation == StandbyPageList) &&
           MiSh4IsPrivatePage(Pfn1) &&
           MI_SH4_IS_PAGE_FILE_PTE(&Pfn1->OriginalPte) &&
           !Pfn1->u3.e2.ReferenceCount &&
           !Pfn1->u3.e1.ReadInProgress &&
           !Pfn1->u3.e1.WriteInProgress;
}

/*
 * Takes a reusable standby page off its list and points the PTE that held
 * it to the paging file copy. The page is left as MiRemovePageByColor
 * leaves a page of the free list. PFN lock held.
 */
static
VOID
MiSh4ReclaimStandbyPage(
    _In_ PFN_NUMBER PageIndex,
    _In_ PMMPFN Pfn1)
{
    PFN_NUMBER PageTableIndex;
    PMMPTE OwnerPte;
    MMPTE TempPte, NewPte;
    USHORT OldColor, OldCache;

    ASSERT(MiSh4IsReusableStandbyPage(Pfn1));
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
    MiSh4TracePfn(PageIndex, 'R');
}

/*
 * A standby page for MiRemoveAnyPage/MiRemoveZeroPage, preferably of the
 * given color: taken off the list and left as a page from the free list
 * would be. 0 when there is none. PFN lock held.
 */
PFN_NUMBER
NTAPI
MiSh4RemoveStandbyPage(
    _In_ ULONG Color,
    _In_ BOOLEAN AnyColor)
{
    PFN_NUMBER PageIndex, Found = 0;
    PMMPFN Pfn1, Found1 = NULL;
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
            if (!MiSh4IsReusableStandbyPage(Pfn1))
                continue;

            if (!Found1 && AnyColor)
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

    MiSh4ReclaimStandbyPage(Found, Found1);
    return Found;
}

/*
 * Moves a reusable standby page to the free list, for the allocators that
 * pick physical pages themselves (MiFindContiguousPages for kernel stacks,
 * MiAllocatePagesForMdl): MiIsPfnFree lets them take such pages, then
 * MiUnlinkFreeOrZeroedPage calls this. PFN lock held.
 */
VOID
NTAPI
MiSh4FreeStandbyPage(
    _In_ PMMPFN Pfn1)
{
    PFN_NUMBER PageIndex = MiGetPfnEntryIndex(Pfn1);

    MiSh4ReclaimStandbyPage(PageIndex, Pfn1);
    MiInsertPageInFreeList(PageIndex);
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
 * Low priority while memory lasts, the balancer's when it is short. From
 * the writer itself, and from the balancer when memory gets short.
 */
static
VOID
MiSh4SetWriterPriority(
    _In_ ULONG MinimumAvailablePages)
{
    KPRIORITY Priority = MI_SH4_WRITER_PRIORITY;

    if (!MiSh4WriterThread)
        return;

    if (MmAvailablePages < MinimumAvailablePages)
        Priority = MI_SH4_WRITER_URGENT_PRIORITY;

    if (Priority != MiSh4WriterPriority)
    {
        if (Priority == MI_SH4_WRITER_URGENT_PRIORITY)
            MiSh4UrgentWrites++;
        MiSh4WriterPriority = Priority;
        KeSetPriorityThread(MiSh4WriterThread, Priority);
    }
}

/*
 * One pass of the page writer thread, at PASSIVE_LEVEL.
 */
static
VOID
MiSh4WriteModifiedPages(
    _In_ ULONG MinimumAvailablePages)
{
    static ULONG Reports;
    PFN_NUMBER Pages[MI_SH4_PAGE_FILE_RUN];
    PMMPFN Pfns[MI_SH4_PAGE_FILE_RUN];
    ULONG PageFileIndex;
    ULONG_PTR PageFileOffset;
    ULONG Written = 0, Writes = 0, Wanted, Run, Taken, i, Protection;
    NTSTATUS Status = STATUS_SUCCESS;
    ULONGLONG StartTime;
    ULONG Milliseconds;
    BOOLEAN FreeCopy;
    PMMPFN Pfn1;
    KIRQL OldIrql;

    ASSERT(KeGetCurrentIrql() == PASSIVE_LEVEL);

    while ((Written < MI_SH4_WRITE_MAX_PAGES) &&
           MmModifiedPageListHead.Total &&
           ((MmModifiedPageListHead.Total >= MI_SH4_WRITE_MODIFIED_PAGES) ||
            (MmAvailablePages < 2 * MinimumAvailablePages)))
    {
        MiSh4SetWriterPriority(MinimumAvailablePages);

        /* Consecutive places in the paging file first (this may wait) */
        Wanted = min(MmModifiedPageListHead.Total, MI_SH4_PAGE_FILE_RUN);
        Run = MiSh4AllocatePageFileRun(Wanted, &PageFileIndex, &PageFileOffset);
        if (!Run)
            break;

        OldIrql = MiAcquirePfnLock();
        for (Taken = 0; Taken < Run; Taken++)
        {
            Pfns[Taken] = MiSh4TakeModifiedPage(&Pages[Taken]);
            if (!Pfns[Taken])
                break;
        }
        MiReleasePfnLock(OldIrql);

        /* Fewer pages than places: give the rest back */
        for (i = Taken; i < Run; i++)
            MiSh4FreePageFilePage(PageFileIndex, PageFileOffset + i);
        if (!Taken)
            break;

        /* The trimmer left no line of the pages in the cache, and nothing
           maps them: make sure, since the SD card driver reads them through
           their physical addresses */
        for (i = 0; i < Taken; i++)
        {
            KiSh4FlushDcacheRange((PVOID)SH4_P1(Pages[i] << PAGE_SHIFT),
                                  PAGE_SIZE,
                                  TRUE,
                                  TRUE);
        }

        StartTime = KeQueryInterruptTime();
        Status = MiSh4WritePageFileRun(Pages, Taken, PageFileIndex, PageFileOffset);
        MiSh4WriteTime += KeQueryInterruptTime() - StartTime;
        Writes++;

        OldIrql = MiAcquirePfnLock();
        for (i = 0; i < Taken; i++)
        {
            Pfn1 = Pfns[i];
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
                Pfn1->OriginalPte.u.Soft.PageFileHigh = PageFileOffset + i;
                FreeCopy = FALSE;
                MiSh4PagesWritten++;
                MiSh4TracePfn(Pages[i], 'W');
                Written++;
            }

            /* The PFN lock is a spin lock: freeing a place takes another
               one, which is fine at DISPATCH_LEVEL */
            if (FreeCopy)
                MiSh4FreePageFilePage(PageFileIndex, PageFileOffset + i);

            MiDecrementReferenceCount(Pfn1, Pages[i]);
        }
        MiReleasePfnLock(OldIrql);

        if (!NT_SUCCESS(Status))
            break;
    }

    if (Written && ((++Reports % 8) == 1))
    {
        /* Wall time of the writes (the thread may have been preempted in
           the middle of one) */
        Milliseconds = (ULONG)(MiSh4WriteTime / 10000);
        DPRINT1("Mm page writer: %lu pages written in %lu writes (total %lu in %lu ms, %lu KB/s, "
                "failed %lu, urgent %lu), standby pages reused %lu, modified list %lu KB, "
                "available %lu KB\n",
                Written, Writes, MiSh4PagesWritten, Milliseconds,
                Milliseconds ? (ULONG)((ULONGLONG)MiSh4PagesWritten * (PAGE_SIZE / 1024) * 1000 / Milliseconds) : 0,
                MiSh4WriteFailures, MiSh4UrgentWrites,
                MiSh4StandbyReused,
                (ULONG)(MmModifiedPageListHead.Total * (PAGE_SIZE / 1024)),
                (ULONG)(MmAvailablePages * (PAGE_SIZE / 1024)));
    }
}

static
VOID
NTAPI
MiSh4PageWriterThread(
    _In_ PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);

    while (TRUE)
    {
        KeWaitForSingleObject(&MiSh4PageWriterEvent, Executive, KernelMode, FALSE, NULL);
        MiSh4WriteModifiedPages(MiSh4WriterMinimumPages);
    }
}

/*
 * Called by the balancer thread on every pass: the page writer looks at
 * the modified list.
 */
VOID
NTAPI
MiSh4WakePageWriter(
    _In_ ULONG MinimumAvailablePages)
{
    MiSh4WriterMinimumPages = MinimumAvailablePages;

    /* Short of memory: the writer may be waiting behind the user interface
       for the CPU, take it up now */
    if (MmAvailablePages < MinimumAvailablePages)
        MiSh4SetWriterPriority(MinimumAvailablePages);

    KeSetEvent(&MiSh4PageWriterEvent, IO_NO_INCREMENT, FALSE);
}

/*
 * Starts the page writer thread (with the balancer thread).
 */
VOID
NTAPI
MiSh4InitPageWriter(VOID)
{
    HANDLE Handle;
    NTSTATUS Status;

    KeInitializeEvent(&MiSh4PageWriterEvent, SynchronizationEvent, FALSE);

    Status = PsCreateSystemThread(&Handle,
                                  THREAD_ALL_ACCESS,
                                  NULL,
                                  NULL,
                                  NULL,
                                  MiSh4PageWriterThread,
                                  NULL);
    if (!NT_SUCCESS(Status))
        KeBugCheck(MEMORY_MANAGEMENT);

    /* Kept for its priority; a system thread never goes away */
    Status = ObReferenceObjectByHandle(Handle,
                                       THREAD_ALL_ACCESS,
                                       PsThreadType,
                                       KernelMode,
                                       (PVOID *)&MiSh4WriterThread,
                                       NULL);
    ZwClose(Handle);
    if (!NT_SUCCESS(Status))
        KeBugCheck(MEMORY_MANAGEMENT);

    MiSh4WriterPriority = MI_SH4_WRITER_PRIORITY;
    KeSetPriorityThread(MiSh4WriterThread, MiSh4WriterPriority);
}
