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

/* Mappings made uncached because of a cache color mismatch: user, kernel */
ULONG MiSh4ColorMismatches[2];

/* See MI_SH4_SET_NEXT_COLOR */
volatile LONG MiSh4NextPageColor = -1;

/* Diagnostic: who makes kernel mappings uncached for their color, and who
   gets pages of another color than asked (the most frequent callers, by
   return address; a replaced entry keeps its count, an upper bound) */
typedef struct _MI_SH4_CALLER
{
    PVOID Caller;
    ULONG Count;
} MI_SH4_CALLER;

#define MI_SH4_CALLERS 8
static MI_SH4_CALLER MiSh4MismatchCallers[MI_SH4_CALLERS];
static MI_SH4_CALLER MiSh4ColorMissCallers[MI_SH4_CALLERS];
static ULONG MiSh4ColorMisses;

/* The system RAM is area 3 (0x0C000000-0x0FFFFFFF, with its mirrors):
   every other physical page is device memory */
#define MI_SH4_RAM_FIRST_PFN    (0x0C000000UL >> PAGE_SHIFT)
#define MI_SH4_RAM_END_PFN      (0x10000000UL >> PAGE_SHIFT)

/* CACHE COHERENCY ***********************************************************/

static
VOID
MiSh4CountCaller(
    _Inout_ MI_SH4_CALLER *Table,
    _In_ PVOID Caller)
{
    ULONG i, Low = 0;

    for (i = 0; i < MI_SH4_CALLERS; i++)
    {
        if (Table[i].Caller == Caller)
        {
            Table[i].Count++;
            return;
        }
        if (Table[i].Count < Table[Low].Count)
            Low = i;
    }
    Table[Low].Caller = Caller;
    Table[Low].Count++;
}

VOID
NTAPI
MiSh4NoteColorMiss(
    _In_ PVOID Caller)
{
    MiSh4ColorMisses++;
    MiSh4CountCaller(MiSh4ColorMissCallers, Caller);
}

static
VOID
MiSh4PrintCallers(
    _In_ PCSTR What,
    _In_ const MI_SH4_CALLER *T)
{
    DbgPrint("Mm colors: %s by caller: %p %lu, %p %lu, %p %lu, %p %lu, %p %lu, %p %lu, %p %lu, %p %lu\n",
             What, T[0].Caller, T[0].Count, T[1].Caller, T[1].Count, T[2].Caller, T[2].Count,
             T[3].Caller, T[3].Count, T[4].Caller, T[4].Count, T[5].Caller, T[5].Count,
             T[6].Caller, T[6].Count, T[7].Caller, T[7].Count);
}

/* Called with the working set trim report */
VOID
NTAPI
MiSh4ReportColors(VOID)
{
    DbgPrint("Mm colors: %lu user and %lu kernel mappings made uncached for their color, "
             "%lu pages handed out in another color\n",
             MiSh4ColorMismatches[0], MiSh4ColorMismatches[1], MiSh4ColorMisses);
    MiSh4PrintCallers("uncached kernel mappings", MiSh4MismatchCallers);
    MiSh4PrintCallers("pages of another color", MiSh4ColorMissCallers);
}

/*
 * NumberOfPtes system PTEs, the first of which maps an address of cache
 * color Color: a buffer of pages of consecutive colors (a user buffer, the
 * pool) is then mapped cached all through, instead of uncached for three
 * mappings in four. Reserves three more and releases the ends.
 */
