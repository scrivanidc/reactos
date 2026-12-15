/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Kernel internal memory management definitions for SH-4
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Paging follows i386 without PAE: two levels, 4 KB pages, page tables
 * self-mapped at 0xC0000000. The difference is where system space lives:
 *
 *   0x80000000-0x9FFFFFFF  P1: physical memory, cached, no TLB entries.
 *                          Kernel and boot driver images, PCR, PFN database.
 *   0xA0000000-0xBFFFFFFF  P2: physical memory, uncached (device memory).
 *   0xC0000000-0xDFFFFFFF  P3: translated system space (layout below).
 *   0xE0000000-0xFFFFFFFF  P4: on-chip registers, not usable.
 *
 *   0xC0000000 page tables (self map)       0xC9000000 session space
 *   0xC0400000 hyperspace                   0xD0000000 paged pool
 *   0xC0C00000 system cache working set     0xD8000000 system PTEs, PFN
 *   0xC1000000 system cache                            database, nonpaged pool
 *   0xC8000000 system view space            0xDFBFF000 debug mapping
 *                                           0xDFC00000 HAL
 *
 * See PORTING-SH4.md for the rationale.
 */

#pragma once

#define _MI_PAGING_LEVELS 2
#define _MI_HAS_NO_EXECUTE 0

/* Memory layout base addresses */
#define MI_USER_PROBE_ADDRESS                   (PVOID)0x7FFF0000
#define MI_DEFAULT_SYSTEM_RANGE_START           (PVOID)0x80000000
#define HYPER_SPACE                                    0xC0400000
#define HYPER_SPACE_END                                0xC07FFFFF
#define MI_SYSTEM_CACHE_WS_START                (PVOID)0xC0C00000
#define MI_SYSTEM_CACHE_START                   (PVOID)0xC1000000
#define MI_SYSTEM_CACHE_END                            0xC7FFFFFF
#define MI_SESSION_SPACE_START                  (PVOID)0xC9000000
#define MI_PAGED_POOL_START                     (PVOID)0xD0000000
#define MI_NONPAGED_POOL_END                    (PVOID)0xDFBE0000
#define MI_DEBUG_MAPPING                        (PVOID)0xDFBFF000
#define MI_HIGHEST_SYSTEM_ADDRESS               (PVOID)0xDFFFFFFF

/* Misc address definitions */
#define MM_HIGHEST_VAD_ADDRESS \
    (PVOID)((ULONG_PTR)MM_HIGHEST_USER_ADDRESS - (16 * PAGE_SIZE))
#define MI_MAPPING_RANGE_START              (ULONG)HYPER_SPACE
#define MI_MAPPING_RANGE_END                (MI_MAPPING_RANGE_START + \
                                                  MI_HYPERSPACE_PTES * PAGE_SIZE)
#define MI_DUMMY_PTE                        (PMMPTE)((ULONG_PTR)MI_MAPPING_RANGE_END + \
                                                  PAGE_SIZE)
#define MI_VAD_BITMAP                       (PMMPTE)((ULONG_PTR)MI_DUMMY_PTE + \
                                                  PAGE_SIZE)
#define MI_WORKING_SET_LIST                 (PMMPTE)((ULONG_PTR)MI_VAD_BITMAP + \
                                                  PAGE_SIZE)

/* Memory sizes, scaled for a 16 MB machine with a paging file */
#define MI_MIN_PAGES_FOR_NONPAGED_POOL_TUNING   ((255 * _1MB) >> PAGE_SHIFT)
#define MI_MIN_PAGES_FOR_SYSPTE_TUNING          ((19 * _1MB) >> PAGE_SHIFT)
#define MI_MIN_PAGES_FOR_SYSPTE_BOOST           ((32 * _1MB) >> PAGE_SHIFT)
#define MI_MIN_PAGES_FOR_SYSPTE_BOOST_BOOST     ((256 * _1MB) >> PAGE_SHIFT)
/* Paged pool: address space only (page tables come as it grows), and the
   hives (about 1.7 MB) live there; GDI puts each bitmap in one block
   (the card games' 2.1 MB strip of cards did not fit in 4 MB) */
#define MI_MIN_INIT_PAGED_POOLSIZE              (16 * _1MB)
#define MI_MAX_INIT_NONPAGED_POOL_SIZE          (8 * _1MB)
#define MI_MAX_NONPAGED_POOL_SIZE               (32 * _1MB)
#define MI_SYSTEM_VIEW_SIZE                     (16 * _1MB)
#define MI_SESSION_VIEW_SIZE                    (16 * _1MB)
#define MI_SESSION_POOL_SIZE                    (8 * _1MB)
#define MI_SESSION_IMAGE_SIZE                   (8 * _1MB)
#define MI_SESSION_WORKING_SET_SIZE             (4 * _1MB)
#define MI_SESSION_SIZE                         (MI_SESSION_VIEW_SIZE + \
                                                 MI_SESSION_POOL_SIZE + \
                                                 MI_SESSION_IMAGE_SIZE + \
                                                 MI_SESSION_WORKING_SET_SIZE)
