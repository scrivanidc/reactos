/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     ARM3 memory manager initialization and cache coherency for SH-4
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Follows mm/ARM3/i386/init.c with the SH-4 system space layout of
 * sh4/mm.h: the system PTEs, the PFN database and the initial nonpaged pool
 * share 0xD8000000-0xDFBE0000 with the nonpaged pool expansion.
 *
 * Cache coherency. The 16 KB operand cache is indexed with virtual address
 * bits 13:5 and tagged with physical addresses, so two mappings of a page
 * share their cache lines only if they agree on address bits 13:12, the
 * cache color. P1 (and so the TLB-miss handler) uses the physical color.
 *   - Page tables are always accessed uncached: every PDE (which maps a
 *     page table into the self map) is written with Cached = 0, and the
 *     TLB-miss handler reads them through P2.
 *   - Any other mapping whose color differs from its page's color is made
 *     uncached, after the lines of the page's own color are written back
 *     and invalidated (MiSh4PrepareValidPte). The page allocator is asked
 *     for the right color where the address is known, so this stays rare.
 *   - The instruction cache is not coherent with the operand cache: a user
 *     page is written back and the instruction cache invalidated whenever
 *     it is mapped or its protection changes (MiSh4PrepareValidPte).
 */

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

#define MODULE_INVOLVED_IN_ARM3
#include <mm/ARM3/miarm.h>

/* System PTE space at the bottom of the system region (8192 PTEs) */
#define MI_SH4_SYSTEM_PTE_START     0xD8000000
#define MI_SH4_SYSTEM_PTE_SIZE      (32 * _1MB)

/* The initial nonpaged pool of a 16 MB machine */
#define MI_SH4_INITIAL_NONPAGED_POOL_SIZE   (512 * 1024)

/* GLOBALS *******************************************************************/

/* Template PTEs and PDEs for kernel pages. PDEs map the page tables into
   the self map, which must stay uncached (see above). */
MMPTE ValidKernelPde = {{PTE_VALID|PTE_READWRITE|PTE_DIRTY|PTE_ACCESSED|PTE_GLOBAL}};
MMPTE ValidKernelPte = {{PTE_VALID|PTE_READWRITE|PTE_DIRTY|PTE_ACCESSED|PTE_ENABLE_CACHE|PTE_GLOBAL}};

/* The same, but for per-process pages */
MMPTE ValidKernelPdeLocal = {{PTE_VALID|PTE_READWRITE|PTE_DIRTY|PTE_ACCESSED}};
MMPTE ValidKernelPteLocal = {{PTE_VALID|PTE_READWRITE|PTE_DIRTY|PTE_ACCESSED|PTE_ENABLE_CACHE}};

/* Template PDE for a demand-zero page */
MMPDE DemandZeroPde  = {{MM_READWRITE << MM_PTE_SOFTWARE_PROTECTION_BITS}};
MMPTE DemandZeroPte  = {{MM_READWRITE << MM_PTE_SOFTWARE_PROTECTION_BITS}};

/* Template PTE for prototype page */
MMPTE PrototypePte = {{(MM_READWRITE << MM_PTE_SOFTWARE_PROTECTION_BITS) |
                      PTE_PROTOTYPE | (MI_PTE_LOOKUP_NEEDED << PAGE_SHIFT)}};

/* Template PTE for decommited page */
MMPTE MmDecommittedPte = {{MM_DECOMMIT << MM_PTE_SOFTWARE_PROTECTION_BITS}};

/* Mappings made uncached because of a cache color mismatch */
ULONG MiSh4ColorMismatches;

/* CACHE COHERENCY ***********************************************************/

/*
 * Called by MI_WRITE_VALID_PTE, MI_UPDATE_VALID_PTE and MI_WRITE_VALID_PDE
 * before a valid PTE is written.
 */
