/*
 * PROJECT:     ReactOS vcruntime library
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Implementation of _setjmp and __longjmp_noframe for SH-4
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * _JUMP_BUFFER (vcruntime/setjmp.h): Frame, R8-R15, Pr, Gbr, Fpscr,
 * Fr12-Fr15. Frame is the SEH registration current at setjmp time, read
 * from ((PNT_TIB)GBR)->ExceptionList, which works in user mode (TEB) and in
 * kernel mode (PCR). Kernel-mode builds (-m4-single-only) never touch the
 * FPU, which is disabled in kernel mode.
 */

#define JB_FRAME    0
#define JB_R8       4
#define JB_R15      32
#define JB_PR       36
#define JB_GBR      40
#define JB_FPSCR    44
#define JB_FR12     48

    .text
    .align  2

/* int _setjmp(jmp_buf Buffer) */
    .global __setjmp
    .global _setjmp
    .global __setjmpex
__setjmp:
_setjmp:
__setjmpex:
    /* Frame: current exception registration, or 0 without a TIB */
    stc     gbr, r0
    tst     r0, r0
    bt      1f
    mov.l   @r0, r0
1:
    mov.l   r0, @(JB_FRAME, r4)

    mov.l   r8, @(JB_R8 + 0, r4)
    mov.l   r9, @(JB_R8 + 4, r4)
    mov.l   r10, @(JB_R8 + 8, r4)
    mov.l   r11, @(JB_R8 + 12, r4)
    mov.l   r12, @(JB_R8 + 16, r4)
    mov.l   r13, @(JB_R8 + 20, r4)
    mov.l   r14, @(JB_R8 + 24, r4)
    mov.l   r15, @(JB_R15, r4)
    sts     pr, r0
    mov.l   r0, @(JB_PR, r4)
    stc     gbr, r0
    mov.l   r0, @(JB_GBR, r4)

#ifndef __SH4_SINGLE_ONLY__
    /* User mode: FPSCR and the callee-saved FR12-FR15 */
    sts     fpscr, r0
    mov.l   r0, @(JB_FPSCR, r4)
    mov     r4, r1
    add     #(JB_FR12 + 16), r1
    fmov.s  fr15, @-r1
    fmov.s  fr14, @-r1
    fmov.s  fr13, @-r1
    fmov.s  fr12, @-r1
#endif

    rts
    mov     #0, r0

/* void __longjmp_noframe(const _JUMP_BUFFER *Buffer, int Value) */
    .global ___longjmp_noframe
___longjmp_noframe:
    mov.l   @(JB_R8 + 0, r4), r8
    mov.l   @(JB_R8 + 4, r4), r9
    mov.l   @(JB_R8 + 8, r4), r10
    mov.l   @(JB_R8 + 12, r4), r11
    mov.l   @(JB_R8 + 16, r4), r12
    mov.l   @(JB_R8 + 20, r4), r13
    mov.l   @(JB_R8 + 24, r4), r14
    mov.l   @(JB_R15, r4), r15
    mov.l   @(JB_PR, r4), r0
    lds     r0, pr

#ifndef __SH4_SINGLE_ONLY__
    mov.l   @(JB_FPSCR, r4), r0
    lds     r0, fpscr
    mov     r4, r1
    add     #JB_FR12, r1
    fmov.s  @r1+, fr12
    fmov.s  @r1+, fr13
    fmov.s  @r1+, fr14
    fmov.s  @r1+, fr15
#endif

    /* setjmp returns Value (never 0, enforced by longjmp) */
    rts
    mov     r5, r0

/* EOF */