#define MI_MIN_ALLOCATION_FRAGMENT              (4 * _1KB)
#define MI_ALLOCATION_FRAGMENT                  (64 * _1KB)
#define MI_MAX_ALLOCATION_FRAGMENT              (2  * _1MB)

/* Misc constants */

/* Position of MMPTE_SOFTWARE.Protection: bits 4:0 on SH-4 (the Valid bit is
   bit 8, so the software fields are laid out differently from i386) */
#define MM_PTE_SOFTWARE_PROTECTION_BITS         0
/* One page color per operand cache color (MI_SH4_CACHE_COLORS) */
#define MI_MIN_SECONDARY_COLORS                 4
#define MI_SECONDARY_COLORS                     4
#define MI_MAX_SECONDARY_COLORS                 1024
#define MI_MAX_FREE_PAGE_LISTS                  4
#define MI_HYPERSPACE_PTES                     (256 - 1)
#define MI_ZERO_PTES                           (32)
#define MI_MAX_ZERO_BITS                        21
#define SESSION_POOL_LOOKASIDES                 26

/*
 * The SH-4 operand cache is 16 KB, direct mapped and virtually indexed by
 * address bits 13:5. With 4 KB pages, mappings of one physical page must
 * agree on bits 13:12: the cache color.
 */
#define MI_SH4_CACHE_COLORS                     4
#define MI_SH4_CACHE_COLOR(Address)             ((((ULONG_PTR)(Address)) >> PAGE_SHIFT) & (MI_SH4_CACHE_COLORS - 1))

/* Most pages written to the paging file in one request (64 KB: one
   multiple block write of the SD card driver) */
#define MI_SH4_PAGE_FILE_RUN                    16

/* mm/ARM3/sh4/init.c: called before a valid PTE is written */
struct _MMPTE;
VOID
NTAPI
MiSh4PrepareValidPte(
    _In_ struct _MMPTE *PointerPte,
    _Inout_ struct _MMPTE *TempPte);

/* MMPTE related defines */
#define MM_EMPTY_PTE_LIST  ((ULONG)0xFFFFF)
#define MM_EMPTY_LIST  ((ULONG_PTR)-1)

/* Easy accessing PFN in PTE */
#define PFN_FROM_PTE(v) ((v)->u.Hard.PageFrameNumber)

/* Macros for portable PTE modification */
#define MI_MAKE_DIRTY_PAGE(x)      ((x)->u.Hard.Dirty = 1)
#define MI_MAKE_CLEAN_PAGE(x)      ((x)->u.Hard.Dirty = 0)
#define MI_MAKE_ACCESSED_PAGE(x)   ((x)->u.Hard.Accessed = 1)
#define MI_IS_PAGE_LARGE(x)        FALSE
#define MI_IS_PAGE_WRITEABLE(x)    ((x)->u.Hard.Write == 1)
#define MI_IS_PAGE_COPY_ON_WRITE(x)((x)->u.Hard.CopyOnWrite == 1)
#define MI_IS_PAGE_EXECUTABLE(x)   TRUE
#define MI_IS_PAGE_DIRTY(x)        ((x)->u.Hard.Dirty == 1)
#define MI_MAKE_OWNER_PAGE(x)      ((x)->u.Hard.Owner = 1)
#define MI_MAKE_WRITE_PAGE(x)      ((x)->u.Hard.Write = 1)

#define MI_MAKE_PTE_CACHED(Pte)                                        \
    do                                                                 \
    {                                                                  \
        (Pte)->u.Hard.Cached = 1;                                      \
        (Pte)->u.Hard.WriteThrough = 0;                                \
    } while (0)

#define MI_MAKE_PTE_NON_CACHED(Pte)                                    \
    do                                                                 \
    {                                                                  \
        (Pte)->u.Hard.Cached = 0;                                      \
        (Pte)->u.Hard.WriteThrough = 0;                                \
    } while (0)

/* No write combining on SH-4: use uncached accesses */
#define MI_MAKE_PTE_WRITE_COMBINE(Pte) MI_MAKE_PTE_NON_CACHED(Pte)

/*
 * Page fault reason. The SH-4 trap handler encodes TLB miss, protection
 * violation and initial page write exceptions with the x86 error code bits
 * so the generic code can stay unchanged:
 *   0x01 page present (protection fault), 0x02 write, 0x04 user mode,
 *   0x10 instruction fetch.
 */
#define MI_IS_NOT_PRESENT_FAULT(FaultCode)  !BooleanFlagOn(FaultCode, 0x00000001)
#define MI_IS_WRITE_ACCESS(FaultCode)        BooleanFlagOn(FaultCode, 0x00000002)
#define MI_IS_INSTRUCTION_FETCH(FaultCode)   BooleanFlagOn(FaultCode, 0x00000010)

