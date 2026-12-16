/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     PSEH2 (GCC, frame based) register helpers for SH-4
 * COPYRIGHT:   Copyright 2008 KJK::Hyperion (i386 original)
 *              Copyright 2026 ReactOS SH-4 port contributors
 *
 * _SEH2EnterHandleTrylevel works like setjmp: it records where its caller
 * resumes (PR) and the registers a call preserves (Renesas ABI: r8-r14,
 * the stack pointer r15, MACH and MACL), and returns 0. __SEH2Handle
 * restores them and resumes there with r0 = 1, entering the __except
 * block. The layout is _SEH2HandleTryLevel_t (include/pseh/pseh2.h):
 *
 *   0 ST_Next   4 ST_Filter   8 ST_Body (resume address)
 *  12 r15      16 r8 ... 40 r14      44 MACH   48 MACL
 *
 * and _SEH2Frame_t has SF_TopTryLevel at offset 8.
 */

    .text

/* int _SEH2EnterHandleTrylevel(_SEH2Frame_t *Frame,
                                _SEH2HandleTryLevel_t *TryLevel, void *Handle) */
    .global __SEH2EnterHandleTrylevel
    .align  2
__SEH2EnterHandleTrylevel:
    sts     pr, r0
    mov.l   r0, @(8, r5)
    mov.l   r15, @(12, r5)
    mov.l   r8, @(16, r5)
    mov.l   r9, @(20, r5)
    mov.l   r10, @(24, r5)
    mov.l   r11, @(28, r5)
    mov.l   r12, @(32, r5)
    mov.l   r13, @(36, r5)
    mov.l   r14, @(40, r5)
    sts     mach, r0
    mov.l   r0, @(44, r5)
    sts     macl, r0
    mov.l   r0, @(48, r5)
    mov.l   r5, @(8, r4)            /* Frame->SF_TopTryLevel = TryLevel */
    rts
    mov     #0, r0

/* int _SEH2EnterFrameAndHandleTrylevel(_SEH2Frame_t *Frame,
                                        _SEH2HandleTryLevel_t *TryLevel,
                                        void *Handle)
   Same, then registers the frame (_SEH2EnterFrameAndTrylevel returns 0) */
    .global __SEH2EnterFrameAndHandleTrylevel
    .align  2
__SEH2EnterFrameAndHandleTrylevel:
    sts     pr, r0
    mov.l   r0, @(8, r5)
    mov.l   r15, @(12, r5)
    mov.l   r8, @(16, r5)
    mov.l   r9, @(20, r5)
    mov.l   r10, @(24, r5)
    mov.l   r11, @(28, r5)
    mov.l   r12, @(32, r5)
    mov.l   r13, @(36, r5)
    mov.l   r14, @(40, r5)
    sts     mach, r0
    mov.l   r0, @(44, r5)
    sts     macl, r0
    mov.l   r0, @(48, r5)
    mov.l   EnterFrameAndTrylevel, r1
    jmp     @r1                     /* Returns to our caller (PR intact) */
    nop

/* DECLSPEC_NORETURN void __SEH2Handle(_SEH2HandleTryLevel_t *TryLevel) */
    .global ___SEH2Handle
    .align  2
___SEH2Handle:
    mov.l   @(16, r4), r8
    mov.l   @(20, r4), r9
    mov.l   @(24, r4), r10
    mov.l   @(28, r4), r11
    mov.l   @(32, r4), r12
    mov.l   @(36, r4), r13
    mov.l   @(40, r4), r14
    mov.l   @(44, r4), r0
    lds     r0, mach
    mov.l   @(48, r4), r0
    lds     r0, macl
    mov.l   @(8, r4), r1
    mov.l   @(12, r4), r15
    jmp     @r1
    mov     #1, r0                  /* The helper "returns" 1 */

/* long __SEH2CallNested(void *Function, void *StaticChain, void *Arg1, void *Arg2)
   Calls a GCC nested function (filter or finally body) with its static
   chain in r3, without running its stack trampoline */
    .global ___SEH2CallNested
    .align  2
___SEH2CallNested:
    mov     r4, r2
    mov     r5, r3
    mov     r6, r4
    jmp     @r2                     /* Returns to our caller (PR intact) */
    mov     r7, r5

/* void __ic_invalidate(void *Address)
   GCC calls this after writing a nested function trampoline so that the
   instruction cache sees it. The PSEH handler decodes trampolines instead
   of running them (__SEH2CallNested), and the libgcc version writes the
   instruction cache address array, which needs privileged mode: nothing
   to do. */
    .global ___ic_invalidate
    .align  2
___ic_invalidate:
    rts
    nop

#ifdef _SEH2_SH4_CHECK_FRAMES
/* void _SEH2LeaveFrame(void), with the bring-up check of
   framebased-gcchack.c: the head must be aligned and not below the
   caller's stack pointer (r15 on entry: SH calls do not push), else
   _SEH2Sh4ReportLeave(caller, head, sp) reports it; then the head is
   popped as before (a bad one faults here, as it did) */
    .global __SEH2LeaveFrame
    .align  2
__SEH2LeaveFrame:
    stc     gbr, r1
    mov.l   @r1, r2                 /* The head */
    mov     r2, r0
    tst     #3, r0
    bf      1f
    cmp/hs  r15, r2                 /* T = head >= sp (unsigned) */
    bf      1f
2:
    mov.l   @r2, r2                 /* head = head->SER_Prev */
    rts
    mov.l   r2, @r1
1:
    mov     r15, r6                 /* The caller's stack pointer */
    sts.l   pr, @-r15
    sts     pr, r4                  /* The caller */
    mov     r2, r5
    mov.l   ReportLeave, r0
    jsr     @r0
    nop
    lds.l   @r15+, pr
    stc     gbr, r1
    bra     2b
    mov.l   @r1, r2

    .align  2
ReportLeave:
    .long   __SEH2Sh4ReportLeave
#endif

    .align  2
EnterFrameAndTrylevel:
    .long   __SEH2EnterFrameAndTrylevel
