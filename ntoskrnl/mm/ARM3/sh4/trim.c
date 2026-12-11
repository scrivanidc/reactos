/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Working set trimming of private user pages
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * ARM3 does not fill the working set lists (MiInsertInWorkingSetList has
 * no callers), so the trimmer of wslist.cpp has nothing to walk. This one
 * walks the user page tables of each process instead, with the Accessed
 * bit as the age of a page: the TLB-miss handler sets it when it loads the
 * translation (ke/sh4/trap.S), and a pass clears it and flushes the TLB.
 * A page found with the bit still clear on a later pass was not touched
 * in between and can leave the working set:
 *
 *  - its PTE becomes a transition PTE (the page frame and the protection);
 *  - the page goes to the modified list, or to the standby list when the
 *    paging file has a good copy of it (pagewrt.c). A fault on it takes it
 *    back (MiResolveTransitionFault), the deletion of the address frees
 *    it; the page writer moves modified pages to the paging file and the
 *    standby list, from where the page allocator reuses them.
 *
 * Only plain private pages are taken: not shared (prototype PTEs), not
 * locked, not of the legacy memory manager, with one PTE, and with a
 * protection the PTE agrees with. A clean page without a copy in the
 * paging file (none should exist: a new private page is modified) stays.
 *
 * MiSh4TrimMode: 0 off, 1 when the available memory runs low, 2 on every
 * pass of the balancer (a test of the transition faults).
 */

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

#define MODULE_INVOLVED_IN_ARM3
#include "../miarm.h"

/* 0: off, 1: when memory is low, 2: always (test) */
ULONG MiSh4TrimMode = 1;

/* Totals since boot */
ULONG MiSh4TrimmedPages;
ULONG MiSh4TrimPasses;

/* Processes looked at in one pass */
#define MI_SH4_TRIM_MAX_PROCESSES   32

/* Pages trimmed in one pass */
#define MI_SH4_TRIM_MAX_PAGES       256

/* Leave the rest once the modified list holds this many pages (4 MB): the
   page writer is behind, or the paging file is full */
#define MI_SH4_TRIM_MODIFIED_LIMIT  1024

/* Balancer passes (2 seconds) between two reports */
#define MI_SH4_TRIM_REPORT_PASSES   5

typedef struct _MI_SH4_TRIM_STATE
{
    BOOLEAN Trim;
    ULONG Aged;
    ULONG Trimmed;
    ULONG Clean;
    ULONG Skipped;
} MI_SH4_TRIM_STATE, *PMI_SH4_TRIM_STATE;

/*
 * The protection a trimmed page keeps in its transition PTE, or 0 when the
 * page cannot be trimmed.
 */
static
ULONG
MiSh4TrimProtection(
    _In_ PMMPTE PointerPte,
    _In_ MMPTE TempPte,
    _In_ PFN_NUMBER PageTableIndex,
    _In_ PMMPFN Pfn1)
{
    ULONG Protection;
    ULONG_PTR Mask;

    if (MI_IS_ROS_PFN(Pfn1) ||
        Pfn1->u3.e1.PrototypePte ||
        (Pfn1->PteAddress != PointerPte) ||
        (Pfn1->u4.PteFrame != PageTableIndex) ||
        (Pfn1->u3.e1.PageLocation != ActiveAndValid) ||
        (Pfn1->u2.ShareCount != 1) ||
        (Pfn1->u3.e2.ReferenceCount != 1) ||
        Pfn1->u3.e1.ReadInProgress ||
        Pfn1->u3.e1.WriteInProgress ||
        Pfn1->u4.AweAllocation ||
        Pfn1->Wsle.u1.e1.LockedInWs ||
        Pfn1->Wsle.u1.e1.LockedInMemory)
    {
        return 0;
    }

    /* A user page that is not copy-on-write */
    if (!TempPte.u.Hard.Owner || TempPte.u.Hard.CopyOnWrite)
        return 0;

    /* The original PTE of a private page: its protection, and maybe a
       copy in the paging file (pagewrt.c) */
    if (Pfn1->OriginalPte.u.Soft.Prototype ||
        Pfn1->OriginalPte.u.Soft.Transition)
    {
        return 0;
    }

    /* A clean page goes to the standby list: only when the paging file
       has its contents */
    if (!Pfn1->u3.e1.Modified && !TempPte.u.Hard.Dirty &&
        !MI_SH4_IS_PAGE_FILE_PTE(&Pfn1->OriginalPte))
    {
        return 0;
    }

    Protection = Pfn1->OriginalPte.u.Soft.Protection;
    switch (Protection)
    {
        case MM_READONLY:
        case MM_EXECUTE:
        case MM_EXECUTE_READ:
        case MM_READWRITE:
        case MM_EXECUTE_READWRITE:
            break;

        default:
            /* Copy-on-write, guard, no-cache, no-access: leave them */
            return 0;
    }

    /* The PTE must agree, or the page would come back with another
       protection */
    Mask = MmProtectToPteMask[Protection];
    if (((Mask & PTE_READWRITE) != 0) != (TempPte.u.Hard.Write != 0))
        return 0;

    return Protection;
}