/* With two paging levels, PPEs are PDEs */
#define MI_WRITE_VALID_PPE MI_WRITE_VALID_PTE

/* One page directory page */
#define PD_COUNT 1

/* The number of PTEs on one page of the PT */
#define PTE_PER_PAGE (PAGE_SIZE / sizeof(MMPTE))

/* The number of PDEs on one page of the PD */
#define PDE_PER_PAGE (PAGE_SIZE / sizeof(MMPDE))

/* Maximum number of PDEs */
#define PDE_PER_SYSTEM (PD_COUNT * PDE_PER_PAGE)

#define PPE_PER_PAGE 1

/* Maximum number of pages for 4 GB of virtual space */
#define MI_MAX_PAGES ((1ull << 32) / PAGE_SIZE)

/* Base addresses for page tables (typed versions of the xdk constants) */
#undef PTE_BASE
#undef PTE_TOP
#undef PDE_BASE
#undef PDE_TOP
#define PTE_BASE (ULONG_PTR)0xC0000000
#define PTE_TOP  (ULONG_PTR)(PTE_BASE + (MI_MAX_PAGES * sizeof(MMPTE)) - 1)
#define PTE_MASK (PTE_TOP - PTE_BASE)

#define MI_SYSTEM_PTE_BASE (PVOID)MiAddressToPte(NULL)

/* Base addreses for page directories */
#define PDE_BASE (ULONG_PTR)MiPteToPde(PTE_BASE)
#define PDE_TOP  (ULONG_PTR)(PDE_BASE + (PDE_PER_SYSTEM * sizeof(MMPDE)) - 1)
#define PDE_MASK (PDE_TOP - PDE_BASE)

/* The size of the virtual memory area that is mapped using a single PDE */
#define PDE_MAPPED_VA (PTE_PER_PAGE * PAGE_SIZE)

/* Maps the virtual address to the corresponding PTE */
#define MiAddressToPte(Va) \
    ((PMMPTE)(PTE_BASE + ((((ULONG_PTR)(Va)) / PAGE_SIZE) * sizeof(MMPTE))))

/* Maps the virtual address to the corresponding PDE */
#define MiAddressToPde(Va) \
    ((PMMPDE)(PDE_BASE + ((MiAddressToPdeOffset(Va)) * sizeof(MMPDE))))

/* Takes the PTE index (for one PD page) from the virtual address */
#define MiAddressToPteOffset(Va) \
    ((((ULONG_PTR)(Va)) & (PDE_MAPPED_VA - 1)) / PAGE_SIZE)

/* Takes the PDE offset (within all PDs pages) from the virtual address */
#define MiAddressToPdeOffset(Va) (((ULONG_PTR)(Va)) / PDE_MAPPED_VA)

#define MiGetPdeOffset MiAddressToPdeOffset

/* Convert a PTE/PDE into a corresponding address */
#define MiPteToAddress(_Pte) ((PVOID)((ULONG)(_Pte) << 10))
#define MiPdeToAddress(_Pde) ((PVOID)((ULONG)(_Pde) << 20))

/* Translate between P*Es */
#define MiPdeToPte(_Pde) ((PMMPTE)MiPteToAddress(_Pde))
#define MiPteToPde(_Pte) ((PMMPDE)MiAddressToPte(_Pte))

/* Check P*E boundaries */
#define MiIsPteOnPdeBoundary(PointerPte) \
    ((((ULONG_PTR)(PointerPte)) & (PAGE_SIZE - 1)) == 0)

/*
 * Decodes a Prototype PTE into the underlying PTE: the offset from the
 * paged pool start as MI_MAKE_PROTOTYPE_PTE stores it, bits 8:2 in
 * ProtoAddressLow and bits 29:9 in ProtoAddressHigh.
 */
#define MiProtoPteToPte(x)                  \
    (PMMPTE)((ULONG_PTR)MmPagedPoolStart +  \
             (((x)->u.Proto.ProtoAddressHigh << 9) | ((x)->u.Proto.ProtoAddressLow << 2)))

/*
 * Decodes a Subsection PTE into the subsection: offset bits 5:3 in
 * SubsectionAddressLow, bits 26:6 in SubsectionAddressHigh (the SH-4
 * MI_MAKE_SUBSECTION_PTE in miarm.h; the PTE has room for 3 low bits only).
 */
#define MiSubsectionPteToSubsection(x)                              \
    ((x)->u.Subsect.WhichPool == PagedPool) ?                       \
        (PMMPTE)((ULONG_PTR)MmSubsectionBase +                      \
                 (((x)->u.Subsect.SubsectionAddressHigh << 6) |     \
                   ((x)->u.Subsect.SubsectionAddressLow << 3))) :   \
        (PMMPTE)((ULONG_PTR)MmNonPagedPoolEnd -                     \
                 (((x)->u.Subsect.SubsectionAddressHigh << 6) |     \
                   ((x)->u.Subsect.SubsectionAddressLow << 3)))
