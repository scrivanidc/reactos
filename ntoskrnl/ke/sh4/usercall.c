/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     User-mode APCs, user exceptions and user-mode callbacks
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * User-mode APC dispatcher interface: R15 points to the CONTEXT to resume
 * with (NtContinue), R4 = NormalContext, R5 = SystemArgument1,
 * R6 = SystemArgument2, R7 = NormalRoutine.
 *
 * User-mode callbacks (KeUserModeCallback, used by win32k): see
 * KSH4_CALLOUT_FRAME in ki_sh4.h. The callback enters ntdll's
 * KiUserCallbackDispatcher with R4 = routine index, R5 = argument (copied
 * to the user stack), R6 = argument length, R15 = below the argument.
 *
 * Kernel stacks are physically contiguous (procsup.c), so they cannot grow
 * where x86 grows them, before a callback. When less than
 * KERNEL_LARGE_STACK_COMMIT is left, the callback runs on a new stack
 * (one more GUI stack, 4 pages, which memory has far more often than the
 * 12 pages a 48 KB stack took): the callout frame stays on the caller's
 * stack, the thread's stack fields describe the new one until
 * NtCallbackReturn, and KeUserModeCallback frees it afterwards. A thread
 * that ends inside callbacks leaves them to KiSh4FreeCallbackStacks.
 */

#include <ntoskrnl.h>
#include "ki_sh4.h"

#define NDEBUG
#include <debug.h>

/* Size of a large (GUI) stack, also of the stacks callbacks switch to */
extern ULONG MmLargeStackSize;

/* FUNCTIONS *****************************************************************/

/*
 * A thread goes back to user mode with the FPU enabled only if the FPU
 * registers hold its state (Prcb->FpuThread); any other thread gets
 * SR.FD, so that its first FPU instruction loads its own state instead of
 * using, and changing, another thread's. Interrupts disabled. The first few
 * returns that needed the bit are reported: none should.
 */
VOID
NTAPI
KiSh4CheckUserFpuEnable(
    _Inout_ PKTRAP_FRAME TrapFrame)
{
    static LONG Reports;
    PKTHREAD Thread = KeGetCurrentThread();

    if ((KeGetCurrentPrcb()->FpuThread == Thread) || (TrapFrame->Ssr & SH4_SR_FD))
        return;

    TrapFrame->Ssr |= SH4_SR_FD;
    if (Reports < 16)
    {
        Reports++;
        DbgPrint("Ke: %.16s thread %p was going back to user mode at %08lx with the FPU "
                 "of another thread enabled: disabled\n",
                 ((PEPROCESS)Thread->ApcState.Process)->ImageFileName, Thread,
                 TrapFrame->Spc);
    }
}

/* Deliver the pending user APCs before a trap returns to user mode */
VOID
NTAPI
KiSh4PrepareUserReturn(
    _Inout_ PKTRAP_FRAME TrapFrame)
{
    PKTHREAD Thread = KeGetCurrentThread();
    KIRQL OldIrql;

    while (Thread->ApcState.UserApcPending)
    {
        KeRaiseIrql(APC_LEVEL, &OldIrql);
        _enable();
        KiDeliverApc(UserMode, NULL, TrapFrame);
        _disable();
        KeLowerIrql(OldIrql);
    }

    KiSh4CheckUserFpuEnable(TrapFrame);
}

VOID
NTAPI
KiInitializeUserApc(IN PKEXCEPTION_FRAME ExceptionFrame,
                    IN PKTRAP_FRAME TrapFrame,
                    IN PKNORMAL_ROUTINE NormalRoutine,
                    IN PVOID NormalContext,
                    IN PVOID SystemArgument1,
                    IN PVOID SystemArgument2)
{
    CONTEXT Context;
    ULONG_PTR Stack;
    ULONG ContextLength;
    EXCEPTION_RECORD SehExceptRecord;

    /* Build the user mode context */
    Context.ContextFlags = CONTEXT_FULL;
    KeTrapFrameToContext(TrapFrame, ExceptionFrame, &Context);

    _SEH2_TRY
    {
        /* Setup the context on the user stack, 8-byte aligned (below r1 in
           a gUSA sequence: the context keeps R15 to restart it) */
        ContextLength = (sizeof(CONTEXT) + 7) & ~7;
        Stack = (ULONG_PTR)(KiSh4UserStackPointer(TrapFrame) & ~7) - ContextLength;

        /* Make sure the stack is valid, and copy the context */
        ProbeForWrite((PVOID)Stack, ContextLength, sizeof(ULONG));
        RtlCopyMemory((PVOID)Stack, &Context, sizeof(CONTEXT));

        /* Setup the trap frame when we return to user mode */
        TrapFrame->R4 = (ULONG)(ULONG_PTR)NormalContext;
        TrapFrame->R5 = (ULONG)(ULONG_PTR)SystemArgument1;
        TrapFrame->R6 = (ULONG)(ULONG_PTR)SystemArgument2;
        TrapFrame->R7 = (ULONG)(ULONG_PTR)NormalRoutine;
        TrapFrame->R15 = Stack;
        TrapFrame->Spc = (ULONG)(ULONG_PTR)KeUserApcDispatcher;
    }
    _SEH2_EXCEPT((RtlCopyMemory(&SehExceptRecord, _SEH2_GetExceptionInformation()->ExceptionRecord, sizeof(EXCEPTION_RECORD)), EXCEPTION_EXECUTE_HANDLER))
    {
        /* Dispatch the exception */
        SehExceptRecord.ExceptionAddress = (PVOID)TrapFrame->Spc;
        KiDispatchException(&SehExceptRecord,
                            ExceptionFrame,
                            TrapFrame,
                            UserMode,
                            TRUE);
    }
    _SEH2_END;
}

