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
 * User-mode callbacks (KeUserModeCallback, used by win32k only) come with
 * the GUI subsystem.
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

NTSTATUS
NTAPI
KeUserModeCallback(IN ULONG RoutineIndex,
                   IN PVOID Argument,
                   IN ULONG ArgumentLength,
                   OUT PVOID *Result,
                   OUT PULONG ResultLength)
{
    UNREFERENCED_PARAMETER(RoutineIndex);
    UNREFERENCED_PARAMETER(Argument);
    UNREFERENCED_PARAMETER(ArgumentLength);

    /* Not available before the GUI subsystem is ported. When implemented:
       a callback leaves kernel code that may own the FPU (NpxState, see
       exp.c) for user mode; save that state on this stack and reload it
       (KiSh4ReleaseFpuOwner first) when the callback returns. */
    DPRINT1("KeUserModeCallback(%lu) is not supported on SH-4 yet\n", RoutineIndex);
    *Result = NULL;
    *ResultLength = 0;
    return STATUS_NOT_IMPLEMENTED;
}

NTSTATUS
NTAPI
KiCallUserMode(
    IN PVOID *OutputBuffer,
    IN PULONG OutputLength)
{
    UNREFERENCED_PARAMETER(OutputBuffer);
    UNREFERENCED_PARAMETER(OutputLength);

    return STATUS_NOT_IMPLEMENTED;
}

NTSTATUS
NTAPI
NtCallbackReturn(
    _In_ PVOID Result,
    _In_ ULONG ResultLength,
    _In_ NTSTATUS CallbackStatus)
{
    UNREFERENCED_PARAMETER(Result);
    UNREFERENCED_PARAMETER(ResultLength);
    UNREFERENCED_PARAMETER(CallbackStatus);

    /* No callback can be active (KeUserModeCallback fails) */
    return STATUS_NO_CALLBACK_ACTIVE;
}

/* EOF */