VOID
NTAPI
MiSh4PrepareValidPte(
    _In_ PMMPTE PointerPte,
    _Inout_ PMMPTE TempPte)
{
    PFN_NUMBER PageFrameIndex = TempPte->u.Hard.PageFrameNumber;
    PVOID Address;
    BOOLEAN UserPage, Mismatch;

    /* PDEs: the page tables they map are accessed uncached. Drop any line
       left in the cache (by zeroing the page) before it can be written back
       over the entries. */
    if (((ULONG_PTR)PointerPte >= PDE_BASE) && ((ULONG_PTR)PointerPte <= PDE_TOP))
    {
        KiSh4FlushDcacheRange((PVOID)SH4_P1(PageFrameIndex << PAGE_SHIFT),
                              PAGE_SIZE,
                              TRUE,
                              TRUE);
        TempPte->u.Hard.Cached = 0;
        return;
    }

    /* Only self-mapped PTEs tell which address they map */
    if (((ULONG_PTR)PointerPte < PTE_BASE) || ((ULONG_PTR)PointerPte > PTE_TOP))
        return;

    Address = MiPteToAddress(PointerPte);
    UserPage = (Address <= MM_HIGHEST_USER_ADDRESS);
    Mismatch = TempPte->u.Hard.Cached &&
               (MI_SH4_CACHE_COLOR(Address) != (PageFrameIndex & (MI_SH4_CACHE_COLORS - 1)));

    /*
     * A color mismatch: write back and drop the lines of the page's own
     * color, then map it uncached so no line of the other color can go
     * stale.
     * A user page may hold code that the CPU wrote: an image page that the
     * kernel read or copied, or relocated by ntdll through a writable view
     * (the protection change comes here too). The instruction cache fetches
     * from memory and may hold instructions of the page's earlier contents:
     * write the data back and drop them.
     */
    if (Mismatch || UserPage)
    {
        KiSh4FlushDcacheRange((PVOID)SH4_P1(PageFrameIndex << PAGE_SHIFT),
                              PAGE_SIZE,
                              TRUE,
                              Mismatch);
    }

    if (Mismatch)
    {
        TempPte->u.Hard.Cached = 0;
        MiSh4ColorMismatches++;
    }

    if (UserPage)
        KiSh4InvalidateIcache();
}

/* PRIVATE FUNCTIONS *********************************************************/

CODE_SEG("INIT")
VOID
NTAPI
MiInitializeSessionSpaceLayout(VOID)
{
    /* Set the size of session view, pool, and image */
    MmSessionSize = MI_SESSION_SIZE;
    MmSessionViewSize = MI_SESSION_VIEW_SIZE;
    MmSessionPoolSize = MI_SESSION_POOL_SIZE;
    MmSessionImageSize = MI_SESSION_IMAGE_SIZE;

    /* Set the size of system view */
    MmSystemViewSize = MI_SYSTEM_VIEW_SIZE;

    /* Session space starts at its fixed place in P3 */
    MiSessionImageEnd = (PVOID)((ULONG_PTR)MI_SESSION_SPACE_START + MmSessionSize);

    /* This is where we will load Win32k.sys and the video driver */
    MiSessionImageStart = (PVOID)((ULONG_PTR)MiSessionImageEnd -
                                  MmSessionImageSize);

    /* So the view starts right below the session working set (itself below
       the image area) */
    MiSessionViewStart = (PVOID)((ULONG_PTR)MiSessionImageEnd -
                                 MmSessionImageSize -
                                 MI_SESSION_WORKING_SET_SIZE -
                                 MmSessionViewSize);

    /* Session pool follows */
    MiSessionPoolEnd = MiSessionViewStart;
    MiSessionPoolStart = (PVOID)((ULONG_PTR)MiSessionPoolEnd -
                                 MmSessionPoolSize);

    /* And it all begins here */
    MmSessionBase = MiSessionPoolStart;
    ASSERT(MmSessionBase == MI_SESSION_SPACE_START);

    /* Session space ends wherever image session space ends */
    MiSessionSpaceEnd = MiSessionImageEnd;
    ASSERT((ULONG_PTR)MiSessionSpaceEnd <= (ULONG_PTR)MI_PAGED_POOL_START);

    /* System view space ends at session space */
    MiSystemViewStart = (PVOID)((ULONG_PTR)MmSessionBase -
                                MmSystemViewSize);

    /* Compute the PTE addresses for all the addresses we carved out */
    MiSessionImagePteStart = MiAddressToPte(MiSessionImageStart);
    MiSessionImagePteEnd = MiAddressToPte(MiSessionImageEnd);
    MiSessionBasePte = MiAddressToPte(MmSessionBase);
    MiSessionSpaceWs = (PVOID)((ULONG_PTR)MiSessionViewStart + MmSessionViewSize);
    MiSessionLastPte = MiAddressToPte(MiSessionSpaceEnd);

    /* Initialize session space */
    MmSessionSpace = (PMM_SESSION_SPACE)((ULONG_PTR)MmSessionBase +
                                         MmSessionSize -
                                         MmSessionImageSize -
                                         MM_ALLOCATION_GRANULARITY);
}

