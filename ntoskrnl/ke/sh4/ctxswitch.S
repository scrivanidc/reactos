/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Thread context switching
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Same split as ke/i386: the assembly saves and restores the preserved
 * registers around a switch frame (KSWITCHFRAME, ki_sh4.h), the C code in
 * thrdini.c does the rest (KiSwapContextEntry/KiSwapContextExit).
 */

/* KSWITCHFRAME (checked in ki_sh4.h) */
#define SWITCH_FRAME_HEADER     0x08    /* ExceptionList, ApcBypassDisable */
#define SWITCH_FRAME_FPU_HALF   0x44    /* KernelFpu: 0x88 bytes, two steps */

    .text
    .align  2

/*
 * BOOLEAN FASTCALL KiSwapContext(KIRQL WaitIrql, PKTHREAD CurrentThread)
 * Switches to Prcb->CurrentThread (already set by the caller). Returns,
 * once another thread switches back to this one, whether kernel APCs must
 * be delivered.
 */
    .global _KiSwapContext
_KiSwapContext:
    add     #-SWITCH_FRAME_FPU_HALF, r15    /* KernelFpu, filled in C */
    add     #-SWITCH_FRAME_FPU_HALF, r15
    sts.l   pr, @-r15
    sts.l   macl, @-r15
    sts.l   mach, @-r15
    mov.l   r14, @-r15
    mov.l   r13, @-r15
    mov.l   r12, @-r15
    mov.l   r11, @-r15
    mov.l   r10, @-r15
    mov.l   r9, @-r15
    mov.l   r8, @-r15
    add     #-SWITCH_FRAME_HEADER, r15

    /* KiSwapContextEntry(SwitchFrame, OldThread, WaitIrql), no return:
       it leaves through KiSwitchThreads on the new thread's stack */
    mov     r4, r6
    mov     r15, r4
    mov.l   SwapContextEntry, r0
    jmp     @r0
    nop

/*
 * VOID FASTCALL KiSwitchThreads(PKTHREAD OldThread, PVOID NewKernelStack)
 * Loads the stack of the new thread, finishes the switch in C and returns
 * into the KiSwapContext call of the new thread (or into KiThreadStartup
 * for a thread that never ran).
 */
    .global _KiSwitchThreads
_KiSwitchThreads:
    mov     r5, r15

    /* KiSwapContextExit(OldThread, SwitchFrame) -> r0 = APC pending */
    mov.l   SwapContextExit, r0
    jsr     @r0
    nop

    add     #SWITCH_FRAME_HEADER, r15
    mov.l   @r15+, r8
    mov.l   @r15+, r9
    mov.l   @r15+, r10
    mov.l   @r15+, r11
    mov.l   @r15+, r12
    mov.l   @r15+, r13
    mov.l   @r15+, r14
    lds.l   @r15+, mach
    lds.l   @r15+, macl
    lds.l   @r15+, pr
    add     #SWITCH_FRAME_FPU_HALF, r15     /* KernelFpu */
    rts
    add     #SWITCH_FRAME_FPU_HALF, r15

/*
 * VOID FASTCALL KiRetireDpcListInDpcStack(PKPRCB Prcb, PVOID DpcStack)
 * Runs KiRetireDpcList(Prcb) on the DPC stack.
 */
    .global _KiRetireDpcListInDpcStack
_KiRetireDpcListInDpcStack:
    sts.l   pr, @-r15
    mov     r15, r1
    mov     r5, r15
    add     #-8, r15                /* Keeps the stack 8-byte aligned */
    mov.l   r1, @r15
    mov.l   RetireDpcList, r0
    jsr     @r0
    nop                             /* r4 = Prcb */
    mov.l   @r15, r15
    lds.l   @r15+, pr
    rts
    nop

/*
 * PVOID NTAPI KeSwitchKernelStack(PVOID StackBase, PVOID StackLimit)
 * Moves the current thread to a new (larger) kernel stack: KiSwitchKernelStack
 * copies the stack and fixes the thread, then the stack pointer moves by the
 * same offset. Returns the old stack base. The callers must not keep
 * pointers into the old stack (the system service dispatcher reloads its
 * trap frame), and must not use R14 as a frame pointer.
 */
    .global _KeSwitchKernelStack
_KeSwitchKernelStack:
    sts.l   pr, @-r15
    mov.l   r4, @-r15               /* StackBase */
    mov.l   SwitchKernelStack, r0
    jsr     @r0                     /* r0 = old stack base */
    nop
    mov.l   @r15+, r1
    sub     r0, r1                  /* Offset = StackBase - OldStackBase */
    add     r1, r15                 /* Same place on the new stack */
    lds.l   @r15+, pr
    rts
    nop

/*
 * NTSTATUS KiSh4CallUserMode(PKSH4_CALLBACK_INFO Info)
 * Saves the preserved registers in a callout frame (KSH4_CALLOUT_FRAME,
 * ki_sh4.h) and enters KiSh4EnterCallback(Info, Frame), which leaves for
 * user mode. Returns the callback status when NtCallbackReturn resumes the
 * frame through KiSh4CallbackResume.
 */
    .global _KiSh4CallUserMode
_KiSh4CallUserMode:
    mov.l   CalloutFrameSize, r0
    sub     r0, r15
    mov.l   r8, @(0x00, r15)
    mov.l   r9, @(0x04, r15)
    mov.l   r10, @(0x08, r15)
    mov.l   r11, @(0x0C, r15)
    mov.l   r12, @(0x10, r15)
    mov.l   r13, @(0x14, r15)
    mov.l   r14, @(0x18, r15)
    sts     mach, r0
    mov.l   r0, @(0x1C, r15)
    sts     macl, r0
    mov.l   r0, @(0x20, r15)
    sts     pr, r0
    mov.l   r0, @(0x24, r15)

    /* The C code runs below the room for the callback's FPU save area and
       trap frame, right under the frame */
    mov     r15, r5
    mov.l   CalloutReserve, r0
    sub     r0, r15
    mov.l   EnterCallback, r0
    jmp     @r0
    nop

/*
 * VOID KiSh4CallbackResume(PKSH4_CALLOUT_FRAME Frame, NTSTATUS Status)
 * Returns from KiSh4CallUserMode with Status, on the stack of the frame.
 */
    .global _KiSh4CallbackResume
_KiSh4CallbackResume:
    mov     r4, r15
    mov.l   @(0x00, r15), r8
    mov.l   @(0x04, r15), r9
    mov.l   @(0x08, r15), r10
    mov.l   @(0x0C, r15), r11
    mov.l   @(0x10, r15), r12
    mov.l   @(0x14, r15), r13
    mov.l   @(0x18, r15), r14
    mov.l   @(0x1C, r15), r0
    lds     r0, mach
    mov.l   @(0x20, r15), r0
    lds     r0, macl
    mov.l   @(0x24, r15), r0
    lds     r0, pr
    mov.l   CalloutFrameSize, r1
    add     r1, r15
    rts
    mov     r5, r0

    .align  2
CalloutFrameSize:
    .long   0xD0
CalloutReserve:
    .long   0x108
EnterCallback:
    .long   _KiSh4EnterCallback
SwitchKernelStack:
    .long   _KiSwitchKernelStack
SwapContextEntry:
    .long   _KiSwapContextEntry
SwapContextExit:
    .long   _KiSwapContextExit
RetireDpcList:
    .long   _KiRetireDpcList

/* EOF */
