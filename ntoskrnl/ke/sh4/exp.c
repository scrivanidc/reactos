/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Exception dispatching and context conversion
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Follows ke/i386/exp.c (frame-based SEH, user-mode dispatch through
 * KeUserExceptionDispatcher). The KTRAP_FRAME holds every integer
 * register, so the exception frame is never needed. The FPU state lives in
 * the registers while its owner (Prcb->FpuThread) runs, and in the thread's
 * KSH4_FPU_STATE at the top of the kernel stack otherwise.
 *
 * User-mode exception dispatcher interface: R15 points to the exception
 * record, which is followed by the CONTEXT; R4 = ExceptionRecord,
 * R5 = Context.
 */

#include <ntoskrnl.h>
#include "ki_sh4.h"

#define NDEBUG
#include <debug.h>

/*
 * Bring-up policy: there is no kernel debugger transport for SH-4 yet, so a
 * kernel-mode breakpoint (failed ASSERT, DbgBreakPoint) is reported with the
 * caller's address and execution continues after it, instead of ending in
 * a KMODE_EXCEPTION_NOT_HANDLED bug check.
 */
#define KI_SH4_CONTINUE_AFTER_BREAKPOINT 1

/* sdk/lib/rtl/sh4/debug_asm.S: the trapa of DbgBreakPointWithStatus */
VOID NTAPI RtlpBreakWithStatusInstruction(VOID);

/* Diagnostic (mm/ARM3/sh4/pagewrt.c) */
VOID NTAPI MmSh4ReportUserPage(_In_ PVOID Address);

#if KI_SH4_CONTINUE_AFTER_BREAKPOINT
/* To the debug port, and to the screen once the boot video driver owns it
   (debugger output is buffered) */
static
VOID
KiSh4Report(
    _In_z_ PCSTR String)
{
    KiSh4EarlyPrint(String);
    if (InbvIsBootDriverInstalled())
        InbvDisplayString((PCHAR)String);
}

/* Where drivers loaded from disk live (system PTE space, see mminit.c) */
#define KI_SH4_DRIVER_SPACE_START   0xD8000000UL
#define KI_SH4_DRIVER_SPACE_END     0xDA000000UL

/*
 * Print the words of the stack that look like return addresses into the
 * kernel code or into drivers loaded from disk (whose load addresses the
 * log shows): a heuristic call trace, resolved with the image maps.
 */
static
VOID
KiSh4ReportStack(
    _In_ ULONG_PTR StackPointer)
{
    PIMAGE_NT_HEADERS NtHeaders;
    ULONG_PTR CodeStart, CodeEnd, Value;
    PULONG_PTR Stack = (PULONG_PTR)(StackPointer & ~3);
    CHAR Buffer[96];
    ULONG Found = 0, Length = 0, i;

    if (!PsNtosImageBase)
        return;

    NtHeaders = RtlImageNtHeader((PVOID)PsNtosImageBase);
    if (!NtHeaders)
        return;
    CodeStart = PsNtosImageBase + NtHeaders->OptionalHeader.BaseOfCode;
    CodeEnd = CodeStart + NtHeaders->OptionalHeader.SizeOfCode;

    KiSh4Report("*** Stack (possible return addresses):\n");
    for (i = 0; (i < 256) && (Found < 18); i++)
    {
        /* Stay inside the stack page we started in, and the next one */
        if (((ULONG_PTR)&Stack[i] ^ (ULONG_PTR)Stack) & ~(2 * PAGE_SIZE - 1))
            break;

        Value = Stack[i];
        if (Value & 1)
            continue;
        if (((Value < CodeStart) || (Value >= CodeEnd)) &&
            ((Value < KI_SH4_DRIVER_SPACE_START) || (Value >= KI_SH4_DRIVER_SPACE_END)))
        {
            continue;
        }

        Length += sprintf(Buffer + Length, " %08lx", Value);
        if ((++Found % 6) == 0)
        {
            strcpy(Buffer + Length, "\n");
            KiSh4Report(Buffer);
            Length = 0;
        }
    }
    if (Length)
    {
        strcpy(Buffer + Length, "\n");
        KiSh4Report(Buffer);
    }
}

