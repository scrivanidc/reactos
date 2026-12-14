/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Kernel internal definitions for SH-4
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

#pragma once

#include "intrin_i.h"

#define KiServiceExit2 KiExceptionExit

#define PCR                     ((KPCR * const)KIP0PCRADDRESS)

//
// The kernel debugger breakpoint is "trapa #0x22" (2 bytes)
//
#define KD_BREAKPOINT_TYPE        USHORT
#define KD_BREAKPOINT_SIZE        sizeof(USHORT)
#define KD_BREAKPOINT_VALUE       (0xC300 | KI_SH4_TRAPA_BREAKPOINT)

//
// Interrupt vectors: INTEVT codes 0x200-0xFE0, in steps of 0x20
//
#define MAXIMUM_VECTOR            SH4_MAXIMUM_VECTOR

//
// Macros for getting and setting special purpose registers in portable code
//
#define KeGetContextPc(Context) \
    ((Context)->Fir)

#define KeSetContextPc(Context, ProgramCounter) \
    ((Context)->Fir = (ProgramCounter))

#define KeGetTrapFramePc(TrapFrame) \
    ((TrapFrame)->Spc)

#define KeGetContextReturnRegister(Context) \
    ((Context)->R0)

#define KeSetContextReturnRegister(Context, ReturnValue) \
    ((Context)->R0 = (ReturnValue))

//
// The top of each kernel stack holds the thread FPU save area (switched
// lazily through SR.FD), followed by the user-mode trap frame
//
#define KeGetFpuState(Thread) \
    ((PKSH4_FPU_STATE)((ULONG_PTR)((Thread)->InitialStack) - \
                       sizeof(KSH4_FPU_STATE)))

#define KeGetTrapFrame(Thread) \
    ((PKTRAP_FRAME)((ULONG_PTR)KeGetFpuState(Thread) - \
                    sizeof(KTRAP_FRAME)))

#define KeGetExceptionFrame(Thread) \
    ((PKEXCEPTION_FRAME)((ULONG_PTR)KeGetTrapFrame(Thread) - \
                         sizeof(KEXCEPTION_FRAME)))

//
// Macro to get context switches from the PRCB
//
#define KeGetContextSwitches(Prcb)  \
    (Prcb)->KeContextSwitches

//
// The SH-4 has separate first-level caches and no second-level cache
//
#define KiGetSecondLevelDCacheSize() ((PKIPCR)KeGetPcr())->SecondLevelCacheSize

//
// Interrupts are "on" in a trap frame unless IMASK was 15
//
#define KeGetTrapFrameInterruptState(TrapFrame) \
    (((TrapFrame)->Ssr & SH4_SR_IMASK) != SH4_SR_IMASK)

FORCEINLINE
BOOLEAN
KeDisableInterrupts(VOID)
{
    ULONG Sr = __sh4_read_sr();

    _disable();
    return (Sr & SH4_SR_IMASK) != SH4_SR_IMASK;
}

FORCEINLINE
VOID
KeRestoreInterrupts(BOOLEAN WereEnabled)
{
    if (WereEnabled) _enable();
}

//
// Invalidates the TLB entry for a specified address
//
FORCEINLINE
VOID
KeInvalidateTlbEntry(IN PVOID Address)
{
    KiSh4FlushTlbEntry(Address);
}

FORCEINLINE
VOID
KeFlushProcessTb(VOID)
{
    KiSh4FlushTlb();
}

FORCEINLINE
VOID
KeSweepICache(IN PVOID BaseAddress,
              IN SIZE_T FlushSize)
{
    //
    // Write the new code back to memory, then drop the stale instructions.
    // No address (ntdll after relocating an image) means everything.
    //
    if (BaseAddress == NULL)
        KiSh4FlushDcache();
    else
        KiSh4FlushDcacheRange(BaseAddress, FlushSize, TRUE, FALSE);
    KiSh4InvalidateIcache();
}

//
// A thread that exits gives up the FPU registers it owns
//
FORCEINLINE
VOID
KiRundownThread(IN PKTHREAD Thread)
{
    PKPRCB Prcb = KeGetCurrentPrcb();

    if (Prcb->FpuThread == Thread)
        Prcb->FpuThread = NULL;
}

VOID
KiPassiveRelease(
    VOID
);

VOID
KiSystemService(IN PKTHREAD Thread,
                IN PKTRAP_FRAME TrapFrame,
                IN ULONG Instruction);

VOID
KiApcInterrupt(
    VOID
);

#include "mm.h"

VOID
KeFlushTb(
    VOID
);

#define Ki386PerfEnd()
#define KiEndInterrupt(x,y)

#define KiGetLinkedTrapFrame(x) \
    (PKTRAP_FRAME)((x)->TrapFrame)

#define KiGetPreviousMode(tf) \
    (((tf)->Ssr & SH4_SR_MD) ? KernelMode : UserMode)

#define KiUserTrap(tf) \
    (KiGetPreviousMode(tf) == UserMode)

/*
 * gUSA restartable sequences: user mode has no SR access, so its atomic
 * operations (GCC -matomic-model=soft-gusa) run as
 *       mova 1f, r0 ; mov r15, r1 ; mov #(0f - 1f), r15
 *   0:  ... loads, then one final store ...
 *   1:  mov r1, r15
 * r0 = end of the sequence, r1 = the stack pointer, r15 = -(length). The
 * trap handlers restart an interrupted sequence at 0f (r0 + r15), and use
 * r1 as the user stack meanwhile (ke/sh4/trapc.c, usercall.c, exp.c).
 */
#define KI_SH4_GUSA_MAXIMUM_LENGTH 128     /* mov #imm8 */

FORCEINLINE
BOOLEAN
KiSh4InGusaSequence(
    _In_ PKTRAP_FRAME TrapFrame)
{
    LONG Length = (LONG)TrapFrame->R15;

    return KiUserTrap(TrapFrame) &&
           (Length < 0) && (Length >= -KI_SH4_GUSA_MAXIMUM_LENGTH);
}

/* The stack pointer of the interrupted user code */
FORCEINLINE
ULONG
KiSh4UserStackPointer(
    _In_ PKTRAP_FRAME TrapFrame)
{
    return KiSh4InGusaSequence(TrapFrame) ? TrapFrame->R1 : TrapFrame->R15;
}

/* Frees the stacks of the user-mode callbacks an ended thread was in
   (ke/sh4/usercall.c), before its own stack is deleted */
VOID
NTAPI
KiSh4FreeCallbackStacks(
    _Inout_ PKTHREAD Thread);

/*
 * No cycle counter is readable on the SH7091: derive the cycle count of the
 * 200 MHz CPU from the interrupt time (100 ns units, 20 cycles each)
 */
FORCEINLINE
ULONG64
KxQueryProcessorCycleTime(VOID)
{
    ULONG High, Low;

    do
    {
        High = SharedUserData->InterruptTime.High1Time;
        Low = SharedUserData->InterruptTime.LowPart;
    } while (High != (ULONG)SharedUserData->InterruptTime.High2Time);

    return ((((ULONG64)High << 32) | Low) * 20);
}

DECLSPEC_NORETURN
VOID
KiExceptionExit(
    _In_ PKTRAP_FRAME TrapFrame,
    _In_ PKEXCEPTION_FRAME ExceptionFrame);
