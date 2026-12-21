/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Working set trimming of private user pages and registry hives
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
 * The paged pool pages of the registry hives (1.2 MB of the 1.6 MB of
 * paged pool in a cmd session) go the same way, under the system working
 * set lock: MiSh4TrimPagedPool finds them through the big page table of
 * the pool. Only the registry: the other users of the paged pool may touch
 * it at DISPATCH_LEVEL, where a fault cannot be resolved. A fault on such a
 * page is a kernel fault on a transition or paging file PTE (pagfault.c),
 * freeing it goes through MiDeleteSystemPageableVm (virtual.c).
 *
 * So do the read-only pages (code, constants, exports, relocations) of the
 * biggest drivers, win32k.sys and ftfd.dll (1.4 MB together): their code
 * runs at PASSIVE_LEVEL and APC_LEVEL only (no DPCs, interrupt routines or
 * spin locks of their own). The loader write-protects these pages
 * (MiWriteProtectSystemImage), so they are never dirty: once the paging
 * file holds a copy, a trimmed page goes straight to the standby list. One
 * thing a fault cannot be taken in: the atomic sequences of the kernel ABI
 * (-matomic-model=soft-imask) mask the interrupts, and the fault would let
 * them in again (KeLowerIrql) in the middle of the sequence. A sequence
 * starts on a page that is present, so only the other pages it touches
 * (instructions, PC-relative constants) are kept: MiSh4ScanTrimImage finds
 * them when the image is first seen. A fault that brings back a page of
 * code also drops the instruction cache (pagfault.c).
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

/* The pool tag of the registry (TAG_CM, sdk/lib/cmlib/cmlib.h): its big
   paged pool allocations, the hive bins mostly, can be trimmed. The
   registry runs at PASSIVE_LEVEL under its own locks (its DPCs only queue
   work items), and keeps no prototype PTEs there. */
#define MI_SH4_TRIM_POOL_TAG        '  MC'

/* expool.c: the big allocations (whole pages) and their tags */
#define POOL_BIG_TABLE_ENTRY_FREE   0x1
extern PPOOL_TRACKER_BIG_PAGES PoolBigPageTable;
extern SIZE_T PoolBigPageTableSize;
extern KSPIN_LOCK ExpLargePoolTableLock;

typedef struct _MI_SH4_TRIM_STATE
{
    BOOLEAN Trim;
    ULONG Aged;
    ULONG Trimmed;
    ULONG TrimmedSystem;
    ULONG TrimmedImage;
    ULONG Clean;
    ULONG Skipped;
    ULONG PoolPages;
    ULONG ImagePages;
} MI_SH4_TRIM_STATE, *PMI_SH4_TRIM_STATE;

/* The images whose read-only pages can be trimmed (see above) */
#define MI_SH4_TRIM_IMAGE_KEEP      8

typedef struct _MI_SH4_TRIM_IMAGE
{
    PCWSTR Name;
    PVOID Base;
    ULONG Pages;
    BOOLEAN Ready;
    BOOLEAN Refused;
    ULONG KeepCount;
    ULONG Keep[MI_SH4_TRIM_IMAGE_KEEP];
} MI_SH4_TRIM_IMAGE, *PMI_SH4_TRIM_IMAGE;

static MI_SH4_TRIM_IMAGE MiSh4TrimImages[] =
{
    { L"win32k.sys" },
    { L"ftfd.dll" },
};

/* SH-4 instructions the scan of an image looks for */
#define MI_SH4_IS_LDC_SR(Op)        (((Op) & 0xF0FF) == 0x400E)
#define MI_SH4_OR_IMASK             0xCBF0  /* or #0xF0,r0 */
#define MI_SH4_IS_JUMP(Op)          ((((Op) & 0xE000) == 0xA000) ||     /* bra, bsr */  \
                                     (((Op) & 0xF0DF) == 0x400B) ||     /* jsr, jmp */  \
                                     (((Op) & 0xF0DF) == 0x0003) ||     /* bsrf, braf */ \
                                     ((Op) == 0x000B) || ((Op) == 0x002B) || /* rts, rte */ \
                                     (((Op) & 0xFF00) == 0xC300))       /* trapa */