/* Print the last page faults, oldest first */
static
VOID
KiSh4ReportFaults(VOID)
{
    PKI_SH4_FAULT_RECORD Record;
    CHAR Buffer[96];
    ULONG i;

    KiSh4Report("*** Last page faults (address event pc pr pde pte):\n");
    for (i = 0; i < KI_SH4_FAULT_RECORDS; i++)
    {
        Record = &KiSh4FaultRecords[(KiSh4FaultRecordIndex + i) % KI_SH4_FAULT_RECORDS];
        if (!Record->EventCode)
            continue;
        sprintf(Buffer, "  %08lx %03lx %08lx %08lx %08lx %08lx\n",
                Record->Address, Record->EventCode, Record->Pc, Record->Pr,
                Record->Pde, Record->Pte);
        KiSh4Report(Buffer);
    }

    if (KiSh4LastAddressError.EventCode)
    {
        sprintf(Buffer,
                "*** Last address error: event %03lx pc %08lx insn %04x tea %08lx ssr %08lx (%s)\n",
                KiSh4LastAddressError.EventCode, KiSh4LastAddressError.Pc,
                KiSh4LastAddressError.Instruction, KiSh4LastAddressError.Address,
                KiSh4LastAddressError.Ssr,
                KiSh4LastAddressError.Emulated ? "emulated" : "not emulated");
        KiSh4Report(Buffer);
    }
}

/*
 * Called first by KeBugCheckWithTf: the bug check and the return
 * addresses on the stack, straight to the port. The bug check's own report
 * goes through DbgPrint and the debugger lock (which may be the lock that
 * failed), and the debugger break that would show the stack is skipped
 * when no debugger is present.
 */
VOID
NTAPI
KiSh4ReportBugCheck(
    _In_ ULONG BugCheckCode,
    _In_ ULONG_PTR Parameter1,
    _In_ ULONG_PTR Parameter2,
    _In_ ULONG_PTR Parameter3,
    _In_ ULONG_PTR Parameter4)
{
    CHAR Buffer[112];
    ULONG_PTR StackPointer;

    __asm__ __volatile__("mov r15, %0" : "=r" (StackPointer));
    sprintf(Buffer, "*** Bug check 0x%08lx (0x%08lx, 0x%08lx, 0x%08lx, 0x%08lx), thread %p\n",
            BugCheckCode, Parameter1, Parameter2, Parameter3, Parameter4,
            KeGetCurrentThread());
    KiSh4Report(Buffer);
    KiSh4ReportStack(StackPointer);
}

/* Print the preserved registers, and the strings they point to */
static
VOID
KiSh4ReportAssertion(
    _In_ PCONTEXT Context)
{
    PULONG Registers = &Context->R8;
    CHAR Buffer[128];
    PCSTR String;
    ULONG i, j;

    KiSh4Report("*** Assertion failed, RtlAssert registers:\n");
    for (i = 0; i <= 6; i++)
    {
        ULONG Value = (i < 6) ? Registers[i] : Context->R14;

        j = sprintf(Buffer, "  R%lu %08lx", (i < 6) ? i + 8 : 14, Value);

        /* Strings live in the kernel image or the stub, in P1 RAM */
        String = (PCSTR)Value;
        if ((Value >= 0x8C010000) && (Value < 0x8D000000) &&
            (String[0] >= ' ') && (String[0] < 0x7F))
        {
            ULONG k;

            Buffer[j++] = ' ';
            Buffer[j++] = '"';
            for (k = 0; (k < 90) && (String[k] >= ' ') && (String[k] < 0x7F); k++)
                Buffer[j++] = String[k];
            Buffer[j++] = '"';
        }
        Buffer[j++] = '\n';
        Buffer[j] = ANSI_NULL;
        KiSh4Report(Buffer);
    }
    KiSh4ReportStack(Context->R15);
    KiSh4ReportFaults();
    KiSh4Report("*** System halted\n");
}
#endif

/*
 * SH-4 bring-up: a user-mode access fault, before the user-mode handlers
 * see it (they may end the process without a word): the registers, and
 * the words of the user stack that look like return addresses into the
 * executable (0x00400000) or the DLLs, resolved with the image maps, after
 * the first words of the stack as they are. The report is written in one
 * piece, straight to the port at HIGH_LEVEL: through DbgPrint, from the
 * dispatch of a user exception, it came out mangled and repeated.
 */
#define KI_SH4_USER_REPORT_RAW      16
#define KI_SH4_USER_REPORT_VALUES   24

static CHAR KiSh4UserReport[1024];
static LONG KiSh4UserReportBusy;

