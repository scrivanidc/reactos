/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Saving and loading the FPU state of user threads
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The kernel runs with SR.FD = 1 and its code never touches the FPU, so the
 * FPU registers keep the state of Prcb->FpuThread (lazy switching). These
 * routines enable the FPU only for the copy. KSH4_FPU_STATE: Fpscr, Fpul,
 * FRegs[16] (bank 0), XFRegs[16] (bank 1), whatever FPSCR.FR selects.
 */

#define FPU_FPSCR       0x00
#define FPU_FPUL        0x04
#define FPU_FREGS       0x08
#define FPU_XFREGS      0x48

/* Note: "add #imm, Rn" takes a SIGNED 8-bit immediate (-128..127) and the
   assembler truncates larger values without a warning: offsets past 0x7F
   take two adds. */

    .text
    .align  2

/* VOID KiSh4SaveFpuState(PKSH4_FPU_STATE State) */
    .global _KiSh4SaveFpuState
_KiSh4SaveFpuState:
    stc     sr, r3                  /* Enable the FPU */
    mov.l   SrFdClear, r0
    and     r3, r0
    ldc     r0, sr

    sts     fpscr, r2
    mov.l   r2, @(FPU_FPSCR, r4)
    sts     fpul, r0
    mov.l   r0, @(FPU_FPUL, r4)

    /* FR = 0 (bank 0 in fr0-fr15), SZ = 0, PR = 0 for the copies */
    mov     #0, r0
    lds     r0, fpscr

    mov     r4, r1
    add     #(FPU_XFREGS), r1       /* End of FRegs */
    fmov.s  fr15, @-r1
    fmov.s  fr14, @-r1
    fmov.s  fr13, @-r1
    fmov.s  fr12, @-r1
    fmov.s  fr11, @-r1
    fmov.s  fr10, @-r1
    fmov.s  fr9, @-r1
    fmov.s  fr8, @-r1
    fmov.s  fr7, @-r1
    fmov.s  fr6, @-r1
    fmov.s  fr5, @-r1
    fmov.s  fr4, @-r1
    fmov.s  fr3, @-r1
    fmov.s  fr2, @-r1
    fmov.s  fr1, @-r1
    fmov.s  fr0, @-r1

    frchg                           /* Bank 1 */
    mov     r4, r1
    add     #(FPU_XFREGS), r1
    add     #0x40, r1               /* End of XFRegs (State + 0x88) */
    fmov.s  fr15, @-r1
    fmov.s  fr14, @-r1
    fmov.s  fr13, @-r1
    fmov.s  fr12, @-r1
    fmov.s  fr11, @-r1
    fmov.s  fr10, @-r1
    fmov.s  fr9, @-r1
    fmov.s  fr8, @-r1
    fmov.s  fr7, @-r1
    fmov.s  fr6, @-r1
    fmov.s  fr5, @-r1
    fmov.s  fr4, @-r1
    fmov.s  fr3, @-r1
    fmov.s  fr2, @-r1
    fmov.s  fr1, @-r1
    fmov.s  fr0, @-r1
    frchg

    lds     r2, fpscr               /* The registers still hold the state */
    ldc     r3, sr
    rts
    nop

/* VOID KiSh4LoadFpuState(PKSH4_FPU_STATE State) */
    .global _KiSh4LoadFpuState
_KiSh4LoadFpuState:
    stc     sr, r3
    mov.l   SrFdClear, r0
    and     r3, r0
    ldc     r0, sr

    mov     #0, r0
    lds     r0, fpscr

    mov     r4, r1
    add     #FPU_FREGS, r1
    fmov.s  @r1+, fr0
    fmov.s  @r1+, fr1
    fmov.s  @r1+, fr2
    fmov.s  @r1+, fr3
    fmov.s  @r1+, fr4
    fmov.s  @r1+, fr5
    fmov.s  @r1+, fr6
    fmov.s  @r1+, fr7
    fmov.s  @r1+, fr8
    fmov.s  @r1+, fr9
    fmov.s  @r1+, fr10
    fmov.s  @r1+, fr11
    fmov.s  @r1+, fr12
    fmov.s  @r1+, fr13
    fmov.s  @r1+, fr14
    fmov.s  @r1+, fr15

    frchg                           /* r1 now points to XFRegs */
    fmov.s  @r1+, fr0
    fmov.s  @r1+, fr1
    fmov.s  @r1+, fr2
    fmov.s  @r1+, fr3
    fmov.s  @r1+, fr4
    fmov.s  @r1+, fr5
    fmov.s  @r1+, fr6
    fmov.s  @r1+, fr7
    fmov.s  @r1+, fr8
    fmov.s  @r1+, fr9
    fmov.s  @r1+, fr10
    fmov.s  @r1+, fr11
    fmov.s  @r1+, fr12
    fmov.s  @r1+, fr13
    fmov.s  @r1+, fr14
    fmov.s  @r1+, fr15
    frchg

    mov.l   @(FPU_FPUL, r4), r0
    lds     r0, fpul
    mov.l   @(FPU_FPSCR, r4), r0
    lds     r0, fpscr

    ldc     r3, sr
    rts
    nop

    .align  2
SrFdClear:
    .long   ~0x00008000

/* EOF */