/*
 * One page table of the current process. PFN lock held.
 */
static
VOID
MiSh4TrimPageTable(
    _In_ PMMPDE PointerPde,
    _Inout_ PMI_SH4_TRIM_STATE State)
{
    PFN_NUMBER PageTableIndex = PFN_FROM_PTE(PointerPde);
    PMMPTE PointerPte = MiPdeToPte(PointerPde);
    PMMPTE LastPte = PointerPte + PTE_PER_PAGE;
    PFN_NUMBER PageFrameIndex;
    BOOLEAN Changed = FALSE;
    MMPTE TempPte, TransitionPte;
    ULONG Protection;
    PMMPFN Pfn1;

    for (; PointerPte < LastPte; PointerPte++)
    {
        TempPte = *PointerPte;
        if (!TempPte.u.Hard.Valid)
            continue;
        if (MiPteToAddress(PointerPte) > MM_HIGHEST_USER_ADDRESS)
            break;

        /* Used since the last pass: younger again */
        if (TempPte.u.Hard.Accessed)
        {
            TempPte.u.Hard.Accessed = 0;
            PointerPte->u.Long = TempPte.u.Long;
            State->Aged++;
            Changed = TRUE;
            continue;
        }

        if (!State->Trim)
            continue;

        PageFrameIndex = PFN_FROM_PTE(&TempPte);
        if ((PageFrameIndex < MmLowestPhysicalPage) ||
            (PageFrameIndex > MmHighestPhysicalPage))
        {
            continue;
        }
        Pfn1 = MiGetPfnEntry(PageFrameIndex);
        if (!Pfn1)
            continue;

        Protection = MiSh4TrimProtection(PointerPte, TempPte, PageTableIndex, Pfn1);
        if (!Protection)
        {
            State->Skipped++;
            continue;
        }

        /* Out of the working set: as TrimWsList does (wslist.cpp). A page
           written to since it was read from the paging file goes to the
           modified list and its copy there is no longer good. */
        if (TempPte.u.Hard.Dirty)
            Pfn1->u3.e1.Modified = 1;
        if (Pfn1->u3.e1.Modified)
            MiSh4ReleasePageFileCopy(Pfn1);
        else
            State->Clean++;
        MI_MAKE_TRANSITION_PTE(&TransitionPte, PageFrameIndex, Protection);
        MI_WRITE_INVALID_PTE(PointerPte, TransitionPte);
        Changed = TRUE;

        /* Leave no line of the page in the operand cache: the page is
           written out (stage 2) or mapped again through another TLB entry.
           The mapping had the color of the page (MiSh4PrepareValidPte maps
           it uncached otherwise), so the P1 address finds the same lines. */
        KiSh4FlushDcacheRange((PVOID)SH4_P1(PageFrameIndex << PAGE_SHIFT),
                              PAGE_SIZE,
                              TRUE,
                              TRUE);

        MiDecrementShareCount(Pfn1, PageFrameIndex);
        State->Trimmed++;

        if ((State->Trimmed >= MI_SH4_TRIM_MAX_PAGES) ||
            (MmModifiedPageListHead.Total >= MI_SH4_TRIM_MODIFIED_LIMIT))
        {
            State->Trim = FALSE;
        }
    }

    /* No thread runs before the PFN lock is released: one flush for the
       page table. A cleared Accessed bit is set again by the next TLB miss
       on the page, a trimmed page faults. */
    if (Changed)
        KeFlushProcessTb();
}

/*
 * The user page tables of the current (attached) process.
 */