CODE_SEG("INIT")
VOID
NTAPI
MiComputeNonPagedPoolVa(IN ULONG FreePages)
{
    PFN_NUMBER PoolPages;

    /* A Dreamcast has 16 MB: start with a 512 KB pool unless told
       otherwise (it grows on demand) */
    if (!MmSizeOfNonPagedPoolInBytes)
        MmSizeOfNonPagedPoolInBytes = MI_SH4_INITIAL_NONPAGED_POOL_SIZE;

    /* Hyperspace ends here */
    MmHyperSpaceEnd = (PVOID)((ULONG_PTR)MmSystemCacheWorkingSetList - 1);

    /* Check if the user gave a ridicuously large nonpaged pool RAM size */
    if ((MmSizeOfNonPagedPoolInBytes >> PAGE_SHIFT) > (FreePages * 7 / 8))
        MmSizeOfNonPagedPoolInBytes = MmMinimumNonPagedPoolSize;

    /* Check if the setting was too low */
    if (MmSizeOfNonPagedPoolInBytes < MmMinimumNonPagedPoolSize)
        MmSizeOfNonPagedPoolInBytes = MmMinimumNonPagedPoolSize;

    /* Check if the setting was too high */
    if (MmSizeOfNonPagedPoolInBytes > MI_MAX_INIT_NONPAGED_POOL_SIZE)
        MmSizeOfNonPagedPoolInBytes = MI_MAX_INIT_NONPAGED_POOL_SIZE;

    /* Page-align the nonpaged pool size */
    MmSizeOfNonPagedPoolInBytes &= ~(PAGE_SIZE - 1);

    /* Now, check if there was a registry size for the maximum size */
    if (!MmMaximumNonPagedPoolInBytes)
    {
        /* Start with the default (1MB), add 400KB for each MB above 4 */
        MmMaximumNonPagedPoolInBytes = MmDefaultMaximumNonPagedPool;
        if (FreePages > 1024)
        {
            MmMaximumNonPagedPoolInBytes += (FreePages - 1024) / 256 *
                                            MmMaxAdditionNonPagedPoolPerMb;
        }
    }

    /* Make sure there's at least 16 pages available for expansion */
    PoolPages = MmSizeOfNonPagedPoolInBytes + (PAGE_SIZE * 16);
    if (MmMaximumNonPagedPoolInBytes < PoolPages)
        MmMaximumNonPagedPoolInBytes = PoolPages;

    /* Make sure it doesn't get too big */
    if (MmMaximumNonPagedPoolInBytes > MI_MAX_NONPAGED_POOL_SIZE)
        MmMaximumNonPagedPoolInBytes = MI_MAX_NONPAGED_POOL_SIZE;
}

/* Allocate and clear the page tables covering a system address range */
CODE_SEG("INIT")
static
VOID
MiSh4CreateSystemPageTables(
    _In_ PVOID StartAddress,
    _In_ PVOID EndAddress)
{
    PMMPDE StartPde = MiAddressToPde(StartAddress);
    PMMPDE EndPde = MiAddressToPde(EndAddress);
    MMPDE TempPde = ValidKernelPde;

    while (StartPde <= EndPde)
    {
        if (!StartPde->u.Hard.Valid)
        {
            TempPde.u.Hard.PageFrameNumber = MxGetNextPage(1);
            MI_WRITE_VALID_PDE(StartPde, TempPde);
            RtlZeroMemory(MiPdeToPte(StartPde), PAGE_SIZE);
        }
        StartPde++;
    }
}