static
VOID
KiSh4ReportUserFault(
    _In_ PEXCEPTION_RECORD ExceptionRecord,
    _In_ PCONTEXT Context)
{
    PULONG_PTR Stack = (PULONG_PTR)(Context->R15 & ~3);
    ULONG_PTR Raw[KI_SH4_USER_REPORT_RAW], Values[KI_SH4_USER_REPORT_VALUES], Value;
    ULONG RawCount = 0, Found = 0, Length, i;
    KIRQL OldIrql;

    if (InterlockedExchange(&KiSh4UserReportBusy, 1))
        return;

    /* Up the stack, until its end (the read fails) */
    _SEH2_TRY
    {
        for (i = 0; (i < 512) && (Found < KI_SH4_USER_REPORT_VALUES); i++)
        {
            ProbeForRead(&Stack[i], sizeof(ULONG_PTR), sizeof(ULONG_PTR));
            Value = Stack[i];
            if (i < KI_SH4_USER_REPORT_RAW)
                Raw[RawCount++] = Value;
            if (Value & 1)
                continue;
            /* The programs (0x00400000 and explorer's 0x01000000) and the DLLs */
            if (((Value >= 0x00400000) && (Value < 0x00500000)) ||
                ((Value >= 0x01000000) && (Value < 0x01100000)) ||
                ((Value >= 0x10000000) && (Value < 0x7FFE0000)))
            {
                Values[Found++] = Value;
            }
        }
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
    }
    _SEH2_END;

    Length = sprintf(KiSh4UserReport,
                     "*** User exception %08lx at %08lx in %.16s: address %08lx, PR %08lx\n"
                     "  R0 %08lx R1 %08lx R2 %08lx R3 %08lx R4 %08lx R5 %08lx R6 %08lx R7 %08lx\n"
                     "  R8 %08lx R9 %08lx R10 %08lx R11 %08lx R12 %08lx R13 %08lx R14 %08lx R15 %08lx\n"
                     "  stack:",
                     ExceptionRecord->ExceptionCode, Context->Fir,
                     PsGetCurrentProcess()->ImageFileName,
                     ExceptionRecord->ExceptionInformation[1], Context->PR,
                     Context->R0, Context->R1, Context->R2, Context->R3,
                     Context->R4, Context->R5, Context->R6, Context->R7,
                     Context->R8, Context->R9, Context->R10, Context->R11,
                     Context->R12, Context->R13, Context->R14, Context->R15);
    for (i = 0; i < RawCount; i++)
        Length += sprintf(KiSh4UserReport + Length, "%s %08lx", (i && !(i % 8)) ? "\n        " : "", Raw[i]);
    Length += sprintf(KiSh4UserReport + Length, "\n  code?:");
    for (i = 0; i < Found; i++)
        Length += sprintf(KiSh4UserReport + Length, "%s %08lx", (i && !(i % 8)) ? "\n        " : "", Values[i]);
    strcpy(KiSh4UserReport + Length, "\n");

    KeRaiseIrql(HIGH_LEVEL, &OldIrql);
    KiSh4EarlyPrint(KiSh4UserReport);
    KeLowerIrql(OldIrql);
    InterlockedExchange(&KiSh4UserReportBusy, 0);
}

/*
 * The other user-mode exceptions (RaiseException, C++, RPC...): one line
 * each, the first KI_SH4_RAISED_REPORTS only, by the same direct path, with
 * the TEB's exception list (a handler that unwound it wrongly shows there).
 * Debug services (DbgPrint) are breakpoints too: not reported.
 */
#define KI_SH4_RAISED_REPORTS       32

static
VOID
KiSh4ReportRaisedException(
    _In_ PEXCEPTION_RECORD ExceptionRecord,
    _In_ PCONTEXT Context)
{
    static LONG Reports;
    PVOID ExceptionList = NULL;
    KIRQL OldIrql;

    if (ExceptionRecord->ExceptionCode == STATUS_BREAKPOINT)
        return;
    if (InterlockedIncrement(&Reports) > KI_SH4_RAISED_REPORTS)
        return;
    if (InterlockedExchange(&KiSh4UserReportBusy, 1))
        return;

    _SEH2_TRY
    {
        ExceptionList = ((PTEB)KeGetCurrentThread()->Teb)->NtTib.ExceptionList;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
    }
    _SEH2_END;

    sprintf(KiSh4UserReport,
            "*** User exception %08lx raised at %08lx in %.16s: PR %08lx, R15 %08lx, exception list %p\n",
            ExceptionRecord->ExceptionCode, (ULONG)(ULONG_PTR)ExceptionRecord->ExceptionAddress,
            PsGetCurrentProcess()->ImageFileName, Context->PR, Context->R15, ExceptionList);

    KeRaiseIrql(HIGH_LEVEL, &OldIrql);
    KiSh4EarlyPrint(KiSh4UserReport);
    KeLowerIrql(OldIrql);
    InterlockedExchange(&KiSh4UserReportBusy, 0);
}

/* SR bits user code may change: T, S, Q, M */
#define KI_SH4_SR_USER_FLAGS    (SH4_SR_T | SH4_SR_S | SH4_SR_Q | SH4_SR_M)

/* Initial FPU state of kernel code that uses the FPU (single precision,
   denormals as zero, no FPU exceptions enabled) */
static KSH4_FPU_STATE KiSh4KernelFpuInitial = { KI_SH4_FPSCR_INITIAL };

/* FUNCTIONS *****************************************************************/

