/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Processor support: TLB, caches, control state
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

#include <ntoskrnl.h>
#include "ki_sh4.h"

#define NDEBUG
#include <debug.h>

/* GLOBALS *******************************************************************/

/* 32-byte cache lines in both caches */
ULONG KeLargestCacheLine = SH4_CACHE_LINE_SIZE;

/* DMA is not coherent with the caches (see KeFlushIoBuffers) */
ULONG KiDmaIoCoherency;

/* FUNCTIONS *****************************************************************/

VOID
NTAPI
KeFlushCurrentTb(VOID)
{
    KiSh4FlushTlb();
}

VOID
NTAPI
KeFlushTb(VOID)
{
    KiSh4FlushTlb();
}

VOID
FASTCALL
KeZeroPages(IN PVOID Address,
            IN ULONG Size)
{
    RtlZeroMemory(Address, Size);
}

VOID
NTAPI
KiSaveProcessorControlState(OUT PKPROCESSOR_STATE ProcessorState)
{
    PKSPECIAL_REGISTERS Special = &ProcessorState->SpecialRegisters;

    Special->Sr = __sh4_read_sr();
    Special->Vbr = __sh4_read_vbr();
    Special->Ttb = KeSh4ReadControlRegister(SH4_REG_TTB);
    Special->Pteh = KeSh4ReadControlRegister(SH4_REG_PTEH);
    Special->Mmucr = KeSh4ReadControlRegister(SH4_REG_MMUCR);
    Special->Ccr = KeSh4ReadControlRegister(SH4_REG_CCR);
    Special->Qacr0 = KeSh4ReadControlRegister(SH4_REG_QACR0);
    Special->Qacr1 = KeSh4ReadControlRegister(SH4_REG_QACR1);
}

VOID
NTAPI
KiRestoreProcessorControlState(IN PKPROCESSOR_STATE ProcessorState)
{
    PKSPECIAL_REGISTERS Special = &ProcessorState->SpecialRegisters;

    /* The MMU and cache configuration never change after boot: restore
       what the debugger may legitimately touch */
    __sh4_write_vbr(Special->Vbr);
    KeSh4WriteControlRegister(SH4_REG_TTB, Special->Ttb);
    KeSh4WriteControlRegister(SH4_REG_QACR0, Special->Qacr0);
    KeSh4WriteControlRegister(SH4_REG_QACR1, Special->Qacr1);
    KiSh4FlushTlb();
}

BOOLEAN
NTAPI
KeInvalidateAllCaches(VOID)
{
    /* Write back and invalidate the operand cache, drop the instructions */
    KiSh4FlushDcache();
    KiSh4InvalidateIcache();
    return TRUE;
}

KCONTINUE_STATUS
NTAPI
KxSwitchKdProcessor(
    _In_ ULONG ProcessorIndex)
{
    UNREFERENCED_PARAMETER(ProcessorIndex);

    /* The Dreamcast has a single processor */
    return ContinueError;
}

/* PUBLIC FUNCTIONS **********************************************************/

ULONG
NTAPI
KeGetRecommendedSharedDataAlignment(VOID)
{
    return KeLargestCacheLine;
}

VOID
NTAPI
KeFlushEntireTb(IN BOOLEAN Invalid,
                IN BOOLEAN AllProcessors)
{
    KIRQL OldIrql;

    UNREFERENCED_PARAMETER(Invalid);
    UNREFERENCED_PARAMETER(AllProcessors);

    OldIrql = KeRaiseIrqlToSynchLevel();
    KeFlushCurrentTb();
    KeLowerIrql(OldIrql);
}

VOID
NTAPI
KeSetDmaIoCoherency(IN ULONG Coherency)
{
    KiDmaIoCoherency = Coherency;
}

VOID
__cdecl
KeSaveStateForHibernate(IN PKPROCESSOR_STATE State)
{
    RtlCaptureContext(&State->ContextFrame);
    KiSaveProcessorControlState(State);
}

/*
 * The SH-4 caches are not coherent with DMA. The P1 alias of each page has
 * the same cache color as every mapping of it (see sh4/mm.h), so the
 * operand cache is maintained through P1, whatever maps the buffer.
 */
VOID
NTAPI
KeFlushIoBuffers(
    _In_ PMDL Mdl,
    _In_ BOOLEAN ReadOperation,
    _In_ BOOLEAN DmaOperation)
{
    PPFN_NUMBER Page = MmGetMdlPfnArray(Mdl);
    ULONG Offset = Mdl->ByteOffset;
    ULONG Remaining = Mdl->ByteCount;
    ULONG Length;

    /* Programmed I/O to the device reads the data through the cache */
    if (!DmaOperation && !ReadOperation)
        return;

    while (Remaining)
    {
        Length = min(Remaining, PAGE_SIZE - Offset);

        /* DMA: write the data out before the device reads it; for a device
           write, drop the lines so the CPU sees the new data. Programmed
           I/O from the device: the CPU stored the data through the cache,
           write it to memory, where the instruction cache fetches from. */
        KiSh4FlushDcacheRange((PVOID)SH4_P1((*Page << PAGE_SHIFT) + Offset),
                              Length,
                              TRUE,
                              DmaOperation && ReadOperation);

        Remaining -= Length;
        Offset = 0;
        Page++;
    }

    /* The data may be code, drop stale instructions */
    if (ReadOperation)
        KiSh4InvalidateIcache();
}

/* SYSTEM CALLS NOT VALID ON THIS CPU ****************************************/

NTSTATUS
NTAPI
NtVdmControl(IN ULONG ControlCode,
             IN PVOID ControlData)
{
    return STATUS_NOT_IMPLEMENTED;
}

NTSTATUS
NTAPI
NtSetLdtEntries(IN ULONG Selector1,
                IN LDT_ENTRY LdtEntry1,
                IN ULONG Selector2,
                IN LDT_ENTRY LdtEntry2)
{
    return STATUS_NOT_IMPLEMENTED;
}

/* EOF */
