/*
 * PROJECT:     ReactOS Run-Time Library
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     RtlCaptureContext for SH-4
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * CONTEXT layout (xdk/sh4/ke.h): ContextFlags, R0-R13, MACH, MACL, GBR,
 * R14, R15, PR, Fir, Psr, Fpscr, Fpul, FRegs[16], xFRegs[16], debug.
 */

#define CONTEXT_SH4             0x000000C0
#define CONTEXT_CONTROL         (CONTEXT_SH4 | 0x01)
#define CONTEXT_INTEGER         (CONTEXT_SH4 | 0x02)

#define CxContextFlags          0x00
#define CxR0                    0x04
#define CxMach                  0x3C
#define CxR14                   0x48

    .text
    .align  2

/*
 * VOID NTAPI RtlCaptureContext(PCONTEXT ContextRecord)
 * The captured state is the caller's, right after the call returns:
 * Fir = return address, R15 = the caller's stack pointer. The FPU state is
 * not captured (the FPU is disabled in kernel mode), and the status
 * register can only be read in kernel mode.
 */
    .global _RtlCaptureContext
_RtlCaptureContext:
    mov.l   r0, @(CxR0 + 0x00, r4)
    mov.l   r1, @(CxR0 + 0x04, r4)
    mov.l   r2, @(CxR0 + 0x08, r4)
    mov.l   r3, @(CxR0 + 0x0C, r4)
    mov.l   r4, @(CxR0 + 0x10, r4)
    mov.l   r5, @(CxR0 + 0x14, r4)
    mov.l   r6, @(CxR0 + 0x18, r4)
    mov.l   r7, @(CxR0 + 0x1C, r4)
    mov.l   r8, @(CxR0 + 0x20, r4)
    mov.l   r9, @(CxR0 + 0x24, r4)
    mov.l   r10, @(CxR0 + 0x28, r4)
    mov.l   r11, @(CxR0 + 0x2C, r4)
    mov.l   r12, @(CxR0 + 0x30, r4)
    mov.l   r13, @(CxR0 + 0x34, r4)

    /* MACH, MACL, GBR, R14, R15, PR, Fir, Psr from CxMach on */
    mov     r4, r1
    add     #CxMach, r1
    sts     mach, r0
    mov.l   r0, @(0x00, r1)
    sts     macl, r0
    mov.l   r0, @(0x04, r1)
    stc     gbr, r0
    mov.l   r0, @(0x08, r1)
    mov.l   r14, @(0x0C, r1)
    mov.l   r15, @(0x10, r1)
    sts     pr, r0
    mov.l   r0, @(0x14, r1)         /* PR */
    mov.l   r0, @(0x18, r1)         /* Fir: execution resumes at the caller */
#ifdef __SH4_SINGLE_ONLY__
    stc     sr, r0                  /* Kernel-mode build */
#else
    mov     #0, r0
#endif
    mov.l   r0, @(0x1C, r1)         /* Psr */

    mov.l   ContextFlags, r0
    mov.l   r0, @(CxContextFlags, r4)

    /* r0 and r1 were clobbered after being stored: reload them */
    mov.l   @(CxR0 + 0x00, r4), r0
    rts
    mov.l   @(CxR0 + 0x04, r4), r1

    .align  2
ContextFlags:
    .long   CONTEXT_CONTROL | CONTEXT_INTEGER

/*
 * VOID NTAPI RtlUnwind(PVOID TargetFrame, PVOID TargetIp,
 *                      PEXCEPTION_RECORD ExceptionRecord, PVOID ReturnValue)
 * Captures the context of a return from RtlUnwind to its caller (preserved
 * registers, caller stack pointer, Fir = PR) and calls
 * RtlpUnwindWithContext (i386/except.c), which leaves through ZwContinue
 * with R0 = ReturnValue. The fifth argument goes on the stack (Renesas ABI).
 */
#define CONTEXT_SIZE            0x110
#define UNWIND_FRAME            (CONTEXT_SIZE + 8)  /* argument 5 + padding */

    .global _RtlUnwind
_RtlUnwind:
    mov     r15, r3                 /* Caller stack pointer */
    mov.l   UnwindFrame, r0
    sub     r0, r15
    mov     r15, r2
    add     #8, r2                  /* r2 = CONTEXT */

    mov.l   r4, @(CxR0 + 0x10, r2)
    mov.l   r5, @(CxR0 + 0x14, r2)
    mov.l   r6, @(CxR0 + 0x18, r2)
    mov.l   r7, @(CxR0 + 0x1C, r2)
    mov.l   r8, @(CxR0 + 0x20, r2)
    mov.l   r9, @(CxR0 + 0x24, r2)
    mov.l   r10, @(CxR0 + 0x28, r2)
    mov.l   r11, @(CxR0 + 0x2C, r2)
    mov.l   r12, @(CxR0 + 0x30, r2)
    mov.l   r13, @(CxR0 + 0x34, r2)

    mov     r2, r1
    add     #CxMach, r1
    sts     mach, r0
    mov.l   r0, @(0x00, r1)
    sts     macl, r0
    mov.l   r0, @(0x04, r1)
    stc     gbr, r0
    mov.l   r0, @(0x08, r1)
    mov.l   r14, @(0x0C, r1)
    mov.l   r3, @(0x10, r1)         /* R15 */
    sts     pr, r0
    mov.l   r0, @(0x14, r1)         /* PR */
    mov.l   r0, @(0x18, r1)         /* Fir: return to the caller */
#ifdef __SH4_SINGLE_ONLY__
    stc     sr, r0
#else
    mov     #0, r0
#endif
    mov.l   r0, @(0x1C, r1)         /* Psr */
    mov.l   UnwindContextFlags, r0
    mov.l   r0, @(CxContextFlags, r2)

    mov.l   r2, @r15                /* Argument 5: the context */
    mov.l   UnwindWithContext, r0
    jsr     @r0
    nop

    /* Not reached (the unwind ends in ZwContinue or ZwRaiseException) */
    mov     r15, r1
    add     #8, r1
    add     #CxMach, r1
    mov.l   @(0x14, r1), r0
    lds     r0, pr
    mov.l   UnwindFrame, r0
    rts
    add     r0, r15

    .align  2
UnwindFrame:
    .long   UNWIND_FRAME
UnwindWithContext:
    .long   _RtlpUnwindWithContext
UnwindContextFlags:
    .long   CONTEXT_CONTROL | CONTEXT_INTEGER

/* EOF */