NTSTATUS
NTAPI
KeRaiseUserException(IN NTSTATUS ExceptionCode)
{
    ULONG OldPc;
    PTEB Teb = KeGetCurrentThread()->Teb;
    PKTRAP_FRAME TrapFrame = KeGetCurrentThread()->TrapFrame;

    /* Make sure we can access the TEB */
    _SEH2_TRY
    {
        /* Set the exception code */
        Teb->ExceptionCode = ExceptionCode;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        /* Return the exception code */
        _SEH2_YIELD(return _SEH2_GetExceptionCode());
    }
    _SEH2_END;

    /* Get the old PC */
    OldPc = TrapFrame->Spc;

    /* Change it to the user-mode dispatcher */
    TrapFrame->Spc = (ULONG_PTR)KeRaiseUserExceptionDispatcher;

    /* Return the old PC */
    return (NTSTATUS)OldPc;
}

/* Room a callback needs on the kernel stack, for its own system calls:
   below that it gets a new stack. Without one (no memory), the callback
   still runs on what is left down to the minimum. */
#define KI_SH4_CALLBACK_STACK_RESERVE   KERNEL_LARGE_STACK_COMMIT
#define KI_SH4_CALLBACK_STACK_MINIMUM   (8 * 1024)

/* For the memory census: the large stacks callbacks run on now */
LONG KiSh4CallbackStacks;