#define MI_SH4_IS_COND_BRANCH(Op)   ((((Op) & 0xF900) == 0x8900))       /* bt, bf, bt/s, bf/s */
#define MI_SH4_MASKED_MAX           64      /* instructions */

/*
 * The protection a trimmed page keeps in its transition PTE, or 0 when the
 * page cannot be trimmed. SystemProtection: 0 for a user page, else the
 * protection the system page must have.
 */
static
ULONG
MiSh4TrimProtection(
    _In_ PMMPTE PointerPte,
    _In_ MMPTE TempPte,
    _In_ PFN_NUMBER PageTableIndex,
    _In_ PMMPFN Pfn1,
    _In_ ULONG SystemProtection)
{
    BOOLEAN System = (SystemProtection != 0);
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

    /* A user page, or a kernel one of the paged pool or of an image, not
       copy-on-write */
    if (((TempPte.u.Hard.Owner != 0) == System) || TempPte.u.Hard.CopyOnWrite)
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
    if (!Pfn1->u3.e1.Modified &&
        (!TempPte.u.Hard.Dirty || (SystemProtection == MM_EXECUTE_READ)) &&
        !MI_SH4_IS_PAGE_FILE_PTE(&Pfn1->OriginalPte))
    {
        return 0;
    }

    Protection = Pfn1->OriginalPte.u.Soft.Protection;

    /* Paged pool pages are read-write (MiAllocatePoolPages), the image
       pages read-only code (MiSh4SetupTrimImage) */
    if (System && (Protection != SystemProtection))
        return 0;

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
 * Ages or trims the page of one valid PTE. TRUE when the PTE changed (the
 * TLB must be flushed before the PFN lock is released). PFN lock held.
 */
static
BOOLEAN
MiSh4TrimPte(
    _In_ PMMPTE PointerPte,
    _In_ PFN_NUMBER PageTableIndex,
    _In_ ULONG SystemProtection,
    _Inout_ PMI_SH4_TRIM_STATE State)
{
    PFN_NUMBER PageFrameIndex;
    MMPTE TempPte, TransitionPte;
    ULONG Protection;
    PMMPFN Pfn1;

    TempPte = *PointerPte;
    if (!TempPte.u.Hard.Valid)
        return FALSE;

    /* Used since the last pass: younger again */
    if (TempPte.u.Hard.Accessed)
    {
        TempPte.u.Hard.Accessed = 0;
        PointerPte->u.Long = TempPte.u.Long;
        State->Aged++;
        return TRUE;
    }

    if (!State->Trim)
        return FALSE;

    PageFrameIndex = PFN_FROM_PTE(&TempPte);
    if ((PageFrameIndex < MmLowestPhysicalPage) ||
        (PageFrameIndex > MmHighestPhysicalPage))
    {
        return FALSE;
    }
    Pfn1 = MiGetPfnEntry(PageFrameIndex);
    if (!Pfn1)
        return FALSE;

    Protection = MiSh4TrimProtection(PointerPte, TempPte, PageTableIndex, Pfn1, SystemProtection);
    if (!Protection)
    {
        State->Skipped++;
        return FALSE;
    }

    /* Out of the working set: as TrimWsList does (wslist.cpp). A page
       written to since it was read from the paging file goes to the
       modified list and its copy there is no longer good. (Kernel PTEs
       are made with the dirty bit set: a write-protected image page was
       written by the loader only, and that left it modified.) */
    if (TempPte.u.Hard.Dirty && (SystemProtection != MM_EXECUTE_READ))
        Pfn1->u3.e1.Modified = 1;
    if (Pfn1->u3.e1.Modified)
        MiSh4ReleasePageFileCopy(Pfn1);
    else
        State->Clean++;
    MI_MAKE_TRANSITION_PTE(&TransitionPte, PageFrameIndex, Protection);
    MI_WRITE_INVALID_PTE(PointerPte, TransitionPte);
    MiSh4TracePfn(PageFrameIndex, 'T');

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
    if (SystemProtection == MM_READWRITE)
        State->TrimmedSystem++;
    else if (SystemProtection)
        State->TrimmedImage++;

    if ((State->Trimmed >= MI_SH4_TRIM_MAX_PAGES) ||
        (MmModifiedPageListHead.Total >= MI_SH4_TRIM_MODIFIED_LIMIT))
    {
        State->Trim = FALSE;
    }
    return TRUE;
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
    BOOLEAN Changed = FALSE;

    for (; PointerPte < LastPte; PointerPte++)
    {
        if (MiPteToAddress(PointerPte) > MM_HIGHEST_USER_ADDRESS)
            break;
        if (MiSh4TrimPte(PointerPte, PageTableIndex, 0, State))
            Changed = TRUE;
    }

    /* No thread runs before the PFN lock is released: one flush for the
       page table. A cleared Accessed bit is set again by the next TLB miss
       on the page, a trimmed page faults. */
    if (Changed)
        KeFlushProcessTb();
}

/*
 * The pages of the registry hives in the paged pool: the big allocations
 * (whole pages) of the pool tag of the registry. One allocation at a time
 * with the PFN lock and the lock of the big page table held: freeing the
 * allocation takes its tag out of the table first, so a page found with
 * the tag still belongs to the registry, and a single page put in the
 * paged pool S-list for reuse (MiFreePoolPages) is not taken any more.
 * System working set lock held (MiSh4TrimSystem).
 */
static
VOID
MiSh4TrimPagedPool(
    _Inout_ PMI_SH4_TRIM_STATE State)
{
    SIZE_T Index = 0;
    PVOID Va;
    ULONG Pages, i;
    PMMPTE PointerPte;
    PMMPDE PointerPde;
    BOOLEAN Changed;
    KIRQL OldIrql;

    while (TRUE)
    {
        OldIrql = MiAcquirePfnLock();
        KeAcquireSpinLockAtDpcLevel(&ExpLargePoolTableLock);

        /* The next registry allocation in the paged pool */
        for (; Index < PoolBigPageTableSize; Index++)
        {
            Va = PoolBigPageTable[Index].Va;
            if (((ULONG_PTR)Va & POOL_BIG_TABLE_ENTRY_FREE) ||
                (Va < MmPagedPoolStart) || (Va > MmPagedPoolEnd) ||
                ((PoolBigPageTable[Index].Key & ~PROTECTED_POOL) != MI_SH4_TRIM_POOL_TAG))
            {
                continue;
            }
            break;
        }
        if (Index >= PoolBigPageTableSize)
        {
            KeReleaseSpinLockFromDpcLevel(&ExpLargePoolTableLock);
            MiReleasePfnLock(OldIrql);
            break;
        }

        Pages = PoolBigPageTable[Index].NumberOfPages;
        Index++;
        State->PoolPages += Pages;

        Changed = FALSE;
        for (i = 0; i < Pages; i++)
        {
            /* The page table may not be in the page directory of this
               process yet: as a fault would, copy its PDE */
            MiCheckPdeForPagedPool(Va);
            PointerPde = MiAddressToPde(Va);
            if (PointerPde->u.Hard.Valid)
            {
                PointerPte = MiAddressToPte(Va);
                if (MiSh4TrimPte(PointerPte, PFN_FROM_PTE(PointerPde), MM_READWRITE, State))
                    Changed = TRUE;
            }
            Va = (PVOID)((ULONG_PTR)Va + PAGE_SIZE);
        }

        /* As for a page table of a process */
        if (Changed)
            KeFlushProcessTb();

        KeReleaseSpinLockFromDpcLevel(&ExpLargePoolTableLock);
        MiReleasePfnLock(OldIrql);
    }
}

/*
 * Keeps a page of the image that a masked sequence starting on another page
 * touches. FALSE when there are too many of them.
 */
static
BOOLEAN
MiSh4KeepTrimImagePage(
    _Inout_ PMI_SH4_TRIM_IMAGE Image,
    _In_ ULONG_PTR Address,
    _In_ ULONG StartPage)
{
    ULONG Page, i;

    if ((Address < (ULONG_PTR)Image->Base) ||
        (Address >= (ULONG_PTR)Image->Base + Image->Pages * PAGE_SIZE))
    {
        /* Outside the image: not trimmed anyway */
        return TRUE;
    }

    Page = (ULONG)((Address - (ULONG_PTR)Image->Base) >> PAGE_SHIFT);
    if (Page == StartPage)
        return TRUE;

    for (i = 0; i < Image->KeepCount; i++)
    {
        if (Image->Keep[i] == Page)
            return TRUE;
    }

    if (Image->KeepCount >= MI_SH4_TRIM_IMAGE_KEEP)
        return FALSE;
    Image->Keep[Image->KeepCount++] = Page;
    return TRUE;
}

/*
 * Finds the masked sequences in the code of an image (see above): each one
 * starts with "or #0xF0,r0; ldc r0,sr" and ends with the next "ldc rN,sr".
 * The image is refused when a sequence jumps, calls or does not end soon,
 * as the pages it may reach are then unknown. All the pages are present:
 * nothing of the image was trimmed yet.
 */
static
VOID
MiSh4ScanTrimImage(
    _Inout_ PMI_SH4_TRIM_IMAGE Image)
{
    PIMAGE_NT_HEADERS NtHeaders;
    PIMAGE_SECTION_HEADER Section;
    PUSHORT Code = NULL;
    ULONG Count, Sections, Regions = 0, i = 0, j, k, StartPage;
    ULONG_PTR Pc, Target, LastBranch;
    USHORT Op;
    BOOLEAN Ended;

    NtHeaders = RtlImageNtHeader(Image->Base);
    if (!NtHeaders)
    {
        Image->Refused = TRUE;
        return;
    }

    Section = IMAGE_FIRST_SECTION(NtHeaders);
    for (Sections = NtHeaders->FileHeader.NumberOfSections; Sections; Sections--, Section++)
    {
        /* The code; INIT is freed after the driver entry */
        if (!(Section->Characteristics & IMAGE_SCN_MEM_EXECUTE) ||
            (*(PULONG)Section->Name == 'TINI'))
        {
            continue;
        }

        Code = (PUSHORT)((ULONG_PTR)Image->Base + Section->VirtualAddress);
        Count = min(Section->SizeOfRawData, Section->Misc.VirtualSize) / sizeof(USHORT);

        /* Every page of it must be there to be read */
        for (Pc = (ULONG_PTR)Code; Pc < (ULONG_PTR)(Code + Count); Pc += PAGE_SIZE)
        {
            if (!MiAddressToPte((PVOID)Pc)->u.Hard.Valid)
            {
                Image->Refused = TRUE;
                return;
            }
        }

        for (i = 1; i < Count; i++)
        {
            if (!MI_SH4_IS_LDC_SR(Code[i]))
                continue;
            for (k = 1; (k <= 3) && (k <= i); k++)
            {
                if (Code[i - k] == MI_SH4_OR_IMASK)
                    break;
            }
            if ((k > 3) || (k > i))
                continue;

            /* A masked sequence starts after this instruction */
            Regions++;
            StartPage = (ULONG)(((ULONG_PTR)&Code[i] - (ULONG_PTR)Image->Base) >> PAGE_SHIFT);
            Ended = FALSE;
            LastBranch = 0;
            for (j = i + 1; (j < Count) && (j <= i + MI_SH4_MASKED_MAX); j++)
            {
                Pc = (ULONG_PTR)&Code[j];
                Op = Code[j];
                if (!MiSh4KeepTrimImagePage(Image, Pc, StartPage))
                    goto Refuse;

                if (MI_SH4_IS_LDC_SR(Op))
                {
                    Ended = TRUE;
                    break;
                }
                if (MI_SH4_IS_JUMP(Op))
                    goto Refuse;

                /* Constants loaded relative to the PC, and branches within
                   the sequence */
                Target = 0;
                if ((Op & 0xF000) == 0x9000)
                    Target = Pc + 4 + (Op & 0xFF) * 2;
                else if (((Op & 0xF000) == 0xD000) || ((Op & 0xFF00) == 0xC700))
                    Target = (Pc & ~3) + 4 + (Op & 0xFF) * 4;
                else if (MI_SH4_IS_COND_BRANCH(Op))
                {
                    Target = Pc + 4 + (LONG)(CHAR)(Op & 0xFF) * 2;
                    if (Target <= (ULONG_PTR)&Code[i])
                        goto Refuse;
                    LastBranch = max(LastBranch, Target);
                }
                if (Target && !MiSh4KeepTrimImagePage(Image, Target, StartPage))
                    goto Refuse;
            }

            /* A branch past the end would leave the sequence unscanned */
            if (!Ended || (LastBranch > (ULONG_PTR)&Code[j]))
                goto Refuse;
            i = j;
        }
    }

    DPRINT1("Mm trim: %S, %lu masked sequences, %lu pages kept\n",
            Image->Name, Regions, Image->KeepCount);
    return;

Refuse:
    DPRINT1("Mm trim: %S not trimmed, masked sequence at %p\n", Image->Name, &Code[i]);
    Image->Refused = TRUE;
}

/*
 * Finds a trimmable image once it is loaded and write-protected, and gives
 * the PFN entries of its read-only pages the protection their transition
 * PTEs keep (the loader leaves there what the system PTE held before).
 * PASSIVE_LEVEL, system working set lock held.
 */
static
VOID
MiSh4SetupTrimImage(
    _Inout_ PMI_SH4_TRIM_IMAGE Image)
{
    UNICODE_STRING Name;
    PLIST_ENTRY Entry;
    PLDR_DATA_TABLE_ENTRY LdrEntry;
    PMMPTE PointerPte, FirstPte;
    ULONG i;
    KIRQL OldIrql;

    if (!Image->Base)
    {
        RtlInitUnicodeString(&Name, Image->Name);
        KeAcquireSpinLock(&PsLoadedModuleSpinLock, &OldIrql);
        for (Entry = PsLoadedModuleList.Flink; Entry != &PsLoadedModuleList; Entry = Entry->Flink)
        {
            LdrEntry = CONTAINING_RECORD(Entry, LDR_DATA_TABLE_ENTRY, InLoadOrderLinks);
            if (!(LdrEntry->Flags & LDRP_LOAD_IN_PROGRESS) &&
                !MI_IS_PHYSICAL_ADDRESS(LdrEntry->DllBase) &&
                RtlEqualUnicodeString(&LdrEntry->BaseDllName, &Name, TRUE))
            {
                Image->Base = LdrEntry->DllBase;
                Image->Pages = BYTES_TO_PAGES(LdrEntry->SizeOfImage);
                break;
            }
        }
        KeReleaseSpinLock(&PsLoadedModuleSpinLock, OldIrql);
        if (!Image->Base)
            return;
    }

    /* Write-protected once the first section and the last page are (an NT 4
       image never is: nothing to trim then) */
    FirstPte = MiAddressToPte(Image->Base);
    if (!FirstPte[1].u.Hard.Valid || FirstPte[1].u.Hard.Write ||
        !FirstPte[Image->Pages - 1].u.Hard.Valid || FirstPte[Image->Pages - 1].u.Hard.Write)
    {
        return;
    }

    MiSh4ScanTrimImage(Image);
    if (Image->Refused)
        return;

    OldIrql = MiAcquirePfnLock();
    for (i = 0, PointerPte = FirstPte; i < Image->Pages; i++, PointerPte++)
    {
        if (PointerPte->u.Hard.Valid && !PointerPte->u.Hard.Write)
            MI_MAKE_SOFTWARE_PTE(&MI_PFN_ELEMENT(PFN_FROM_PTE(PointerPte))->OriginalPte,
                                 MM_EXECUTE_READ);
    }
    MiReleasePfnLock(OldIrql);

    Image->Ready = TRUE;
}

/*
 * The read-only pages of the images. System working set lock held.
 */
static
VOID
MiSh4TrimImagePages(
    _Inout_ PMI_SH4_TRIM_STATE State)
{
    PMI_SH4_TRIM_IMAGE Image;
    PMMPTE PointerPte;
    PMMPDE PointerPde;
    PVOID Va;
    ULONG i, k;
    BOOLEAN Changed;
    KIRQL OldIrql;

    for (Image = MiSh4TrimImages; Image < &MiSh4TrimImages[RTL_NUMBER_OF(MiSh4TrimImages)]; Image++)
    {
        if (Image->Refused)
            continue;
        if (!Image->Ready)
        {
            MiSh4SetupTrimImage(Image);
            if (!Image->Ready)
                continue;
        }

        State->ImagePages += Image->Pages;

        /* A page table at a time, under the PFN lock */
        i = 0;
        while (i < Image->Pages)
        {
            Changed = FALSE;
            OldIrql = MiAcquirePfnLock();
            do
            {
                Va = (PVOID)((ULONG_PTR)Image->Base + i * PAGE_SIZE);
                PointerPde = MiAddressToPde(Va);
                PointerPte = MiAddressToPte(Va);
                if (PointerPde->u.Hard.Valid &&
                    PointerPte->u.Hard.Valid &&
                    !PointerPte->u.Hard.Write)
                {
                    for (k = 0; k < Image->KeepCount; k++)
                    {
                        if (Image->Keep[k] == i)
                            break;
                    }
                    if ((k == Image->KeepCount) &&
                        MiSh4TrimPte(PointerPte, PFN_FROM_PTE(PointerPde), MM_EXECUTE_READ, State))
                    {
                        Changed = TRUE;
                    }
                }
                i++;
            } while ((i < Image->Pages) && !MiIsPteOnPdeBoundary(MiAddressToPte((PVOID)((ULONG_PTR)Image->Base + i * PAGE_SIZE))));

            if (Changed)
                KeFlushProcessTb();
            MiReleasePfnLock(OldIrql);
        }
    }
}

/*
 * The system pages: the registry hives and the read-only pages of the
 * images. The system working set lock keeps the faults on them and
 * MiDeleteSystemPageableVm out meanwhile.
 */
static
VOID
MiSh4TrimSystem(
    _Inout_ PMI_SH4_TRIM_STATE State)
{
    PETHREAD Thread = PsGetCurrentThread();

    /* Never wait for the system working set: its owner may be waiting for
       the balancer */
    KeEnterGuardedRegion();
    if (!ExTryToAcquirePushLockExclusive(&MmSystemCacheWs.WorkingSetMutex))
    {
        KeLeaveGuardedRegion();
        return;
    }
    Thread->OwnsSystemWorkingSetExclusive = TRUE;

    MiSh4TrimPagedPool(State);
    MiSh4TrimImagePages(State);

    MiUnlockWorkingSet(Thread, &MmSystemCacheWs);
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
    static ULONG ReportPasses, ReportTrimmed, ReportClean, ReportAged, ReportSystem, ReportPool;
    static ULONG ReportImage, ReportImagePages;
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

    /* The registry hives and the driver code first: most of them is never
       looked at again */
    MiSh4TrimSystem(&State);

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
    ReportSystem += State.TrimmedSystem;
    ReportImage += State.TrimmedImage;
    if (State.PoolPages)
        ReportPool = State.PoolPages;
    if (State.ImagePages)
        ReportImagePages = State.ImagePages;

    if (ReportTrimmed && (++ReportPasses >= MI_SH4_TRIM_REPORT_PASSES))
    {
        DPRINT1("Mm colors: %lu user and %lu kernel pages mapped uncached for their color\n",
                MiSh4ColorMismatches[0], MiSh4ColorMismatches[1]);
        DPRINT1("Mm trim: %lu pages trimmed (%lu clean, %lu registry of %lu KB, %lu driver of %lu KB), "
                "%lu aged in %lu passes; total trimmed %lu, transition faults %lu, modified list %lu KB, "
                "available %lu KB\n",
                ReportTrimmed, ReportClean, ReportSystem, ReportPool * (PAGE_SIZE / 1024),
                ReportImage, ReportImagePages * (PAGE_SIZE / 1024),
                ReportAged, ReportPasses, MiSh4TrimmedPages,
                KeGetCurrentPrcb()->MmTransitionCount,
                (ULONG)(MmModifiedPageListHead.Total * (PAGE_SIZE / 1024)),
                (ULONG)(MmAvailablePages * (PAGE_SIZE / 1024)));
        ReportPasses = ReportTrimmed = ReportClean = ReportAged = ReportSystem = ReportImage = 0;
    }
}
