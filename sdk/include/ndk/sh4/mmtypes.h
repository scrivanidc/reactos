/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     SH-4 type definitions for the Memory Manager
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The SH-4 has no hardware page table walker: the TLB-miss handler reads
 * these PTEs and loads the UTLB through PTEH/PTEL. The low bits of a valid
 * PTE therefore follow the PTEL register layout, so the refill handler only
 * has to mask out the software bits:
 *
 *   PTEL bit  0 WT   write-through          -> WriteThrough
 *            1 SH   shared by all ASIDs     -> Global
 *            2 D    dirty (0: first write   -> Dirty (hardware write enable,
 *                   raises an exception)       set on the first write)
 *            3 C    cacheable               -> Cached
 *            4 SZ0  page size (SZ1:SZ0 = 01 for 4 KB)
 *          6:5 PR   protection              -> Write (bit 5), Owner (bit 6)
 *            7 SZ1  page size
 *            8 V    valid                   -> Valid
 *        28:10 PPN  physical page number    -> PageFrameNumber (bits 28:12)
 *
 * Bits 9-11 and 29-31 are free for software. The Valid bit sits at bit 8 in
 * every PTE format so all formats agree on it. Two-level tables with the
 * self map at PTE_BASE work as on i386 without PAE.
 */

#ifndef _SH4_MMTYPES_H
#define _SH4_MMTYPES_H

#ifdef __cplusplus
extern "C" {
#endif

//
// Page-related Macros
//
#ifndef PAGE_SIZE
#define PAGE_SIZE                         0x1000
#endif
#define PAGE_SHIFT                        12L
#define MM_ALLOCATION_GRANULARITY         0x10000
#define MM_ALLOCATION_GRANULARITY_SHIFT   16L
#define MM_PAGE_FRAME_NUMBER_SIZE         20

//
// User space: P0/U0 is 2 GB, the top 64 KB stay unmapped
//
#define MI_HIGHEST_USER_ADDRESS           (PVOID)0x7FFEFFFF
#define MM_SHARED_USER_DATA_VA            0x7FFE0000

#ifdef C_ASSERT
C_ASSERT(PAGE_SIZE == (1 << PAGE_SHIFT));
C_ASSERT(MM_ALLOCATION_GRANULARITY == (1 << MM_ALLOCATION_GRANULARITY_SHIFT));
C_ASSERT(MM_ALLOCATION_GRANULARITY &&
         !(MM_ALLOCATION_GRANULARITY & (MM_ALLOCATION_GRANULARITY - 1)));
C_ASSERT(MM_ALLOCATION_GRANULARITY >= PAGE_SIZE);
#endif

//
// PTE bits the TLB-miss handler copies into PTEL
//
#define SH4_PTEL_HARDWARE_MASK            0x1FFFF1FF

//
// Valid PTE (and PDE), PTEL-compatible
//
typedef struct _HARDWARE_PTE_SH4
{
    ULONG WriteThrough:1;   // PTEL.WT
    ULONG Global:1;         // PTEL.SH
    ULONG Dirty:1;          // PTEL.D
    ULONG Cached:1;         // PTEL.C
    ULONG Size0:1;          // PTEL.SZ0, 1 for 4 KB pages
    ULONG Write:1;          // PTEL.PR bit 0
    ULONG Owner:1;          // PTEL.PR bit 1 (user accessible)
    ULONG Size1:1;          // PTEL.SZ1, 0 for 4 KB pages
    ULONG Valid:1;          // PTEL.V
    ULONG Accessed:1;       // Software: set by the TLB-miss handler
    ULONG Prototype:1;      // Software
    ULONG CopyOnWrite:1;    // Software
    ULONG PageFrameNumber:17; // PTEL.PPN bits 28:12
    ULONG LargePage:1;      // Software: always 0, no large pages on SH-4
    ULONG Reserved:2;       // Software
} HARDWARE_PTE_SH4, *PHARDWARE_PTE_SH4;

typedef HARDWARE_PTE_SH4 MMPTE_HARDWARE, *PMMPTE_HARDWARE;

//
// Invalid PTE formats (Valid == 0)
//
typedef struct _MMPTE_SOFTWARE
{
    ULONG Protection:5;
    ULONG PageFileLow:3;
    ULONG Valid:1;
    ULONG Reserved:1;
    ULONG Prototype:1;
    ULONG Transition:1;
    ULONG PageFileHigh:20;
} MMPTE_SOFTWARE;

typedef struct _MMPTE_TRANSITION
{
    ULONG Protection:5;
    ULONG Owner:1;
    ULONG WriteThrough:1;
    ULONG CacheDisable:1;
    ULONG Valid:1;
    ULONG Write:1;
    ULONG Prototype:1;
    ULONG Transition:1;
    ULONG PageFrameNumber:20;
} MMPTE_TRANSITION;

typedef struct _MMPTE_PROTOTYPE
{
    ULONG ProtoAddressLow:8;
    ULONG Valid:1;
    ULONG ReadOnly:1;
    ULONG Prototype:1;
    ULONG ProtoAddressHigh:21;
} MMPTE_PROTOTYPE;

typedef struct _MMPTE_SUBSECTION
{
    ULONG Protection:5;
    ULONG SubsectionAddressLow:3;
    ULONG Valid:1;
    ULONG WhichPool:1;
    ULONG Prototype:1;
    ULONG SubsectionAddressHigh:21;
} MMPTE_SUBSECTION;

typedef struct _MMPTE_LIST
{
    ULONG OneEntry:1;
    ULONG filler0:7;
    ULONG Valid:1;
    ULONG filler1:1;
    ULONG Prototype:1;
    ULONG filler2:1;
    ULONG NextEntry:20;
} MMPTE_LIST;

#ifdef C_ASSERT
C_ASSERT(sizeof(HARDWARE_PTE_SH4) == sizeof(ULONG));
C_ASSERT(sizeof(MMPTE_SOFTWARE) == sizeof(ULONG));
C_ASSERT(sizeof(MMPTE_TRANSITION) == sizeof(ULONG));
C_ASSERT(sizeof(MMPTE_PROTOTYPE) == sizeof(ULONG));
C_ASSERT(sizeof(MMPTE_SUBSECTION) == sizeof(ULONG));
C_ASSERT(sizeof(MMPTE_LIST) == sizeof(ULONG));
#endif

#define HARDWARE_PTE        HARDWARE_PTE_SH4
#define PHARDWARE_PTE       PHARDWARE_PTE_SH4

//
// Page Table Entry; page directory entries use the same format
//
typedef struct _MMPTE
{
    union
    {
        ULONG_PTR Long;
        HARDWARE_PTE Flush;
        MMPTE_HARDWARE Hard;
        MMPTE_PROTOTYPE Proto;
        MMPTE_SOFTWARE Soft;
        MMPTE_TRANSITION Trans;
        MMPTE_SUBSECTION Subsect;
        MMPTE_LIST List;
    } u;
} MMPTE, *PMMPTE,
  MMPDE, *PMMPDE;

#ifdef __cplusplus
}; // extern "C"
#endif

#endif /* _SH4_MMTYPES_H */