NTSTATUS
NTAPI
KeUserModeCallback(IN ULONG RoutineIndex,
                   IN PVOID Argument,
                   IN ULONG ArgumentLength,
                   OUT PVOID *Result,
                   OUT PULONG ResultLength)
{
    PKTHREAD Thread = KeGetCurrentThread();
    PKTRAP_FRAME TrapFrame = Thread->TrapFrame;
    PTEB Teb = (PTEB)Thread->Teb;
    KSH4_CALLBACK_INFO Info;
    ULONG_PTR UserStack, StackLeft;
    PVOID NewStack = NULL;
    PEXCEPTION_REGISTRATION_RECORD ExceptionList;
    ULONG GdiBatchCount;
    NTSTATUS Status;
    static ULONG LeakReports;

    ASSERT(KeGetPreviousMode() == UserMode);
    ASSERT(TrapFrame && KiUserTrap(TrapFrame));
    ASSERT(KeGetCurrentIrql() == PASSIVE_LEVEL);

    *Result = NULL;
    *ResultLength = 0;

    /* The callback's system calls use what is left of this stack, or a
       new one */
    StackLeft = (ULONG_PTR)&Info - (ULONG_PTR)Thread->StackLimit;
    if (StackLeft < KI_SH4_CALLBACK_STACK_RESERVE)
    {
        ASSERT(Thread->LargeStack);
        NewStack = MmCreateKernelStack(TRUE, 0);
        if (NewStack)
            InterlockedIncrement(&KiSh4CallbackStacks);
        if (!NewStack && (StackLeft < KI_SH4_CALLBACK_STACK_MINIMUM))
        {
            DPRINT1("KeUserModeCallback: kernel stack exhausted, no new stack\n");
            return STATUS_NO_MEMORY;
        }
    }

    /* Copy the argument to the user stack, below the interrupted code */
    UserStack = (TrapFrame->R15 - ALIGN_UP_BY(ArgumentLength, 8)) & ~(ULONG_PTR)7;
    _SEH2_TRY
    {
        ProbeForWrite((PVOID)UserStack, ArgumentLength + 8, sizeof(ULONG));
        RtlCopyMemory((PVOID)UserStack, Argument, ArgumentLength);

        /* The user-mode exception list, restored after the callback */
        ExceptionList = Teb->NtTib.ExceptionList;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        _SEH2_YIELD(return _SEH2_GetExceptionCode());
    }
    _SEH2_END;

    Info.RoutineIndex = RoutineIndex;
    Info.Argument = (PVOID)UserStack;
    Info.ArgumentLength = ArgumentLength;
    Info.UserStack = UserStack;
    Info.Result = Result;
    Info.ResultLength = ResultLength;
    Info.NewStack = NewStack;
    Status = KiSh4CallUserMode(&Info);

    /* Back on this stack (NtCallbackReturn restored the thread's fields) */
    if (NewStack)
    {
        MmDeleteKernelStack(NewStack, TRUE);
        InterlockedDecrement(&KiSh4CallbackStacks);
    }

    /* GDI calls made by the callback may still sit in the TEB batch (text
       drawn for the kernel through USER32_CALLBACK_LPK, for one): run them
       now, while the DC is in the state the kernel set up. Keep the
       callback's result on the user stack out of reach meanwhile.

       As on x86, the user-mode exception list is the one from before the
       callback: a callback that returned with SEH frames still registered
       (a try block left without unwinding it) would leave the TEB pointing
       into the callback's dead stack, and the next frame the interrupted
       code leaves would follow it (taskmgr: ExceptionList = 1). */
    _SEH2_TRY
    {
        if (Status != STATUS_CALLBACK_POP_STACK)
        {
            if ((Teb->NtTib.ExceptionList != ExceptionList) && (LeakReports < 16))
            {
                LeakReports++;
                DPRINT1("KeUserModeCallback: callback %lu left the exception list at %p (was %p)\n",
                        RoutineIndex, Teb->NtTib.ExceptionList, ExceptionList);
            }
            Teb->NtTib.ExceptionList = ExceptionList;
        }
        GdiBatchCount = Teb->GdiBatchCount;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        GdiBatchCount = 0;
    }
    _SEH2_END;

    if (GdiBatchCount && KeGdiFlushUserBatch)
    {
        TrapFrame->R15 -= 256;
        KeGdiFlushUserBatch();
        TrapFrame->R15 += 256;
    }

    return Status;
}

/*
 * Called by KiSh4CallUserMode with its callout frame: move the thread's
 * initial stack (FPU save area, trap frame) below the frame and leave for
 * KiUserCallbackDispatcher in user mode.
 */
DECLSPEC_NORETURN
VOID
NTAPI
KiSh4EnterCallback(
    _In_ PKSH4_CALLBACK_INFO Info,
    _In_ PKSH4_CALLOUT_FRAME Frame)
{
    PKTHREAD Thread = KeGetCurrentThread();
    PKIPCR Pcr = (PKIPCR)KeGetPcr();
    PKTRAP_FRAME OldTrapFrame = Thread->TrapFrame;
    PKTRAP_FRAME NewTrapFrame;
    PKSH4_FPU_STATE OldFpuState = KeGetFpuState(Thread);

    Frame->OutputBuffer = Info->Result;
    Frame->OutputLength = Info->ResultLength;
    Frame->InitialStack = (ULONG_PTR)Thread->InitialStack;
    Frame->TrapFrame = OldTrapFrame;
    Frame->CallbackStack = Thread->CallbackStack;
    Frame->ExceptionList = Pcr->NtTib.ExceptionList;
    Frame->PreviousMode = Thread->PreviousMode;

    _disable();

    /* Kernel code that owned the FPU keeps its registers in the frame */
    Frame->KernelFpuActive = (Thread->NpxState == KI_SH4_KERNEL_FPU_ACTIVE);
    if (Frame->KernelFpuActive)
    {
        KiSh4SaveFpuState(&Frame->KernelFpu);
        Thread->NpxState = 0;
    }

    /* The user-mode FPU save area moves with the initial stack: below the
       frame, or to the top of the new stack */
    KiSh4FlushFpuState(Thread);
    if (Info->NewStack)
    {
        Frame->StackBase = (ULONG_PTR)Thread->StackBase;
        Thread->StackBase = Info->NewStack;
        Thread->StackLimit = (ULONG_PTR)Info->NewStack - MmLargeStackSize;
        Thread->InitialStack = Info->NewStack;
    }
    else
    {
        Frame->StackBase = 0;
        Thread->InitialStack = (PVOID)((ULONG_PTR)Frame & ~(ULONG_PTR)7);
    }
    RtlCopyMemory(KeGetFpuState(Thread), OldFpuState, sizeof(KSH4_FPU_STATE));

    /* The callback's user context: the interrupted one, entering the
       dispatcher with its arguments */
    NewTrapFrame = KeGetTrapFrame(Thread);
    RtlCopyMemory(NewTrapFrame, OldTrapFrame, sizeof(KTRAP_FRAME));
    NewTrapFrame->R4 = Info->RoutineIndex;
    NewTrapFrame->R5 = (ULONG)(ULONG_PTR)Info->Argument;
    NewTrapFrame->R6 = Info->ArgumentLength;
    NewTrapFrame->R15 = Info->UserStack;
    NewTrapFrame->Spc = (ULONG)(ULONG_PTR)KeUserCallbackDispatcher;
    if (KeGetCurrentPrcb()->FpuThread != Thread)
        NewTrapFrame->Ssr |= SH4_SR_FD;

    Thread->TrapFrame = NewTrapFrame;
    Thread->CallbackStack = Frame;
    Pcr->InitialKernelStack = (ULONG)(ULONG_PTR)KeGetFpuState(Thread);

    KiSh4ExitTrapFrame(NewTrapFrame);
}