static
VOID
MiSh4TrimProcess(
    _In_ PEPROCESS Process,
    _Inout_ PMI_SH4_TRIM_STATE State)
{
    PETHREAD Thread = PsGetCurrentThread();
    PMMPDE PointerPde, LastPde;
    KIRQL OldIrql;

    /* Never wait for the working set of a process: a thread of it may be
       waiting for the balancer */
    KeEnterGuardedRegion();
    if (!ExTryToAcquirePushLockExclusive(&Process->Vm.WorkingSetMutex))
    {
        KeLeaveGuardedRegion();
        return;
    }
    ASSERT(!MI_IS_WS_UNSAFE(Process));
    Thread->OwnsProcessWorkingSetExclusive = TRUE;

    PointerPde = MiAddressToPde(NULL);
    LastPde = MiAddressToPde(MM_HIGHEST_USER_ADDRESS);
    for (; PointerPde <= LastPde; PointerPde++)
    {
        if (!PointerPde->u.Hard.Valid)
            continue;

        OldIrql = MiAcquirePfnLock();
        MiSh4TrimPageTable(PointerPde, State);
        MiReleasePfnLock(OldIrql);
    }

    MiUnlockProcessWorkingSet(Process, Thread);
}

/*
 * Called by the balancer thread on every tick of its timer (2 seconds).
 */
VOID
NTAPI
MiSh4TrimWorkingSets(
    _In_ ULONG MinimumAvailablePages)
{
    static ULONG ReportPasses, ReportTrimmed, ReportClean, ReportAged;
    PEPROCESS Processes[MI_SH4_TRIM_MAX_PROCESSES];
    MI_SH4_TRIM_STATE State;
    PLIST_ENTRY Entry;
    PMMSUPPORT Vm;
    PEPROCESS Process;
    ULONG Count = 0, i;
    KIRQL OldIrql;

    RtlZeroMemory(&State, sizeof(State));

    /* Age the pages when memory gets short, trim them when it is */
    if ((MiSh4TrimMode == 0) ||
        ((MiSh4TrimMode == 1) && (MmAvailablePages >= 2 * MinimumAvailablePages)))
    {
        goto Report;
    }

    State.Trim = ((MiSh4TrimMode == 2) || (MmAvailablePages < MinimumAvailablePages)) &&
                 (MmModifiedPageListHead.Total < MI_SH4_TRIM_MODIFIED_LIMIT);

    /* Take the processes out of the list with a reference, so that it can
       change while they are trimmed */
    OldIrql = MiAcquireExpansionLock();
    for (Entry = MmWorkingSetExpansionHead.Flink;
         (Entry != &MmWorkingSetExpansionHead) && (Count < MI_SH4_TRIM_MAX_PROCESSES);
         Entry = Entry->Flink)
    {
        Vm = CONTAINING_RECORD(Entry, MMSUPPORT, WorkingSetExpansionLinks);
        if (!MI_IS_PROCESS_WORKING_SET(Vm))
            continue;

        Process = CONTAINING_RECORD(Vm, EPROCESS, Vm);
        if ((Process == PsInitialSystemProcess) || (Process == PsIdleProcess) ||
            Process->VmDeleted)
        {
            continue;
        }

        if (ObReferenceObjectSafe(Process))
            Processes[Count++] = Process;
    }
    MiReleaseExpansionLock(OldIrql);

    for (i = 0; i < Count; i++)
    {
        Process = Processes[i];

        /* Not while it exits */
        if (ExAcquireRundownProtection(&Process->RundownProtect))
        {
            if (!Process->VmDeleted)
            {
                KeAttachProcess(&Process->Pcb);
                MiSh4TrimProcess(Process, &State);
                KeDetachProcess();
            }
            ExReleaseRundownProtection(&Process->RundownProtect);
        }

        ObDereferenceObject(Process);
    }

    MiSh4TrimPasses++;
    MiSh4TrimmedPages += State.Trimmed;

Report:
    /* Every few passes while there is something to tell */
    ReportTrimmed += State.Trimmed;
    ReportClean += State.Clean;
    ReportAged += State.Aged;

    if (ReportTrimmed && (++ReportPasses >= MI_SH4_TRIM_REPORT_PASSES))
    {
        DPRINT1("Mm trim: %lu pages trimmed (%lu clean), %lu aged in %lu passes; total trimmed %lu, "
                "transition faults %lu, modified list %lu KB, available %lu KB\n",
                ReportTrimmed, ReportClean, ReportAged, ReportPasses, MiSh4TrimmedPages,
                KeGetCurrentPrcb()->MmTransitionCount,
                (ULONG)(MmModifiedPageListHead.Total * (PAGE_SIZE / 1024)),
                (ULONG)(MmAvailablePages * (PAGE_SIZE / 1024)));
        ReportPasses = ReportTrimmed = ReportClean = ReportAged = 0;
    }
}
