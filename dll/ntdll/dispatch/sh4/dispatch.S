/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     User-mode entry points the kernel calls into (SH-4)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * KiUserExceptionDispatcher, KiRaiseUserExceptionDispatcher and
 * KiUserCallbackDispatcher are the C versions in dispatch/dispatch.c: the
 * kernel enters them with their arguments in R4/R5 (ke/sh4/exp.c).
 */

    .text

/*
 * VOID KiUserApcDispatcher(...)
 * Entered from KiInitializeUserApc (ke/sh4/usercall.c) with
 *   R4 = NormalContext, R5 = SystemArgument1, R6 = SystemArgument2,
 *   R7 = NormalRoutine, R15 = the CONTEXT to resume (on the user stack).
 * Calls NormalRoutine(NormalContext, SystemArgument1, SystemArgument2) with
 * R8 = the CONTEXT (LdrInitializeThunk reads it), then resumes the context,
 * testing for more APCs.
 */
    .global _KiUserApcDispatcher
    .align  2
_KiUserApcDispatcher:
    mov     r15, r8                 /* The CONTEXT, preserved across the call */
    jsr     @r7
    nop

    mov     r8, r4                  /* NtContinue(Context, TRUE) */
    mov.l   NtContinue, r0
    jsr     @r0
    mov     #1, r5

    /* Only reached if NtContinue failed: raise its status */
1:
    mov.l   RtlRaiseStatus, r1
    jsr     @r1
    mov     r0, r4
    bra     1b
    nop

/*
 * VOID LdrInitializeThunk(PVOID NormalContext, PVOID SystemArgument1,
 *                         PVOID SystemArgument2)
 * The normal routine of the first user APC of every thread: LdrpInit gets
 * the CONTEXT that KiUserApcDispatcher holds in R8 in place of the normal
 * context, like i386 passes it from the stack.
 */
    .global _LdrInitializeThunk
    .align  2
_LdrInitializeThunk:
    mov.l   LdrpInit, r0
    jmp     @r0                     /* LdrpInit(Context, Argument1, Argument2) */
    mov     r8, r4

    .align  2
NtContinue:
    .long   _NtContinue
RtlRaiseStatus:
    .long   _RtlRaiseStatus
LdrpInit:
    .long   _LdrpInit

/* EOF */