/* Make the FPU save area of the current thread up to date */
VOID
NTAPI
KiSh4FlushFpuState(
    _In_ PKTHREAD Thread)
{
    PKPRCB Prcb = KeGetCurrentPrcb();
    BOOLEAN Enable = KeDisableInterrupts();

    if (Prcb->FpuThread == Thread)
        KiSh4SaveFpuState(KeGetFpuState(Thread));

    KeRestoreInterrupts(Enable);
}

/* Give up the FPU registers of a thread whose save area was changed: its
   next FPU instruction reloads the save area */
static
VOID
KiSh4DiscardFpuState(
    _In_ PKTHREAD Thread)
{
    PKPRCB Prcb = KeGetCurrentPrcb();
    BOOLEAN Enable = KeDisableInterrupts();

    if (Prcb->FpuThread == Thread)
    {
        Prcb->FpuThread = NULL;
        KeGetTrapFrame(Thread)->Ssr |= SH4_SR_FD;
    }

    KeRestoreInterrupts(Enable);
}

/* Save the user-mode FPU state that the registers hold, if any: its thread
   reloads it at its next FPU instruction. Interrupts disabled. */
VOID
NTAPI
KiSh4ReleaseFpuOwner(VOID)
{
    PKPRCB Prcb = KeGetCurrentPrcb();
    PKTHREAD Owner = Prcb->FpuThread;

    if (Owner)
    {
        KiSh4SaveFpuState(KeGetFpuState(Owner));
        KeGetTrapFrame(Owner)->Ssr |= SH4_SR_FD;
        Prcb->FpuThread = NULL;
    }
}

/*
 * FPU disabled exception from kernel mode: kernel code built with FPU
 * registers (win32k, SH4_KERNEL_FPU) used one. The registers go to that
 * code for the rest of the system service: the user-mode state they held is
 * saved first, the thread is marked (NpxState), and context switches save
 * and reload the kernel FPU state eagerly (KSWITCHFRAME.KernelFpu) until
 * the thread returns to user mode. Kernel code that runs at raised IRQL
 * (interrupts, DPCs) must still not use the FPU.
 */
VOID
NTAPI
KiSh4KernelFpuTrap(
    _Inout_ PKTRAP_FRAME TrapFrame)
{
    PKTHREAD Thread = KeGetCurrentThread();
    BOOLEAN Enable = KeDisableInterrupts();

    /* Already marked: the registers hold its state (reloaded after a
       switch), only the enable bit of this context is off */
    if (Thread->NpxState != KI_SH4_KERNEL_FPU_ACTIVE)
    {
        KiSh4ReleaseFpuOwner();
        KiSh4LoadFpuState(&KiSh4KernelFpuInitial);
        Thread->NpxState = KI_SH4_KERNEL_FPU_ACTIVE;
    }

    KeRestoreInterrupts(Enable);
    TrapFrame->Ssr &= ~SH4_SR_FD;
}

/*
 * FPU disabled exception from user mode: hand the FPU registers to the
 * current thread, saving the state of their previous owner.
 */
VOID
NTAPI
KiSh4FpuDisabledTrap(
    _Inout_ PKTRAP_FRAME TrapFrame)
{
    PKPRCB Prcb = KeGetCurrentPrcb();
    PKTHREAD Thread = Prcb->CurrentThread;
    PKTHREAD Owner = Prcb->FpuThread;

    ASSERT(KiUserTrap(TrapFrame));

    if (Owner != Thread)
    {
        if (Owner)
        {
            KiSh4SaveFpuState(KeGetFpuState(Owner));
            KeGetTrapFrame(Owner)->Ssr |= SH4_SR_FD;
        }

        KiSh4LoadFpuState(KeGetFpuState(Thread));
        Prcb->FpuThread = Thread;
    }

    /* Run the instruction again with the FPU enabled */
    TrapFrame->Ssr &= ~SH4_SR_FD;
}