/* Skip free pages until the next one has the cache color of Address */
CODE_SEG("INIT")
static
VOID
MiSh4AlignFreePageColor(
    _In_ PVOID Address)
{
    while ((MxFreeDescriptor->BasePage & (MI_SH4_CACHE_COLORS - 1)) !=
           MI_SH4_CACHE_COLOR(Address))
    {
        MxGetNextPage(1);
    }
}

CODE_SEG("INIT")
NTSTATUS
NTAPI
MiInitMachineDependent(IN PLOADER_PARAMETER_BLOCK LoaderBlock)
{
    PFN_NUMBER PageFrameIndex;
    PMMPTE StartPde, EndPde, PointerPte, LastPte;
    MMPTE TempPde, TempPte;
    PVOID NonPagedPoolExpansionVa;
    KIRQL OldIrql;
    PMMPFN Pfn1;
    ULONG Flags;

    /* Templates are ready */
    TempPte = ValidKernelPte;
    TempPde = ValidKernelPde;

    /* Set the page directory of the system process */
    PointerPte = MiAddressToPde(PDE_BASE);
    PageFrameIndex = PFN_FROM_PTE(PointerPte) << PAGE_SHIFT;
    PsGetCurrentProcess()->Pcb.DirectoryTableBase[0] = PageFrameIndex;

    /* Blow away user-mode */
    StartPde = MiAddressToPde(0);
    EndPde = MiAddressToPde(KSEG0_BASE);
    RtlZeroMemory(StartPde, (EndPde - StartPde) * sizeof(MMPTE));

    /* Compute non paged pool limits and size */
    MiComputeNonPagedPoolVa(MiNumberOfFreePages);

    /* The nonpaged pool expansion VA region ends the system space */
    NonPagedPoolExpansionVa = (PVOID)PAGE_ALIGN((ULONG_PTR)MmNonPagedPoolEnd -
                                                MmMaximumNonPagedPoolInBytes +
                                                MmSizeOfNonPagedPoolInBytes);

    /* System PTEs first, then the PFN database and the initial pool */
    MmSystemPteSpaceStart = (PVOID)MI_SH4_SYSTEM_PTE_START;
    MmNumberOfSystemPtes = (MI_SH4_SYSTEM_PTE_SIZE >> PAGE_SHIFT) - 1;
    MmNonPagedSystemStart = MmSystemPteSpaceStart;
    MmPfnDatabase = (PVOID)(MI_SH4_SYSTEM_PTE_START + MI_SH4_SYSTEM_PTE_SIZE);
    ASSERT(((ULONG_PTR)MmPfnDatabase & (PDE_MAPPED_VA - 1)) == 0);
    MmNonPagedPoolStart = (PVOID)((ULONG_PTR)MmPfnDatabase +
                                  (MxPfnAllocation << PAGE_SHIFT));
    ASSERT((ULONG_PTR)MmNonPagedPoolStart + MmSizeOfNonPagedPoolInBytes <=
           (ULONG_PTR)NonPagedPoolExpansionVa);
    DPRINT("NP Pool has been tuned to: %lu bytes and %lu bytes\n",
           MmSizeOfNonPagedPoolInBytes, MmMaximumNonPagedPoolInBytes);

    /* Convert nonpaged pool size from bytes to pages */
    MmMaximumNonPagedPoolInPages = MmMaximumNonPagedPoolInBytes >> PAGE_SHIFT;

    /* Page tables for the system PTEs, the pool expansion, the PFN database
       and the initial nonpaged pool */
    MiSh4CreateSystemPageTables(MmSystemPteSpaceStart,
                                (PVOID)((ULONG_PTR)MmSystemPteSpaceStart +
                                        ((MmNumberOfSystemPtes + 1) * PAGE_SIZE) - 1));
    MiSh4CreateSystemPageTables(NonPagedPoolExpansionVa,
                                (PVOID)((ULONG_PTR)MmNonPagedPoolEnd - 1));
    MiSh4CreateSystemPageTables(MmPfnDatabase,
                                (PVOID)((ULONG_PTR)MmNonPagedPoolStart +
                                        MmSizeOfNonPagedPoolInBytes - 1));

    MmSubsectionBase = (ULONG_PTR)MmNonPagedPoolStart;

    /* Now remember where the expansion starts */
    MmNonPagedPoolExpansionStart = NonPagedPoolExpansionVa;

    /* Map the initial nonpaged pool on physically contiguous pages of the
       same cache colors as their addresses */
    MiSh4AlignFreePageColor(MmNonPagedPoolStart);
    PageFrameIndex = MxGetNextPage(MmSizeOfNonPagedPoolInBytes >> PAGE_SHIFT);
    DPRINT("NP PA PFN begins at: %lx\n", PageFrameIndex);
    PointerPte = MiAddressToPte(MmNonPagedPoolStart);
    LastPte = MiAddressToPte((PVOID)((ULONG_PTR)MmNonPagedPoolStart +
                                     MmSizeOfNonPagedPoolInBytes - 1));
    while (PointerPte <= LastPte)
    {
        TempPte.u.Hard.PageFrameNumber = PageFrameIndex++;
        MI_WRITE_VALID_PTE(PointerPte++, TempPte);
    }

    /* Now go ahead and initialize the nonpaged pool */
    MiInitializeNonPagedPool();
    MiInitializeNonPagedPoolThresholds();

    /* Map the PFN database pages: MiMapPfnDatabase takes consecutive free
       pages, so matching the first color matches them all */
    MiSh4AlignFreePageColor(PAGE_ALIGN(&MmPfnDatabase[MmLowestPhysicalPage]));
    MiMapPfnDatabase(LoaderBlock);

    /* Initialize the color tables */
    MiInitializeColorTables();

    /* Build the PFN Database */
    MiInitializePfnDatabase(LoaderBlock);
    MmInitializeBalancer(MmAvailablePages, 0);

    /* Reset the descriptor back so we can create the correct memory blocks */
    *MxFreeDescriptor = MxOldFreeDescriptor;

    /* Initialize the nonpaged pool */
    InitializePool(NonPagedPool, 0);

    /* Create the system PTE space */
    PointerPte = MiAddressToPte(MmSystemPteSpaceStart);
    MiInitializeSystemPtes(PointerPte, MmNumberOfSystemPtes, SystemPteSpace);

    /* Get the PDE For hyperspace */
    StartPde = MiAddressToPde(HYPER_SPACE);

    /* Lock PFN database */
    OldIrql = MiAcquirePfnLock();

    /* Allocate a page for hyperspace and create it */
    MI_SET_USAGE(MI_USAGE_PAGE_TABLE);
    MI_SET_PROCESS2("Kernel");
    PageFrameIndex = MiRemoveAnyPage(0);
    TempPde = ValidKernelPdeLocal;
    TempPde.u.Hard.PageFrameNumber = PageFrameIndex;
    MI_WRITE_VALID_PTE(StartPde, TempPde);
    PsGetCurrentProcess()->Pcb.DirectoryTableBase[1] = PageFrameIndex << PAGE_SHIFT;

    /* Flush the TLB */
    KeFlushCurrentTb();

    /* Release the lock */
    MiReleasePfnLock(OldIrql);

    /* Zero out the page table now */
    PointerPte = MiAddressToPte(HYPER_SPACE);
    RtlZeroMemory(PointerPte, PAGE_SIZE);

    /* Setup the mapping PTEs */
    MmFirstReservedMappingPte = MiAddressToPte(MI_MAPPING_RANGE_START);
    MmLastReservedMappingPte = MiAddressToPte(MI_MAPPING_RANGE_END);
    MmFirstReservedMappingPte->u.Hard.PageFrameNumber = MI_HYPERSPACE_PTES;

    /* Set the working set address */
    MmWorkingSetList = (PVOID)MI_WORKING_SET_LIST;

    /* Reserve system PTEs for zeroing PTEs and clear them */
    MiFirstReservedZeroingPte = MiReserveSystemPtes(MI_ZERO_PTES + 1,
                                                    SystemPteSpace);
    RtlZeroMemory(MiFirstReservedZeroingPte, (MI_ZERO_PTES + 1) * sizeof(MMPTE));

    /* Set the counter to maximum to boot with */
    MiFirstReservedZeroingPte->u.Hard.PageFrameNumber = MI_ZERO_PTES;

    /* Lock PFN database */
    OldIrql = MiAcquirePfnLock();

    /* Reset the ref/share count so that MmInitializeProcessAddressSpace works */
    Pfn1 = MiGetPfnEntry(PFN_FROM_PTE(MiAddressToPde(PDE_BASE)));
    Pfn1->u2.ShareCount = 0;
    Pfn1->u3.e2.ReferenceCount = 0;

    /* Get a page for the working set list, of the color of its address */
    MI_SET_USAGE(MI_USAGE_PAGE_TABLE);
    MI_SET_PROCESS2("Kernel WS List");
    PageFrameIndex = MiRemoveAnyPage(MI_SH4_CACHE_COLOR(MmWorkingSetList));
    TempPte = ValidKernelPteLocal;
    TempPte.u.Hard.PageFrameNumber = PageFrameIndex;

    /* Map the working set list */
    PointerPte = MiAddressToPte(MmWorkingSetList);
    MI_WRITE_VALID_PTE(PointerPte, TempPte);

    /* Zero it out, and save the frame index */
    RtlZeroMemory(MiPteToAddress(PointerPte), PAGE_SIZE);
    PsGetCurrentProcess()->WorkingSetPage = PageFrameIndex;

    /* Release the lock */
    MiReleasePfnLock(OldIrql);

    /* Initialize the bogus address space */
    Flags = 0;
    MmInitializeProcessAddressSpace(PsGetCurrentProcess(), NULL, NULL, &Flags, NULL);

    /* Make sure the color lists are valid */
    StartPde = MiAddressToPde(MmFreePagesByColor[0]);
    ASSERT(StartPde->u.Hard.Valid == 1);
    PointerPte = MiAddressToPte(MmFreePagesByColor[0]);
    ASSERT(PointerPte->u.Hard.Valid == 1);
    LastPte = MiAddressToPte((ULONG_PTR)&MmFreePagesByColor[1][MmSecondaryColors] - 1);
    ASSERT(LastPte->u.Hard.Valid == 1);

    /* Loop the color list PTEs */
    while (PointerPte <= LastPte)
    {
        /* Get the PFN entry */
        Pfn1 = MiGetPfnEntry(PFN_FROM_PTE(PointerPte));
        if (!Pfn1->u3.e2.ReferenceCount)
        {
            /* Fill it out */
            Pfn1->u4.PteFrame = PFN_FROM_PTE(StartPde);
            Pfn1->PteAddress = PointerPte;
            Pfn1->u2.ShareCount++;
            Pfn1->u3.e2.ReferenceCount = 1;
            Pfn1->u3.e1.PageLocation = ActiveAndValid;
            Pfn1->u3.e1.CacheAttribute = MiCached;
        }

        /* Keep going */
        PointerPte++;
    }

    /* All done */
    return STATUS_SUCCESS;
}


