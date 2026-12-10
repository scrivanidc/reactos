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
 */

#include <ntoskrnl.h>
#include "ki_sh4.h"

#define NDEBUG
#include <debug.h>

/* FUNCTIONS *****************************************************************/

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

/* SH-4 bring-up: trace the first callbacks */
static ULONG KiSh4CallbackTraces;

/* Room a callback needs on the kernel stack: its own system calls run there */
#define KI_SH4_CALLBACK_STACK_RESERVE   (8 * 1024)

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
    KSH4_CALLBACK_INFO Info;
    ULONG_PTR UserStack;

    ASSERT(KeGetPreviousMode() == UserMode);
    ASSERT(TrapFrame && KiUserTrap(TrapFrame));
    ASSERT(KeGetCurrentIrql() == PASSIVE_LEVEL);

    *Result = NULL;
    *ResultLength = 0;

    /* The callback's system calls use what is left of this stack */
    if (((ULONG_PTR)&Info - (ULONG_PTR)Thread->StackLimit) < KI_SH4_CALLBACK_STACK_RESERVE)
    {
        DPRINT1("KeUserModeCallback: kernel stack exhausted\n");
        return STATUS_STACK_OVERFLOW;
    }

    /* Copy the argument to the user stack, below the interrupted code */
    UserStack = (TrapFrame->R15 - ALIGN_UP_BY(ArgumentLength, 8)) & ~(ULONG_PTR)7;
    _SEH2_TRY
    {
        ProbeForWrite((PVOID)UserStack, ArgumentLength + 8, sizeof(ULONG));
        RtlCopyMemory((PVOID)UserStack, Argument, ArgumentLength);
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
    return KiSh4CallUserMode(&Info);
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

    /* The user-mode FPU save area moves with the initial stack */
    KiSh4FlushFpuState(Thread);
    Thread->InitialStack = (PVOID)((ULONG_PTR)Frame & ~(ULONG_PTR)7);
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

    /* SH-4 bring-up trace of the first callbacks */
    if (KiSh4CallbackTraces < 400)
    {
        KiSh4CallbackTraces++;
        DPRINT1("CB> t%p #%lu frame %p prev %p PR %lx R14 %lx initial %p trap %p old trap %p\n",
                Thread, Info->RoutineIndex, Frame, Frame->CallbackStack, Frame->Pr,
                Frame->R14, Thread->InitialStack, NewTrapFrame, OldTrapFrame);
    }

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

    if (KiSh4CallbackTraces < 400)
    {
        KiSh4CallbackTraces++;
        DPRINT1("CB< t%p frame %p prev %p PR %lx R14 %lx status %lx SP %p initial %p trap %p\n",
                Thread, Frame, Frame->CallbackStack, Frame->Pr, Frame->R14, CallbackStatus,
                &Frame, Thread->InitialStack, Thread->TrapFrame);
    }

    /* The result stays in user memory, as on the other architectures */
    *Frame->OutputBuffer = Result;
    *Frame->OutputLength = ResultLength;

    _disable();

    /* The user-mode FPU state goes back to the original save area */
    KiSh4FlushFpuState(Thread);
    CallbackFpuState = KeGetFpuState(Thread);
    Thread->InitialStack = (PVOID)Frame->InitialStack;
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

/* EOF */