PMMPTE
NTAPI
MiSh4ReserveColoredSystemPtes(
    _In_ ULONG NumberOfPtes,
    _In_ ULONG Color)
{
    const ULONG Extra = MI_SH4_CACHE_COLORS - 1;
    PMMPTE First, PointerPte;
    ULONG Lead;

    First = MiReserveSystemPtes(NumberOfPtes + Extra, SystemPteSpace);
    if (!First)
        return MiReserveSystemPtes(NumberOfPtes, SystemPteSpace);

    Lead = (Color - MI_SH4_CACHE_COLOR(MiPteToAddress(First))) & Extra;
    PointerPte = First + Lead;
    if (Lead)
        MiReleaseSystemPtes(First, Lead, SystemPteSpace);
    if (Extra - Lead)
        MiReleaseSystemPtes(PointerPte + NumberOfPtes, Extra - Lead, SystemPteSpace);
    return PointerPte;
}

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
    BOOLEAN UserPage, Mismatch, Uncached;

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

        /* Diagnostic: a new page table of a user address is all zero (the
           page came from the zeroed list, or was zeroed). Report one that
           is not, where its page came from, and clear it. */
        if ((PointerPte <= (PMMPTE)MiHighestUserPde) && !PointerPte->u.Hard.Valid)
        {
            PULONG Entries = (PULONG)SH4_P2(PageFrameIndex << PAGE_SHIFT);
            ULONG i, Count = 0, First = 0, Lines = 0;
            ULONG Dirty[PAGE_SIZE / 32 / 32] = { 0 };

            for (i = 0; i < PAGE_SIZE / sizeof(ULONG); i++)
            {
                if (!Entries[i])
                    continue;
                if (!Count++)
                    First = i;
                /* Which 32-byte cache lines (8 entries each) hold them */
                if (!(Dirty[i / 256] & (1UL << ((i / 8) % 32))))
                {
                    Dirty[i / 256] |= 1UL << ((i / 8) % 32);
                    Lines++;
                }
            }
            if (Count)
            {
                DbgPrint("Mm: new page table %lx (PDE %p, from %p) not empty: %lu entries in %lu cache lines, entry %lx = %08lx\n",
                         PageFrameIndex, PointerPte, _ReturnAddress(), Count, Lines, First,
                         Entries[First]);
                DbgPrint("  lines (bit n of word w = line 32w+n): %08lx %08lx %08lx %08lx\n",
                         Dirty[0], Dirty[1], Dirty[2], Dirty[3]);
                MiSh4ReportPfn(PageFrameIndex);
                RtlZeroMemory(Entries, PAGE_SIZE);
            }
        }
        return;
    }

    /* Device memory asked for cached (a frame buffer) is mapped
       write-through: none of its data waits in the cache to be written
       back, and the color rules of RAM pages do not apply to it */
    if ((PageFrameIndex < MI_SH4_RAM_FIRST_PFN) || (PageFrameIndex >= MI_SH4_RAM_END_PFN))
    {
        if (TempPte->u.Hard.Cached)
            TempPte->u.Hard.WriteThrough = 1;
        return;
    }

    /* Only self-mapped PTEs tell which address they map */
    if (((ULONG_PTR)PointerPte < PTE_BASE) || ((ULONG_PTR)PointerPte > PTE_TOP))
        return;

    Address = MiPteToAddress(PointerPte);
    UserPage = (Address <= MM_HIGHEST_USER_ADDRESS);
    Uncached = !TempPte->u.Hard.Cached;
    Mismatch = !Uncached &&
               (MI_SH4_CACHE_COLOR(Address) != (PageFrameIndex & (MI_SH4_CACHE_COLORS - 1)));

    /*
     * A color mismatch: write back and drop the lines of the page's own
     * color, then map it uncached so no line of the other color can go
     * stale.
     * An uncached mapping: the same, for the lines the page may still have
     * from a cached mapping of its earlier use. The zero page thread maps
     * pages uncached to clear them; a dirty line left over would be written
     * back later over the zeros (seen in new page tables, whose mapping
     * writes the page's lines back first), or read in place of them by the
     * next cached mapping.
     * A user page may hold code that the CPU wrote: an image page that the
     * kernel read or copied, or relocated by ntdll through a writable view
     * (the protection change comes here too). The instruction cache fetches
     * from memory and may hold instructions of the page's earlier contents:
     * write the data back and drop them.
     */
    if (Mismatch || Uncached || UserPage)
    {
        KiSh4FlushDcacheRange((PVOID)SH4_P1(PageFrameIndex << PAGE_SHIFT),
                              PAGE_SIZE,
                              TRUE,
                              Mismatch || Uncached);
    }

    if (Mismatch)
    {
        TempPte->u.Hard.Cached = 0;
        MiSh4ColorMismatches[UserPage ? 0 : 1]++;
        if (!UserPage)
            MiSh4CountCaller(MiSh4MismatchCallers, _ReturnAddress());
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

/* The user page tables of each directory, by the 4 MB region they map
   (512 regions below 2 GB), and the page tables of system space */
#define MI_SH4_USER_TABLES  512
static ULONG MiSh4DirectoryRegions[MI_SH4_CENSUS_DIRECTORIES][MI_SH4_USER_TABLES / 32];
static ULONG MiSh4KernelTables;

/* P1 pages (no PTE) by what they are: contiguous allocations (kernel
   stacks are runs of 3 and 4 pages) by length, old memory manager pages
   that no PTE maps, and the others, a few of them in detail */
#define MI_SH4_P1_SAMPLES   8
typedef struct _MI_SH4_P1_SAMPLE
{
    ULONG Page;
    ULONG PteAddress;
    ULONG References;
    ULONG Shares;
    ULONG PteFrame;
} MI_SH4_P1_SAMPLE;
static ULONG MiSh4P1Runs[6], MiSh4P1RunPages, MiSh4P1Legacy, MiSh4P1Other, MiSh4P1SampleCount;
static MI_SH4_P1_SAMPLE MiSh4P1Sample[MI_SH4_P1_SAMPLES];
static ULONG MiSh4LegacyUnmapped;

/* Shared pages of ARM3 sections (prototype PTE, in paged pool) by the page
   of prototype PTEs they hang from */
#define MI_SH4_SHARED_GROUPS    16
typedef struct _MI_SH4_SHARED_GROUP
{
    ULONG Frame;
    ULONG Pages;
    PMMPTE Sample;
} MI_SH4_SHARED_GROUP;
static MI_SH4_SHARED_GROUP MiSh4Shared[MI_SH4_SHARED_GROUPS];
static ULONG MiSh4SharedPages, MiSh4SharedLost;

PVOID NTAPI ExpSh4FindPoolBlock(IN PVOID Address, OUT PULONG Tag, OUT PULONG Bytes);

VOID NTAPI MiSh4StackCaches(OUT PULONG Small, OUT PULONG Large);
ULONG NTAPI MiSh4StackUsed(IN PVOID StackBase, IN BOOLEAN GuiStack);
VOID NTAPI ExpSh4PoolCensus(IN ULONG Top);
extern BOOLEAN MiSh4StackWatermark;
extern LONG KiSh4CallbackStacks;

/* Under the PFN lock */
static
VOID
MiSh4CensusP1(
    _In_ PFN_NUMBER Page,
    _In_ PMMPFN Pfn)
{
    PMMPFN Next;
    ULONG Length;

    if (MI_IS_ROS_PFN(Pfn))
    {
        MiSh4P1Legacy++;
        return;
    }

    /* MiFindContiguousPages marks its pages so (the low bit, the deleted
       mark, is set already) */
    if ((ULONG_PTR)Pfn->PteAddress == (ULONG_PTR)0xBAADF00DBAADF00DULL)
    {
        MiSh4P1RunPages++;
        if (Pfn->u3.e1.StartOfAllocation)
        {
            Length = 1;
            Next = Pfn;
            while (!Next->u3.e1.EndOfAllocation && (Length < 64))
            {
                Next = MiGetPfnEntry(Page + Length);
                if (!Next)
                    break;
                Length++;
            }
            MiSh4P1Runs[(Length <= 4) ? (Length - 1) : (Length <= 8) ? 4 : 5]++;
        }
        return;
    }

    if (Pfn->u3.e1.PrototypePte)
    {
        MiSh4SharedPages++;
        for (Length = 0; Length < MI_SH4_SHARED_GROUPS; Length++)
        {
            if (!MiSh4Shared[Length].Pages || (MiSh4Shared[Length].Frame == Pfn->u4.PteFrame))
            {
                MiSh4Shared[Length].Frame = (ULONG)Pfn->u4.PteFrame;
                MiSh4Shared[Length].Sample = Pfn->PteAddress;
                MiSh4Shared[Length].Pages++;
                return;
            }
        }
        MiSh4SharedLost++;
        return;
    }

    MiSh4P1Other++;
    if (MiSh4P1SampleCount < MI_SH4_P1_SAMPLES)
    {
        MiSh4P1Sample[MiSh4P1SampleCount].Page = (ULONG)Page;
        MiSh4P1Sample[MiSh4P1SampleCount].PteAddress = (ULONG)(ULONG_PTR)Pfn->PteAddress;
        MiSh4P1Sample[MiSh4P1SampleCount].References = Pfn->u3.e2.ReferenceCount;
        MiSh4P1Sample[MiSh4P1SampleCount].Shares = (ULONG)Pfn->u2.ShareCount;
        MiSh4P1Sample[MiSh4P1SampleCount].PteFrame = (ULONG)Pfn->u4.PteFrame;
        MiSh4P1SampleCount++;
    }
}

/* The 4 MB regions with a page table, as the top three hex digits of
   their address */
static
VOID
MiSh4RegionList(
    _In_reads_(MI_SH4_USER_TABLES / 32) const ULONG *Bits,
    _Out_writes_(Size) PCHAR Buffer,
    _In_ ULONG Size)
{
    static const CHAR Hex[] = "0123456789abcdef";
    ULONG i, n = 0, Mb;

    for (i = 0; (i < MI_SH4_USER_TABLES) && (n + 5 < Size); i++)
    {
        if (!(Bits[i >> 5] & (1UL << (i & 31))))
            continue;
        Mb = i * 4;
        Buffer[n++] = Hex[(Mb >> 8) & 15];
        Buffer[n++] = Hex[(Mb >> 4) & 15];
        Buffer[n++] = Hex[Mb & 15];
        Buffer[n++] = ' ';
    }
    Buffer[n] = 0;
}

/* The ARM3 section each group of shared pages belongs to: the prototype
   PTEs lie in the section's SEGMENT (tag 'MmSt') */
static
VOID
MiSh4CensusShared(VOID)
{
    ULONG j, Tag, Bytes;
    PSEGMENT Segment;
    PCONTROL_AREA ControlArea;
    PEPROCESS Creator;

    DPRINT1("Memory:   shared pages of ARM3 sections (pagefile-backed): %lu KB, by page of prototype PTEs:\n",
            MiSh4SharedPages * 4);
    for (j = 0; j < MI_SH4_SHARED_GROUPS; j++)
    {
        if (!MiSh4Shared[j].Pages)
            break;
        Segment = ExpSh4FindPoolBlock(MiSh4Shared[j].Sample, &Tag, &Bytes);
        if (!Segment || ((Tag & 0x7FFFFFFF) != 'tSmM'))
        {
            DPRINT1("Memory:     %4lu KB, prototype PTE %p in pool block %p tag %08lx (%lu bytes)\n",
                    MiSh4Shared[j].Pages * 4, MiSh4Shared[j].Sample, Segment, Tag, Bytes);
            continue;
        }
        ControlArea = Segment->ControlArea;
        Creator = ControlArea->FilePointer ? NULL : Segment->u1.CreatingProcess;
        DPRINT1("Memory:     %4lu KB of a section of %lu KB (%lu committed), segment %p, %s %.15s, "
                "views %lu, section references %lu, user references %lu, system cache views %lu\n",
                MiSh4Shared[j].Pages * 4, Segment->TotalNumberOfPtes * 4, Segment->NumberOfCommittedPages * 4,
                Segment, ControlArea->FilePointer ? "file" : "created by",
                Creator ? (PCHAR)Creator->ImageFileName : "-",
                ControlArea->NumberOfMappedViews, ControlArea->NumberOfSectionReferences,
                ControlArea->NumberOfUserReferences, ControlArea->NumberOfSystemCacheViews);
    }
    if (MiSh4SharedLost)
        DPRINT1("Memory:     %lu KB in further groups\n", MiSh4SharedLost * 4);
}

/* The VADs of a process below 64 MB (stacks, heaps, the image, mapped
   files), to see why the low 4 MB regions have page tables */
#define MI_SH4_VAD_LIST_TOP     0x04000000UL
static ULONG MiSh4VadLines;
BOOLEAN MiSh4CensusVads = FALSE;

static
VOID
MiSh4CensusLowVads(
    _In_ PEPROCESS Process)
{
    PMMADDRESS_NODE Node;
    PMMVAD Vad;
    PMEMORY_AREA Area;
    PFILE_OBJECT File;

    if (Process->VmDeleted || (Process->AddressSpaceInitialized < 2) || (MiSh4VadLines > 400))
        return;

    MmLockAddressSpace(&Process->Vm);
    Node = (PMMADDRESS_NODE)Process->VadRoot.BalancedRoot.RightChild;
    if (Node)
    {
        while (Node->LeftChild)
            Node = Node->LeftChild;
    }
    for (; Node && ((Node->StartingVpn << PAGE_SHIFT) < MI_SH4_VAD_LIST_TOP); Node = MiGetNextNode(Node))
    {
        Vad = (PMMVAD)Node;
        MiSh4VadLines++;
        if (MI_IS_MEMORY_AREA_VAD(Vad))
        {
            Area = (PMEMORY_AREA)Vad;
            File = ((Area->Type == MEMORY_AREA_SECTION_VIEW) && Area->SectionData.Segment) ?
                   Area->SectionData.Segment->FileObject : NULL;
            if (File)
                DPRINT1("Memory:       %08lx-%08lx view of %wZ\n", Node->StartingVpn << PAGE_SHIFT,
                        (Node->EndingVpn << PAGE_SHIFT) | (PAGE_SIZE - 1), &File->FileName);
            else
                DPRINT1("Memory:       %08lx-%08lx old memory manager area, type %lu\n", Node->StartingVpn << PAGE_SHIFT,
                        (Node->EndingVpn << PAGE_SHIFT) | (PAGE_SIZE - 1), Area->Type);
        }
        else if (Vad->u.VadFlags.PrivateMemory)
        {
            DPRINT1("Memory:       %08lx-%08lx private, %lu KB committed\n", Node->StartingVpn << PAGE_SHIFT,
                    (Node->EndingVpn << PAGE_SHIFT) | (PAGE_SIZE - 1), (ULONG)Vad->u.VadFlags.CommitCharge * 4);
        }
        else
        {
            DPRINT1("Memory:       %08lx-%08lx view of an ARM3 section, segment %p\n", Node->StartingVpn << PAGE_SHIFT,
                    (Node->EndingVpn << PAGE_SHIFT) | (PAGE_SIZE - 1),
                    Vad->ControlArea ? Vad->ControlArea->Segment : NULL);
        }
    }
    MmUnlockAddressSpace(&Process->Vm);
}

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
    ULONG DeadSmall, DeadLarge, SmallKb, LargeKb, j, Slot;
    ULONG Used, MaxSmall, MaxLarge, DeepSmall = 0, DeepLarge = 0, Over8 = 0, Over10 = 0;
    ULONG DeepSmallTid = 0, DeepLargeTid = 0;
    PVOID DeepSmallStart = NULL, DeepLargeStart = NULL;
    CHAR Regions[4 * 64 + 1];

    for (Process = PsGetNextProcess(NULL); Process; Process = PsGetNextProcess(Process))
    {
        Small = Large = MaxSmall = MaxLarge = 0;
        for (Thread = PsGetNextProcessThread(Process, NULL);
             Thread;
             Thread = PsGetNextProcessThread(Process, Thread))
        {
            Used = MiSh4StackUsed(Thread->Tcb.StackBase, Thread->Tcb.LargeStack);
            if (Thread->Tcb.LargeStack)
            {
                Large++;
                MaxLarge = max(MaxLarge, Used);
                if (Used > DeepLarge)
                {
                    DeepLarge = Used;
                    DeepLargeTid = HandleToUlong(Thread->Cid.UniqueThread);
                    DeepLargeStart = Thread->Win32StartAddress ? Thread->Win32StartAddress : Thread->StartAddress;
                }
            }
            else
            {
                Small++;
                MaxSmall = max(MaxSmall, Used);
                if (Used > 8 * 1024)
                    Over8++;
                if (Used > 10 * 1024)
                    Over10++;
                if (Used > DeepSmall)
                {
                    DeepSmall = Used;
                    DeepSmallTid = HandleToUlong(Thread->Cid.UniqueThread);
                    DeepSmallStart = Thread->Win32StartAddress ? Thread->Win32StartAddress : Thread->StartAddress;
                }
            }
        }

        Directory = (ULONG)((Process->Pcb.DirectoryTableBase[0] & 0x1FFFFFFF) >> PAGE_SHIFT);
        Tables = 0;
        Slot = MI_SH4_CENSUS_DIRECTORIES;
        for (j = 0; j < MI_SH4_CENSUS_DIRECTORIES; j++)
        {
            if (DirectoryCount[j] && DirectoryFrame[j] == Directory)
            {
                Tables = DirectoryCount[j];
                Slot = j;
            }
        }
        Matched += Tables;

        DPRINT1("Memory:   process %4lu %-15.15s %2lu threads (%lu GUI), user page tables %lu KB, "
                "deepest stack %lu bytes small, %lu large\n",
                HandleToUlong(Process->UniqueProcessId), (PCHAR)Process->ImageFileName,
                Small + Large, Large, Tables * 4, MaxSmall, MaxLarge);
        if (Slot < MI_SH4_CENSUS_DIRECTORIES)
        {
            MiSh4RegionList(MiSh4DirectoryRegions[Slot], Regions, sizeof(Regions));
            DPRINT1("Memory:     4 MB regions with a page table (address >> 20): %s\n", Regions);
        }
        if (MiSh4CensusVads && (Process != PsInitialSystemProcess))
            MiSh4CensusLowVads(Process);
        AllSmall += Small;
        AllLarge += Large;
    }

    for (j = 0; j < MI_SH4_CENSUS_DIRECTORIES; j++)
        All += DirectoryCount[j];
    if (All != Matched)
        DPRINT1("Memory:   user page tables of no process found: %lu KB\n", (All - Matched) * 4);
    DPRINT1("Memory:   system space page tables and page directories: %lu KB\n", MiSh4KernelTables * 4);

    MiSh4StackCaches(&DeadSmall, &DeadLarge);
    SmallKb = KERNEL_STACK_SIZE / 1024;
    LargeKb = (ULONG)(MmLargeStackSize / 1024);
    DPRINT1("Memory:   kernel stacks: %lu small of %lu KB and %lu large of %lu KB in use, "
            "%ld large of callbacks, %lu small and %lu large kept for reuse: %lu KB\n",
            AllSmall, SmallKb, AllLarge, LargeKb, KiSh4CallbackStacks, DeadSmall, DeadLarge,
            (AllSmall + DeadSmall) * SmallKb + (AllLarge + DeadLarge + KiSh4CallbackStacks) * LargeKb);
    if (MiSh4StackWatermark)
    {
        DPRINT1("Memory:   deepest small stack %lu bytes (thread %lx, start %p), %lu over 8 KB, %lu over 10 KB; "
                "deepest large stack %lu bytes (thread %lx, start %p)\n",
                DeepSmall, DeepSmallTid, DeepSmallStart, Over8, Over10,
                DeepLarge, DeepLargeTid, DeepLargeStart);
    }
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

    RtlZeroMemory(MiSh4DirectoryRegions, sizeof(MiSh4DirectoryRegions));
    RtlZeroMemory(MiSh4P1Runs, sizeof(MiSh4P1Runs));
    MiSh4KernelTables = MiSh4P1RunPages = MiSh4P1Legacy = MiSh4P1Other = 0;
    MiSh4P1SampleCount = MiSh4LegacyUnmapped = 0;
    RtlZeroMemory(MiSh4Shared, sizeof(MiSh4Shared));
    MiSh4SharedPages = MiSh4SharedLost = MiSh4VadLines = 0;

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
        if (MI_IS_ROS_PFN(Pfn))
            MiSh4LegacyUnmapped++;

        if (((ULONG_PTR)Pfn->PteAddress < PTE_BASE) || ((ULONG_PTR)Pfn->PteAddress > PTE_TOP))
        {
            Counts[MiSh4NoPte]++;
            MiSh4CensusP1(Page, Pfn);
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
            /* A page table maps the 4 MB region of its index */
            ULONG Table = (ULONG)((Address - 0xC0000000UL) >> PAGE_SHIFT);

            if (Table >= MI_SH4_USER_TABLES)
            {
                MiSh4KernelTables++;
            }
            else
            {
                for (j = 0; j < MI_SH4_CENSUS_DIRECTORIES; j++)
                {
                    if (!DirectoryCount[j] || (DirectoryFrame[j] == Pfn->u4.PteFrame))
                    {
                        DirectoryFrame[j] = (ULONG)Pfn->u4.PteFrame;
                        DirectoryCount[j]++;
                        MiSh4DirectoryRegions[j][Table >> 5] |= 1UL << (Table & 31);
                        break;
                    }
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
    DPRINT1("Memory:   P1: %lu KB contiguous allocations (runs of 1/2/3/4/5-8/9+ pages: %lu/%lu/%lu/%lu/%lu/%lu), "
            "%lu KB old memory manager pages no PTE maps, %lu KB other\n",
            MiSh4P1RunPages * 4, MiSh4P1Runs[0], MiSh4P1Runs[1], MiSh4P1Runs[2], MiSh4P1Runs[3],
            MiSh4P1Runs[4], MiSh4P1Runs[5], MiSh4P1Legacy * 4, MiSh4P1Other * 4);
    for (j = 0; j < MiSh4P1SampleCount; j++)
    {
        DPRINT1("Memory:     P1 page %05lx: PTE address %08lx, references %lu, shares %lu, PTE frame %lx\n",
                MiSh4P1Sample[j].Page, MiSh4P1Sample[j].PteAddress, MiSh4P1Sample[j].References,
                MiSh4P1Sample[j].Shares, MiSh4P1Sample[j].PteFrame);
    }
    DPRINT1("Memory:   old memory manager pages no PTE maps (all, any address): %lu KB\n",
            MiSh4LegacyUnmapped * 4);
    MiSh4CensusShared();

    /* At passive level (the caller is NtQuerySystemInformation) */
    MiSh4CensusProcesses(DirectoryFrame, DirectoryCount);
    ExpSh4PoolCensus(10);
}

/* EOF */