/*
 * SH-4 bring-up: where the 16 MB go. Every physical page by list, and the
 * active ones by the virtual address their PTE maps (the PFN's PteAddress
 * in the self map). Pages without such a PTE are the P1 ones: kernel and
 * boot images, kernel stacks, loader data. The old memory manager's
 * consumer count (section and cache pages) is printed too; those pages are
 * also counted by address. NtQuerySystemInformation(SystemFullMemory-
 * Information) prints it.
 */
typedef enum _MI_SH4_CENSUS
{
    MiSh4User,
    MiSh4PageTables,
    MiSh4Hyperspace,
    MiSh4SystemCache,
    MiSh4SystemView,
    MiSh4Session,
    MiSh4PagedPool,
    MiSh4SystemPtes,
    MiSh4PfnDatabase,
    MiSh4NonPagedPool,
    MiSh4OtherMapped,
    MiSh4OldMm,
    MiSh4NoPte,
    MiSh4CensusMax
} MI_SH4_CENSUS;

static const PCSTR MiSh4CensusNames[MiSh4CensusMax] =
{
    "user", "page tables", "hyperspace", "system cache", "system views",
    "session", "paged pool", "system PTEs (drivers, mapped)", "PFN database",
    "nonpaged pool", "other mapped", "old memory manager (reverse mapped)",
    "P1 (kernel, stacks, loader)"
};