VOID
NTAPI
KeContextToTrapFrame(IN PCONTEXT Context,
                     IN OUT PKEXCEPTION_FRAME ExceptionFrame,
                     IN OUT PKTRAP_FRAME TrapFrame,
                     IN ULONG ContextFlags,
                     IN KPROCESSOR_MODE PreviousMode)
{
    PKTHREAD Thread = KeGetCurrentThread();
    PKSH4_FPU_STATE FpuState;
    BOOLEAN Enable;

    UNREFERENCED_PARAMETER(ExceptionFrame);

    /* Do this at APC_LEVEL like the other architectures */
    Enable = KeDisableInterrupts();

    if ((ContextFlags & CONTEXT_CONTROL) == CONTEXT_CONTROL)
    {
        TrapFrame->Spc = Context->Fir & ~1;
        TrapFrame->PR = Context->PR;
        TrapFrame->R14 = Context->R14;
        TrapFrame->R15 = Context->R15;

        /* Only the condition flags come from the context: the mode, the
           register bank, the interrupt mask and the FPU enable stay */
        TrapFrame->Ssr = (TrapFrame->Ssr & ~KI_SH4_SR_USER_FLAGS) |
                         (Context->Psr & KI_SH4_SR_USER_FLAGS);
    }

    if ((ContextFlags & CONTEXT_INTEGER) == CONTEXT_INTEGER)
    {
        TrapFrame->R0 = Context->R0;
        TrapFrame->R1 = Context->R1;
        TrapFrame->R2 = Context->R2;
        TrapFrame->R3 = Context->R3;
        TrapFrame->R4 = Context->R4;
        TrapFrame->R5 = Context->R5;
        TrapFrame->R6 = Context->R6;
        TrapFrame->R7 = Context->R7;
        TrapFrame->R8 = Context->R8;
        TrapFrame->R9 = Context->R9;
        TrapFrame->R10 = Context->R10;
        TrapFrame->R11 = Context->R11;
        TrapFrame->R12 = Context->R12;
        TrapFrame->R13 = Context->R13;
        TrapFrame->MACH = Context->MACH;
        TrapFrame->MACL = Context->MACL;

        /* GBR is the TEB in user mode; kernel mode keeps the PCR NT_TIB */
        if (PreviousMode == UserMode)
            TrapFrame->GBR = Context->GBR;
    }

    if (((ContextFlags & CONTEXT_FLOATING_POINT) == CONTEXT_FLOATING_POINT) &&
        (PreviousMode == UserMode))
    {
        FpuState = KeGetFpuState(Thread);
        FpuState->Fpscr = Context->Fpscr;
        FpuState->Fpul = Context->Fpul;
        RtlCopyMemory(FpuState->FRegs, Context->FRegs, sizeof(FpuState->FRegs));
        RtlCopyMemory(FpuState->XFRegs, Context->xFRegs, sizeof(FpuState->XFRegs));
        KiSh4DiscardFpuState(Thread);
    }

    /* The user break controller is not supported: ignore debug registers */

    KeRestoreInterrupts(Enable);
}

VOID
NTAPI
KeTrapFrameToContext(IN PKTRAP_FRAME TrapFrame,
                     IN PKEXCEPTION_FRAME ExceptionFrame,
                     IN OUT PCONTEXT Context)
{
    PKTHREAD Thread = KeGetCurrentThread();
    PKSH4_FPU_STATE FpuState;

    UNREFERENCED_PARAMETER(ExceptionFrame);

    if ((Context->ContextFlags & CONTEXT_CONTROL) == CONTEXT_CONTROL)
    {
        Context->Fir = TrapFrame->Spc;
        Context->Psr = TrapFrame->Ssr;
        Context->PR = TrapFrame->PR;
        Context->R14 = TrapFrame->R14;
        Context->R15 = TrapFrame->R15;
    }

    if ((Context->ContextFlags & CONTEXT_INTEGER) == CONTEXT_INTEGER)
    {
        Context->R0 = TrapFrame->R0;
        Context->R1 = TrapFrame->R1;
        Context->R2 = TrapFrame->R2;
        Context->R3 = TrapFrame->R3;
        Context->R4 = TrapFrame->R4;
        Context->R5 = TrapFrame->R5;
        Context->R6 = TrapFrame->R6;
        Context->R7 = TrapFrame->R7;
        Context->R8 = TrapFrame->R8;
        Context->R9 = TrapFrame->R9;
        Context->R10 = TrapFrame->R10;
        Context->R11 = TrapFrame->R11;
        Context->R12 = TrapFrame->R12;
        Context->R13 = TrapFrame->R13;
        Context->MACH = TrapFrame->MACH;
        Context->MACL = TrapFrame->MACL;
        Context->GBR = TrapFrame->GBR;
    }

    if ((Context->ContextFlags & CONTEXT_FLOATING_POINT) == CONTEXT_FLOATING_POINT)
    {
        if (KiUserTrap(TrapFrame))
        {
            /* The registers may hold a newer state than the save area */
            KiSh4FlushFpuState(Thread);
            FpuState = KeGetFpuState(Thread);
            Context->Fpscr = FpuState->Fpscr;
            Context->Fpul = FpuState->Fpul;
            RtlCopyMemory(Context->FRegs, FpuState->FRegs, sizeof(Context->FRegs));
            RtlCopyMemory(Context->xFRegs, FpuState->XFRegs, sizeof(Context->xFRegs));
        }
        else
        {
            /* Kernel mode has no FPU state */
            Context->Fpscr = KI_SH4_FPSCR_INITIAL;
            Context->Fpul = 0;
            RtlZeroMemory(Context->FRegs, sizeof(Context->FRegs));
            RtlZeroMemory(Context->xFRegs, sizeof(Context->xFRegs));
        }
    }

    if ((Context->ContextFlags & CONTEXT_DEBUG_REGISTERS) == CONTEXT_DEBUG_REGISTERS)
    {
        Context->BarA = Context->BasrA = Context->BamrA = Context->BbrA = 0;
        Context->BarB = Context->BasrB = Context->BamrB = Context->BbrB = 0;
        Context->BdrB = Context->BdmrB = Context->Brcr = 0;
    }
}

