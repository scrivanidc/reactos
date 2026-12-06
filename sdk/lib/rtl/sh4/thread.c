/*
 * PROJECT:     ReactOS Run-Time Library
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Thread context initialization for SH-4
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

#include <rtl.h>

#define NDEBUG
#include <debug.h>

/* User-mode SR: register bank 0, interrupts enabled (IMASK 0), FPU off
   until the first floating point instruction (lazy FPU switching) */
#define SH4_SR_USER_INITIAL     0x00008000

/* FPSCR: single precision, round to nearest, denormals flushed to zero */
#define SH4_FPSCR_USER_INITIAL  0x00040000

/*
 * Build the initial context of a user thread: it starts at
 * ThreadStartAddress with ThreadStartParam as its first argument (r4)
 * and the stack pointer at StackBase.
 */
VOID
NTAPI
RtlInitializeContext(
    _In_ HANDLE ProcessHandle,
    _Out_ PCONTEXT ThreadContext,
    _In_opt_ PVOID ThreadStartParam,
    _In_ PTHREAD_START_ROUTINE ThreadStartAddress,
    _In_ PVOID StackBase)
{
    DPRINT("RtlInitializeContext: (hProcess: %p, ThreadContext: %p, StackBase: %p\n",
            ProcessHandle, ThreadContext, StackBase);

    UNREFERENCED_PARAMETER(ProcessHandle);

    RtlZeroMemory(ThreadContext, sizeof(*ThreadContext));

    /* First argument register */
    ThreadContext->R4 = (ULONG)(ULONG_PTR)ThreadStartParam;

    /* Control registers */
    ThreadContext->Fir = (ULONG)(ULONG_PTR)ThreadStartAddress;
    ThreadContext->R15 = (ULONG)(ULONG_PTR)StackBase;
    ThreadContext->Psr = SH4_SR_USER_INITIAL;
    ThreadContext->Fpscr = SH4_FPSCR_USER_INITIAL;

    ThreadContext->ContextFlags = CONTEXT_CONTROL |
                                  CONTEXT_INTEGER |
                                  CONTEXT_FLOATING_POINT;


}

/* EOF */