/* "Other mapped" pages by 1 MB region of the address they map */
#define MI_SH4_CENSUS_REGIONS   8

/* Page table pages by the page directory they belong to (their PteFrame),
   matched to the processes */
#define MI_SH4_CENSUS_DIRECTORIES   32

VOID NTAPI MiSh4StackCaches(OUT PULONG Small, OUT PULONG Large);
VOID NTAPI ExpSh4PoolCensus(IN ULONG Top);

/* Each process: its threads (those with a large, GUI stack) and its page
   tables; then all the kernel stacks, which live in P1 */
static
VOID
MiSh4CensusProcesses(
    _In_reads_(MI_SH4_CENSUS_DIRECTORIES) const ULONG *DirectoryFrame,
    _In_reads_(MI_SH4_CENSUS_DIRECTORIES) const ULONG *DirectoryCount)
{
    PEPROCESS Process;
    PETHREAD Thread;
    ULONG Small, Large, AllSmall = 0, AllLarge = 0, Directory, Tables, Matched = 0, All = 0;
    ULONG DeadSmall, DeadLarge, SmallKb, LargeKb, j;

    for (Process = PsGetNextProcess(NULL); Process; Process = PsGetNextProcess(Process))
    {
        Small = Large = 0;
        for (Thread = PsGetNextProcessThread(Process, NULL);
             Thread;
             Thread = PsGetNextProcessThread(Process, Thread))
        {
            if (Thread->Tcb.LargeStack)
                Large++;
            else
                Small++;
        }

        Directory = (ULONG)((Process->Pcb.DirectoryTableBase[0] & 0x1FFFFFFF) >> PAGE_SHIFT);
        Tables = 0;
        for (j = 0; j < MI_SH4_CENSUS_DIRECTORIES; j++)
        {
            if (DirectoryCount[j] && DirectoryFrame[j] == Directory)
                Tables = DirectoryCount[j];
        }
        Matched += Tables;

        DPRINT1("Memory:   process %4lu %-15.15s %2lu threads (%lu GUI), page tables %lu KB\n",
                HandleToUlong(Process->UniqueProcessId), (PCHAR)Process->ImageFileName,
                Small + Large, Large, Tables * 4);
        AllSmall += Small;
        AllLarge += Large;
    }

    for (j = 0; j < MI_SH4_CENSUS_DIRECTORIES; j++)
        All += DirectoryCount[j];
    if (All != Matched)
        DPRINT1("Memory:   page tables of no process found: %lu KB\n", (All - Matched) * 4);

    MiSh4StackCaches(&DeadSmall, &DeadLarge);
    SmallKb = KERNEL_STACK_SIZE / 1024;
    LargeKb = (ULONG)(MmLargeStackSize / 1024);
    DPRINT1("Memory:   kernel stacks: %lu small of %lu KB and %lu large of %lu KB in use, "
            "%lu small and %lu large kept for reuse: %lu KB\n",
            AllSmall, SmallKb, AllLarge, LargeKb, DeadSmall, DeadLarge,
            (AllSmall + DeadSmall) * SmallKb + (AllLarge + DeadLarge) * LargeKb);
}