VOID
NTAPI
KiDispatchException(IN PEXCEPTION_RECORD ExceptionRecord,
                    IN PKEXCEPTION_FRAME ExceptionFrame,
                    IN PKTRAP_FRAME TrapFrame,
                    IN KPROCESSOR_MODE PreviousMode,
                    IN BOOLEAN FirstChance)
{
    CONTEXT Context;
    EXCEPTION_RECORD LocalExceptRecord;
#if KI_SH4_CONTINUE_AFTER_BREAKPOINT
    CHAR Buffer[96];
#endif

    /* Increase number of Exception Dispatches */
    KeGetCurrentPrcb()->KeExceptionDispatchCount++;

    /* Set the context flags */
    Context.ContextFlags = CONTEXT_FULL | CONTEXT_DEBUG_REGISTERS;

    /* Get a Context */
    KeTrapFrameToContext(TrapFrame, ExceptionFrame, &Context);

    /* Look at our exception code */
    switch (ExceptionRecord->ExceptionCode)
    {
        /* Breakpoint: report the address of the trapa instruction */
        case STATUS_BREAKPOINT:
            Context.Fir -= KD_BREAKPOINT_SIZE;
            break;

        /* Internal exception */
        case KI_EXCEPTION_ACCESS_VIOLATION:
            ExceptionRecord->ExceptionCode = STATUS_ACCESS_VIOLATION;
            break;
    }

    /* Handle kernel-mode first, it's simpler */
    if (PreviousMode == KernelMode)
    {
#if KI_SH4_CONTINUE_AFTER_BREAKPOINT
        if ((ExceptionRecord->ExceptionCode == STATUS_BREAKPOINT) &&
            (ExceptionRecord->ExceptionInformation[0] == BREAKPOINT_BREAK))
        {
            /* The bug check breaks with DbgBreakPointWithStatus (status in
               R4) before and after displaying: stay on its screen */
            if (Context.Fir == (ULONG_PTR)RtlpBreakWithStatusInstruction)
            {
                /* Report at the first break: the bug check display between
                   the two may itself hang (a bug check raised with the
                   debugger lock held, for example) */
                if (Context.R4 == DBG_STATUS_BUGCHECK_FIRST)
                {
                    sprintf(Buffer, "*** STOP: 0x%08lx (0x%08lx, 0x%08lx, 0x%08lx, 0x%08lx)\n",
                            KiBugCheckData[0], KiBugCheckData[1], KiBugCheckData[2],
                            KiBugCheckData[3], KiBugCheckData[4]);
                    KiSh4Report(Buffer);
                    KiSh4ReportStack(Context.R15);
                    KiSh4ReportFaults();
                    Context.Fir += KD_BREAKPOINT_SIZE;
                    goto Handled;
                }
                if (Context.R4 == DBG_STATUS_BUGCHECK_SECOND)
                {
                    KiSh4Report("*** System halted\n");
                    _disable();
                    for (;;);
                }
            }

            /* Straight to the debug port: the debugger itself may be the
               code that broke */
            sprintf(Buffer, "*** Breakpoint at %08lx, called from %08lx (R4 %08lx): continuing\n",
                    Context.Fir, Context.PR, Context.R4);
            KiSh4EarlyPrint(Buffer);

            /* A failed assertion: RtlAssert keeps its arguments (expression,
               file, line, message) in preserved registers. Debugger output
               is buffered, so show them here, then stop on the first one. */
            if ((Context.PR >= (ULONG_PTR)RtlAssert) &&
                (Context.PR < (ULONG_PTR)RtlAssert + 0x200))
            {
                KiSh4ReportAssertion(&Context);
                _disable();
                for (;;);
            }

            Context.Fir += KD_BREAKPOINT_SIZE;
            goto Handled;
        }
#endif

        /* Check if this is a first-chance exception */
        if (FirstChance != FALSE)
        {
            /* Break into the debugger for the first time */
            if (KiDebugRoutine(TrapFrame,
                               ExceptionFrame,
                               ExceptionRecord,
                               &Context,
                               PreviousMode,
                               FALSE))
            {
                /* Exception was handled */
                goto Handled;
            }

            /* If the Debugger couldn't handle it, dispatch the exception */
            if (RtlDispatchException(ExceptionRecord, &Context)) goto Handled;
        }

        /* This is a second-chance exception, only for the debugger */
        if (KiDebugRoutine(TrapFrame,
                           ExceptionFrame,
                           ExceptionRecord,
                           &Context,
                           PreviousMode,
                           TRUE))
        {
            /* Exception was handled */
            goto Handled;
        }

        /* SH-4 bring-up: the registers of the context that failed, and the
           return addresses on its stack (not the bug check's) */
        DPRINT1("Kernel exception %lx at %08lx: PR %08lx SR %08lx GBR %08lx\n",
                ExceptionRecord->ExceptionCode, TrapFrame->Spc, TrapFrame->PR,
                TrapFrame->Ssr, TrapFrame->GBR);
        DPRINT1("  R0 %08lx R1 %08lx R2 %08lx R3 %08lx R4 %08lx R5 %08lx R6 %08lx R7 %08lx\n",
                TrapFrame->R0, TrapFrame->R1, TrapFrame->R2, TrapFrame->R3,
                TrapFrame->R4, TrapFrame->R5, TrapFrame->R6, TrapFrame->R7);
        DPRINT1("  R8 %08lx R9 %08lx R10 %08lx R11 %08lx R12 %08lx R13 %08lx R14 %08lx R15 %08lx\n",
                TrapFrame->R8, TrapFrame->R9, TrapFrame->R10, TrapFrame->R11,
                TrapFrame->R12, TrapFrame->R13, TrapFrame->R14, TrapFrame->R15);
        KiSh4ReportStack(TrapFrame->R15);

        /* Third strike; you're out */
        KeBugCheckEx(KMODE_EXCEPTION_NOT_HANDLED,
                     ExceptionRecord->ExceptionCode,
                     (ULONG_PTR)ExceptionRecord->ExceptionAddress,
                     (ULONG_PTR)TrapFrame,
                     0);
    }
    else
    {
        /* User mode exception, was it first-chance? */
        if (FirstChance)
        {
            if ((ExceptionRecord->ExceptionCode == STATUS_ACCESS_VIOLATION) ||
                (ExceptionRecord->ExceptionCode == STATUS_DATATYPE_MISALIGNMENT) ||
                (ExceptionRecord->ExceptionCode == STATUS_ILLEGAL_INSTRUCTION) ||
                ((ExceptionRecord->ExceptionCode == STATUS_BREAKPOINT) &&
                 (!ExceptionRecord->NumberParameters ||
                  (ExceptionRecord->ExceptionInformation[0] == BREAKPOINT_BREAK))))
            {
                KiSh4ReportUserFault(ExceptionRecord, &Context);

                /* Diagnostic: the stack pages, where a value went stale */
                MmSh4ReportUserPage((PVOID)Context.R15);
                MmSh4ReportUserPage((PVOID)(Context.R15 + PAGE_SIZE));
            }
            else
            {
                KiSh4ReportRaisedException(ExceptionRecord, &Context);
            }

            /*
             * Break into the kernel debugger unless a user mode debugger
             * is present or user mode exceptions are ignored, except if this
             * is a debug service which we must always pass to KD
             */
            if ((!(PsGetCurrentProcess()->DebugPort) &&
                 !(KdIgnoreUmExceptions)) ||
                 (KdIsThisAKdTrap(ExceptionRecord,
                                  &Context,
                                  PreviousMode)))
            {
                /* Call the kernel debugger */
                if (KiDebugRoutine(TrapFrame,
                                   ExceptionFrame,
                                   ExceptionRecord,
                                   &Context,
                                   PreviousMode,
                                   FALSE))
                {
                    /* Exception was handled */
                    goto Handled;
                }
            }

            /* Forward exception to user mode debugger */
            if (DbgkForwardException(ExceptionRecord, TRUE, FALSE)) return;

            /* Set up the user-stack */
DispatchToUser:
            _SEH2_TRY
            {
                ULONG Size;
                ULONG_PTR Stack, NewStack;

                /* Align context size and get stack pointer (r1 in a gUSA
                   sequence: the context keeps R15 to restart it) */
                Size = (sizeof(CONTEXT) + 7) & ~7;
                Stack = (KiSh4UserStackPointer(TrapFrame) & ~7) - Size;

                /* Probe stack and copy Context */
                ProbeForWrite((PVOID)Stack, Size, sizeof(ULONG));
                RtlCopyMemory((PVOID)Stack, &Context, sizeof(CONTEXT));

                /* Align exception record size and get stack pointer */
                Size = (sizeof(EXCEPTION_RECORD) -
                       (EXCEPTION_MAXIMUM_PARAMETERS -
                        ExceptionRecord->NumberParameters) *
                       sizeof(ULONG) + 7) & ~7;
                NewStack = Stack - Size;

                /* Probe stack and copy exception record */
                ProbeForWrite((PVOID)NewStack, Size, sizeof(ULONG));
                RtlCopyMemory((PVOID)NewStack, ExceptionRecord, Size);

                /* Call the user-mode dispatcher with both pointers */
                TrapFrame->R15 = NewStack;
                TrapFrame->R4 = NewStack;
                TrapFrame->R5 = Stack;
                TrapFrame->Spc = (ULONG)(ULONG_PTR)KeUserExceptionDispatcher;

                /* Dispatch exception to user-mode */
                _SEH2_YIELD(return);
            }
            _SEH2_EXCEPT((RtlCopyMemory(&LocalExceptRecord, _SEH2_GetExceptionInformation()->ExceptionRecord, sizeof(EXCEPTION_RECORD)), EXCEPTION_EXECUTE_HANDLER))
            {
                /* Check if we got a stack overflow and raise that instead */
                if ((NTSTATUS)LocalExceptRecord.ExceptionCode ==
                    STATUS_STACK_OVERFLOW)
                {
                    /* Copy the exception address and record */
                    LocalExceptRecord.ExceptionAddress =
                        ExceptionRecord->ExceptionAddress;
                    RtlCopyMemory(ExceptionRecord,
                                  (PVOID)&LocalExceptRecord,
                                  sizeof(EXCEPTION_RECORD));

                    /* Do the exception again */
                    _SEH2_YIELD(goto DispatchToUser);
                }
            }
            _SEH2_END;
        }

        /* Try second chance */
        if (DbgkForwardException(ExceptionRecord, TRUE, TRUE))
        {
            /* Handled, get out */
            return;
        }
        else if (DbgkForwardException(ExceptionRecord, FALSE, TRUE))
        {
            /* Handled, get out */
            return;
        }

        /* 3rd strike, kill the process */
        DPRINT1("Kill %.16s, ExceptionCode: %lx, ExceptionAddress: %p, P0: %lx, P1: %lx\n",
                PsGetCurrentProcess()->ImageFileName,
                ExceptionRecord->ExceptionCode,
                ExceptionRecord->ExceptionAddress,
                ExceptionRecord->ExceptionInformation[0],
                ExceptionRecord->ExceptionInformation[1]);
        DPRINT1(" PR %08lx r0 %08lx r1 %08lx r2 %08lx r3 %08lx r4 %08lx r5 %08lx r6 %08lx r7 %08lx\n"
                " r8 %08lx r9 %08lx r10 %08lx r11 %08lx r12 %08lx r13 %08lx r14 %08lx r15 %08lx\n"
                " gbr %08lx sr %08lx\n",
                Context.PR, Context.R0, Context.R1, Context.R2, Context.R3,
                Context.R4, Context.R5, Context.R6, Context.R7,
                Context.R8, Context.R9, Context.R10, Context.R11,
                Context.R12, Context.R13, Context.R14, Context.R15,
                Context.GBR, Context.Psr);

        ZwTerminateProcess(NtCurrentProcess(), ExceptionRecord->ExceptionCode);
        KeBugCheckEx(KMODE_EXCEPTION_NOT_HANDLED,
                     ExceptionRecord->ExceptionCode,
                     (ULONG_PTR)ExceptionRecord->ExceptionAddress,
                     (ULONG_PTR)TrapFrame,
                     0);
    }

Handled:
    /* Convert the context back into Trap/Exception Frames */
    KeContextToTrapFrame(&Context,
                         ExceptionFrame,
                         TrapFrame,
                         Context.ContextFlags,
                         PreviousMode);
}

/* Build an exception record for a trap and dispatch it (first chance) */
VOID
NTAPI
KiSh4DispatchException(
    _In_ PKTRAP_FRAME TrapFrame,
    _In_ NTSTATUS Code,
    _In_ ULONG Flags,
    _In_ ULONG_PTR Address,
    _In_ ULONG ParameterCount,
    _In_ ULONG_PTR Parameter1,
    _In_ ULONG_PTR Parameter2,
    _In_ ULONG_PTR Parameter3)
{
    EXCEPTION_RECORD ExceptionRecord;

    ExceptionRecord.ExceptionCode = Code;
    ExceptionRecord.ExceptionFlags = Flags;
    ExceptionRecord.ExceptionRecord = NULL;
    ExceptionRecord.ExceptionAddress = (PVOID)Address;
    ExceptionRecord.NumberParameters = ParameterCount;
    ExceptionRecord.ExceptionInformation[0] = Parameter1;
    ExceptionRecord.ExceptionInformation[1] = Parameter2;
    ExceptionRecord.ExceptionInformation[2] = Parameter3;

    KiDispatchException(&ExceptionRecord,
                        NULL,
                        TrapFrame,
                        KiGetPreviousMode(TrapFrame),
                        TRUE);
}

/* EOF */