NTSTATUS
NTAPI
KiCallUserMode(
    IN PVOID *OutputBuffer,
    IN PULONG OutputLength)
{
    UNREFERENCED_PARAMETER(OutputBuffer);
    UNREFERENCED_PARAMETER(OutputLength);

    /* KeUserModeCallback uses KiSh4CallUserMode */
    return STATUS_NOT_IMPLEMENTED;
}

NTSTATUS
NTAPI
NtCallbackReturn(
    _In_ PVOID Result,
    _In_ ULONG ResultLength,
    _In_ NTSTATUS CallbackStatus)
{
    PKTHREAD Thread = KeGetCurrentThread();
    PKIPCR Pcr = (PKIPCR)KeGetPcr();
    PKSH4_CALLOUT_FRAME Frame = Thread->CallbackStack;
    PKSH4_FPU_STATE CallbackFpuState;

    if (!Frame)
        return STATUS_NO_CALLBACK_ACTIVE;

    /* The result stays in user memory, as on the other architectures */
    *Frame->OutputBuffer = Result;
    *Frame->OutputLength = ResultLength;

    _disable();

    /* The user-mode FPU state goes back to the original save area */
    KiSh4FlushFpuState(Thread);
    CallbackFpuState = KeGetFpuState(Thread);
    Thread->InitialStack = (PVOID)Frame->InitialStack;
    if (Frame->StackBase)
    {
        /* Back to the caller's stack; KeUserModeCallback frees this one */
        Thread->StackBase = (PVOID)Frame->StackBase;
        Thread->StackLimit = Frame->StackBase - MmLargeStackSize;
    }
    RtlCopyMemory(KeGetFpuState(Thread), CallbackFpuState, sizeof(KSH4_FPU_STATE));
    if (KeGetCurrentPrcb()->FpuThread != Thread)
        Frame->TrapFrame->Ssr |= SH4_SR_FD;

    /* The thread state of the caller of KeUserModeCallback */
    Thread->TrapFrame = Frame->TrapFrame;
    Thread->CallbackStack = Frame->CallbackStack;
    Thread->PreviousMode = Frame->PreviousMode;
    Pcr->NtTib.ExceptionList = Frame->ExceptionList;
    Pcr->InitialKernelStack = (ULONG)(ULONG_PTR)KeGetFpuState(Thread);

    if (Frame->KernelFpuActive)
    {
        KiSh4ReleaseFpuOwner();
        KiSh4LoadFpuState(&Frame->KernelFpu);
        Thread->NpxState = KI_SH4_KERNEL_FPU_ACTIVE;
    }

    _enable();
    KiSh4CallbackResume(Frame, CallbackStatus);
}

/*
 * A thread that ended inside callbacks: free the stacks they ran on,
 * innermost first, and leave the thread's own stack in its fields for
 * MmDeleteKernelStack. Each callout frame lies on the stack before the one
 * it switched to, so it is read before that stack is freed.
 */
VOID
NTAPI
KiSh4FreeCallbackStacks(
    _Inout_ PKTHREAD Thread)
{
    PKSH4_CALLOUT_FRAME Frame;
    PVOID Stack;

    for (Frame = Thread->CallbackStack; Frame; Frame = Frame->CallbackStack)
    {
        if (!Frame->StackBase)
            continue;
        Stack = Thread->StackBase;
        Thread->StackBase = (PVOID)Frame->StackBase;
        Thread->StackLimit = Frame->StackBase - MmLargeStackSize;
        MmDeleteKernelStack(Stack, TRUE);
        InterlockedDecrement(&KiSh4CallbackStacks);
    }
    Thread->CallbackStack = NULL;
}

/* EOF */