VOID
NTAPI
MiSh4MemoryCensus(VOID)
{
    ULONG Counts[MiSh4CensusMax] = { 0 };
    ULONG RegionBase[MI_SH4_CENSUS_REGIONS] = { 0 }, RegionCount[MI_SH4_CENSUS_REGIONS] = { 0 };
    ULONG DirectoryFrame[MI_SH4_CENSUS_DIRECTORIES] = { 0 };
    ULONG DirectoryCount[MI_SH4_CENSUS_DIRECTORIES] = { 0 };
    ULONG Region, j;
    ULONG Free = 0, Zeroed = 0, Standby = 0, Modified = 0, OtherList = 0;
    PFN_NUMBER Page;
    PMMPFN Pfn;
    ULONG_PTR Address;
    MI_SH4_CENSUS Kind;
    KIRQL OldIrql;
    ULONG i;

    OldIrql = MiAcquirePfnLock();
    for (Page = 0; Page <= MmHighestPhysicalPage; Page++)
    {
        Pfn = MiGetPfnEntry(Page);
        if (!Pfn)
            continue;

        switch (Pfn->u3.e1.PageLocation)
        {
            case FreePageList: Free++; continue;
            case ZeroedPageList: Zeroed++; continue;
            case StandbyPageList: Standby++; continue;
            case ModifiedPageList: Modified++; continue;
            case ActiveAndValid: break;
            default: OtherList++; continue;
        }

        /* Pages of the old memory manager (sections, cache) have reverse
           mappings instead of a PTE address */
        if (MmGetRmapListHeadPage(Page))
        {
            Counts[MiSh4OldMm]++;
            continue;
        }

        if (((ULONG_PTR)Pfn->PteAddress < PTE_BASE) || ((ULONG_PTR)Pfn->PteAddress > PTE_TOP))
        {
            Counts[MiSh4NoPte]++;
            continue;
        }

        Address = (ULONG_PTR)MiPteToAddress(Pfn->PteAddress);
        if (Address < (ULONG_PTR)MmSystemRangeStart)
            Kind = MiSh4User;
        else if (Address >= 0xC0000000UL && Address < 0xC0400000UL)
            Kind = MiSh4PageTables;
        else if (Address >= 0xC0400000UL && Address < 0xC0800000UL)
            Kind = MiSh4Hyperspace;
        else if (Address >= 0xC1000000UL && Address < 0xC8000000UL)
            Kind = MiSh4SystemCache;
        else if (Address >= 0xC8000000UL && Address < 0xC9000000UL)
            Kind = MiSh4SystemView;
        else if (Address >= 0xC9000000UL && Address < 0xCB400000UL)
            Kind = MiSh4Session;
        else if (Address >= (ULONG_PTR)MmPagedPoolStart && Address <= (ULONG_PTR)MmPagedPoolEnd)
            Kind = MiSh4PagedPool;
        else if (Address >= 0xD8000000UL && Address < 0xDA000000UL)
            Kind = MiSh4SystemPtes;
        else if (Address >= 0xDA000000UL && Address < (ULONG_PTR)MmNonPagedPoolStart)
            Kind = MiSh4PfnDatabase;
        else if (Address >= (ULONG_PTR)MmNonPagedPoolStart && Address < 0xE0000000UL)
            Kind = MiSh4NonPagedPool;
        else
            Kind = MiSh4OtherMapped;
        Counts[Kind]++;

        if (Kind == MiSh4PageTables)
        {
            for (j = 0; j < MI_SH4_CENSUS_DIRECTORIES; j++)
            {
                if (!DirectoryCount[j] || (DirectoryFrame[j] == Pfn->u4.PteFrame))
                {
                    DirectoryFrame[j] = (ULONG)Pfn->u4.PteFrame;
                    DirectoryCount[j]++;
                    break;
                }
            }
        }

        if (Kind == MiSh4OtherMapped)
        {
            Region = (ULONG)(Address >> 20);
            for (j = 0; j < MI_SH4_CENSUS_REGIONS; j++)
            {
                if (!RegionCount[j] || (RegionBase[j] == Region))
                {
                    RegionBase[j] = Region;
                    RegionCount[j]++;
                    break;
                }
            }
        }
    }
    MiReleasePfnLock(OldIrql);

    DPRINT1("Memory: %lu KB available (free %lu, zeroed %lu, standby %lu KB), modified %lu KB, other lists %lu KB\n",
            MmAvailablePages * 4, Free * 4, Zeroed * 4, Standby * 4, Modified * 4, OtherList * 4);
    for (i = 0; i < MiSh4CensusMax; i++)
    {
        if (Counts[i])
            DPRINT1("Memory:   %5lu KB %s\n", Counts[i] * 4, MiSh4CensusNames[i]);
    }
    DPRINT1("Memory:   (old memory manager: %lu KB of section and cache pages)\n",
            MiMemoryConsumers[MC_USER].PagesUsed * 4);
    for (j = 0; j < MI_SH4_CENSUS_REGIONS; j++)
    {
        if (RegionCount[j])
            DPRINT1("Memory:   other mapped at %08lx: %lu KB\n", RegionBase[j] << 20, RegionCount[j] * 4);
    }

    /* At passive level (the caller is NtQuerySystemInformation) */
    MiSh4CensusProcesses(DirectoryFrame, DirectoryCount);
    ExpSh4PoolCensus(10);
}

/* EOF */
