/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Exception and interrupt entry and exit
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The SH-4 enters every vector with SR.MD = 1, SR.RB = 1 (register bank 1)
 * and SR.BL = 1 (further exceptions reset the CPU), SPC/SSR holding the
 * interrupted PC/SR and SGR holding the interrupted R15. The entry code
 * only uses bank 1 registers until the KTRAP_FRAME is complete, then
 * switches to bank 0, unblocks exceptions and calls the C dispatcher with
 * the trap frame. SR.IMASK stays 15: interrupt routines lower it through
 * HalBeginSystemInterrupt. The FPU is disabled (SR.FD) in kernel mode.
 *
 * Kernel modules use the soft-imask atomic model, so R15 is always a valid
 * stack pointer here. Traps from user mode switch to the kernel stack kept
 * in the PCR (KIPCR.InitialKernelStack).
 */

/* KTRAP_FRAME layout (checked in trapc.c) */
#define KTRAP_FRAME_LENGTH          0x78
#define TF_R0                       0x00
#define TF_R8                       0x20
#define TF_R15                      0x3C
#define TF_PR                       0x40    /* Fields from here are   */
#define TF_MACH                     0x04    /* addressed relative to  */
#define TF_MACL                     0x08    /* TF_PR                  */
#define TF_GBR                      0x0C
#define TF_SPC                      0x10
#define TF_SSR                      0x14
#define TF_EVENT                    0x18
#define TF_TEA                      0x1C
#define TF_TRA                      0x20

/* KIP0PCRADDRESS + FIELD_OFFSET(KIPCR, NtTib) */
#define PCR_NT_TIB                  0x8C00F01C

/* KIP0PCRADDRESS + FIELD_OFFSET(KIPCR, InitialKernelStack) */
#define PCR_INITIAL_KERNEL_STACK    0x8C00F104

/* KIP0PCRADDRESS + FIELD_OFFSET(KIPCR, PrcbData.KeFirstLevelTbFills) */
#define PCR_FIRST_LEVEL_TB_FILLS    0x8C00F664

/* PTE bits copied to PTEL, without the page size bits SZ0 (4) and SZ1 (7),
   which the handler forces to 4 KB */
#define PTEL_HARDWARE_MASK          0x1FFFF16F

#define SH4_PTEL                    0xFF000004
#define SH4_TTB                     0xFF000008
#define SH4_EXPEVT                  0xFF000024
#define SH4_INTEVT                  0xFF000028
#define SH4_TEA                     0xFF00000C
#define SH4_TRA                     0xFF000020

#define SR_BL                       0x10000000
#define SR_RB                       0x20000000
#define SR_FD                       0x00008000
#define SR_IMASK                    0x000000F0

/* Vector table **************************************************************/

    .section .text.vectors, "ax"
    .balign 4096
    .global _KiSh4VectorBase

_KiSh4VectorBase:

    /* VBR + 0x100: general exceptions */
    .org    0x100
    mov.l   Vector100Event, r2
    mov.l   Vector100Dispatch, r3
    mov.l   Vector100Entry, r1
    jmp     @r1
    mov.l   @r2, r2

    .align  2
Vector100Event:
    .long   SH4_EXPEVT
Vector100Dispatch:
    .long   _KiSh4ExceptionDispatch
Vector100Entry:
    .long   KiSh4TrapEntry

    /*
     * VBR + 0x400: TLB miss. Fast refill entirely in bank 1 registers
     * (r0-r7), without a trap frame: walk the two-level tables of the page
     * directory in TTB (P2 addresses: no TLB needed, and uncached like
     * every access to the page tables, see mm/ARM3/sh4/init.c), mark the PTE
     * accessed, load it with ldtlb (PTEH already holds the faulting VPN and
     * the ASID) and return. An invalid PDE or PTE takes the general path,
     * where the memory manager resolves the fault.
     *
     * The store queue area 0xE0000000-0xE07FFFFF is translated through the
     * TLB too: it gets the video RAM (8 MB at 0x05000000) in 1 MB pages,
     * privileged, uncached, without the memory manager. The display driver
     * writes the frame buffer in 32 byte bursts there (dcvideo, framebuf).
     */
    .org    0x400
    mov.l   TlbTeaAddress, r1
    mov.l   @r1, r2                 /* r2 = faulting address */
    mov.l   TlbSqWindowMask, r3
    and     r2, r3
    mov.l   TlbSqArea, r4
    cmp/eq  r4, r3
    bt      TlbStoreQueue
    mov.l   TlbTtbAddress, r1
    mov.l   @r1, r1                 /* r1 = page directory */
    mov     r2, r0
    shlr16  r0
    shlr2   r0
    shlr2   r0                      /* r0 = VA >> 20 */
    mov     #-4, r3
    and     r3, r0                  /* r0 = PDE index * 4 */
    mov.l   @(r0, r1), r4           /* r4 = PDE */
    mov.w   TlbValidBit, r5
    tst     r5, r4
    bt      TlbSlowPath             /* Page table not present */
    mov.l   TlbFrameMask, r6
    and     r6, r4
    mov.l   TlbP2Base, r7
    or      r7, r4                  /* r4 = page table (P2) */
    mov     r2, r0
    shlr8   r0
    shlr2   r0                      /* r0 = VA >> 10 */
    mov.w   TlbPteIndexMask, r3
    and     r3, r0                  /* r0 = PTE index * 4 */
    mov.l   @(r0, r4), r3           /* r3 = PTE */
    tst     r5, r3
    bt      TlbSlowPath             /* Page not present */
    mov.w   TlbAccessedBit, r6
    tst     r6, r3
    bf      1f
    or      r6, r3
    mov.l   r3, @(r0, r4)           /* Record the access in the PTE */
1:
    mov.l   TlbPtelMask, r6
    and     r6, r3
    mov     #0x10, r6
    or      r6, r3                  /* SZ0 = 1, SZ1 = 0: 4 KB page */
    mov.l   TlbPtelAddress, r1
    mov.l   r3, @r1                 /* PTEL = hardware bits of the PTE */
    ldtlb
    nop
    mov.l   TlbFillCounter, r1      /* Prcb->KeFirstLevelTbFills++ */
    mov.l   @r1, r0
    add     #1, r0
    mov.l   r0, @r1
    rte
    nop

TlbStoreQueue:
    mov.l   TlbSqPageMask, r3
    and     r2, r3                  /* r3 = 1 MB page in the window */
    mov.l   TlbSqPtel, r4
    or      r4, r3
    mov.l   TlbPtelAddress, r1
    mov.l   r3, @r1                 /* PTEL = video RAM page */
    ldtlb
    nop
    rte
    nop

TlbSlowPath:
    mov.l   Vector400Event, r2
    mov.l   Vector400Dispatch, r3
    mov.l   Vector400Entry, r1
    jmp     @r1
    mov.l   @r2, r2

    .align  2
TlbTeaAddress:
    .long   SH4_TEA
TlbTtbAddress:
    .long   SH4_TTB
TlbFrameMask:
    .long   0x1FFFF000
TlbP2Base:
    .long   0xA0000000              /* P2 */
TlbPtelMask:
    .long   PTEL_HARDWARE_MASK
TlbPtelAddress:
    .long   SH4_PTEL
TlbFillCounter:
    .long   PCR_FIRST_LEVEL_TB_FILLS
TlbSqWindowMask:
    .long   0xFF800000
TlbSqArea:
    .long   0xE0000000
TlbSqPageMask:
    .long   0x00700000
TlbSqPtel:
    .long   0x05000000 + 0x1B6      /* V, SZ = 1 MB, PR = privileged RW, D, SH */
Vector400Event:
    .long   SH4_EXPEVT
Vector400Dispatch:
    .long   _KiSh4ExceptionDispatch
Vector400Entry:
    .long   KiSh4TrapEntry
TlbValidBit:
    .word   0x0100
TlbAccessedBit:
    .word   0x0200
TlbPteIndexMask:
    .word   0x0FFC

    /* VBR + 0x600: interrupts */
    .org    0x600
    mov.l   Vector600Event, r2
    mov.l   Vector600Dispatch, r3
    mov.l   Vector600Entry, r1
    jmp     @r1
    mov.l   @r2, r2

    .align  2
Vector600Event:
    .long   SH4_INTEVT
Vector600Dispatch:
    .long   _KiSh4InterruptDispatch
Vector600Entry:
    .long   KiSh4TrapEntry

/* Common entry **************************************************************/

    .text
    .align  2

/* In: bank 1, r2 = EXPEVT/INTEVT code, r3 = C dispatcher */
KiSh4TrapEntry:
    stc     ssr, r0

    /* From user mode, switch to the thread's kernel stack */
    mov     r0, r1
    shll    r1
    shll    r1                      /* T = SSR.MD */
    bt      1f
    mov.l   PcrInitialKernelStack, r1
    mov.l   @r1, r15
1:
    add     #-KTRAP_FRAME_LENGTH, r15

    /* Registers shared by both banks */
    mov.l   r8, @(TF_R8 + 0x00, r15)
    mov.l   r9, @(TF_R8 + 0x04, r15)
    mov.l   r10, @(TF_R8 + 0x08, r15)
    mov.l   r11, @(TF_R8 + 0x0C, r15)
    mov.l   r12, @(TF_R8 + 0x10, r15)
    mov.l   r13, @(TF_R8 + 0x14, r15)
    mov.l   r14, @(TF_R8 + 0x18, r15)
    stc     sgr, r1
    mov.l   r1, @(TF_R15, r15)

    /* Bank 0 registers of the interrupted code */
    stc     r0_bank, r1
    mov.l   r1, @(TF_R0 + 0x00, r15)
    stc     r1_bank, r1
    mov.l   r1, @(TF_R0 + 0x04, r15)
    stc     r2_bank, r1
    mov.l   r1, @(TF_R0 + 0x08, r15)
    stc     r3_bank, r1
    mov.l   r1, @(TF_R0 + 0x0C, r15)
    stc     r4_bank, r1
    mov.l   r1, @(TF_R0 + 0x10, r15)
    stc     r5_bank, r1
    mov.l   r1, @(TF_R0 + 0x14, r15)
    stc     r6_bank, r1
    mov.l   r1, @(TF_R0 + 0x18, r15)
    stc     r7_bank, r1
    mov.l   r1, @(TF_R0 + 0x1C, r15)

    /* Control state */
    mov     r15, r4
    add     #TF_PR, r4
    sts     pr, r1
    mov.l   r1, @r4
    sts     mach, r1
    mov.l   r1, @(TF_MACH, r4)
    sts     macl, r1
    mov.l   r1, @(TF_MACL, r4)
    stc     gbr, r1
    mov.l   r1, @(TF_GBR, r4)
    mov.l   PcrNtTib, r1            /* Kernel GBR: the PCR NT_TIB (user GBR */
    ldc     r1, gbr                 /* is the TEB, restored on exit)       */
    stc     spc, r1
    mov.l   r1, @(TF_SPC, r4)
    mov.l   r0, @(TF_SSR, r4)
    mov.l   r2, @(TF_EVENT, r4)
    mov.l   TeaAddress, r1
    mov.l   @r1, r1
    mov.l   r1, @(TF_TEA, r4)
    mov.l   TraAddress, r1
    mov.l   @r1, r1
    shlr2   r1
    mov.l   r1, @(TF_TRA, r4)

    /* Back to bank 0 with exceptions unblocked, interrupts masked and the
       FPU disabled; r8 survives the bank switch */
    mov     r3, r8
    stc     sr, r1
    mov.l   SrEntryClear, r2
    and     r2, r1
    mov.l   SrEntrySet, r2
    or      r2, r1
    ldc     r1, sr

    /* Dispatcher(TrapFrame) */
    jsr     @r8
    mov     r15, r4

    /* Fall through to the exit path */

/* Common exit ***************************************************************/

/* In: r15 = trap frame. Restores the complete state and returns. */
    .global _KiSh4TrapExit
_KiSh4TrapExit:
    /* Block exceptions and switch to bank 1 for the restore */
    mov.l   SrExitSet, r0
    stc     sr, r1
    or      r0, r1
    ldc     r1, sr

    mov     r15, r0
    mov     r15, r4
    add     #TF_PR, r4
    mov.l   @r4, r1
    lds     r1, pr
    mov.l   @(TF_MACH, r4), r1
    lds     r1, mach
    mov.l   @(TF_MACL, r4), r1
    lds     r1, macl
    mov.l   @(TF_GBR, r4), r1
    ldc     r1, gbr
    mov.l   @(TF_SPC, r4), r1
    ldc     r1, spc
    mov.l   @(TF_SSR, r4), r1
    ldc     r1, ssr

    mov.l   @(TF_R0 + 0x00, r0), r1
    ldc     r1, r0_bank
    mov.l   @(TF_R0 + 0x04, r0), r1
    ldc     r1, r1_bank
    mov.l   @(TF_R0 + 0x08, r0), r1
    ldc     r1, r2_bank
    mov.l   @(TF_R0 + 0x0C, r0), r1
    ldc     r1, r3_bank
    mov.l   @(TF_R0 + 0x10, r0), r1
    ldc     r1, r4_bank
    mov.l   @(TF_R0 + 0x14, r0), r1
    ldc     r1, r5_bank
    mov.l   @(TF_R0 + 0x18, r0), r1
    ldc     r1, r6_bank
    mov.l   @(TF_R0 + 0x1C, r0), r1
    ldc     r1, r7_bank

    mov.l   @(TF_R8 + 0x00, r0), r8
    mov.l   @(TF_R8 + 0x04, r0), r9
    mov.l   @(TF_R8 + 0x08, r0), r10
    mov.l   @(TF_R8 + 0x0C, r0), r11
    mov.l   @(TF_R8 + 0x10, r0), r12
    mov.l   @(TF_R8 + 0x14, r0), r13
    mov.l   @(TF_R8 + 0x18, r0), r14
    mov.l   @(TF_R15, r0), r15

    /* SR <- SSR, PC <- SPC */
    rte
    nop

/*
 * VOID KiSh4ExitTrapFrame(PKTRAP_FRAME TrapFrame)
 * Leave through a trap frame (KiExceptionExit in trapc.c restores the
 * thread state first). SH-4 trap frames hold every register. (Placed after
 * the exit path: the trap entry falls through into _KiSh4TrapExit.)
 */
    .global _KiSh4ExitTrapFrame
_KiSh4ExitTrapFrame:
    bra     _KiSh4TrapExit
    mov     r4, r15

    .align  2
PcrInitialKernelStack:
    .long   PCR_INITIAL_KERNEL_STACK
PcrNtTib:
    .long   PCR_NT_TIB
TeaAddress:
    .long   SH4_TEA
TraAddress:
    .long   SH4_TRA
SrEntryClear:
    .long   ~(SR_BL | SR_RB)
SrEntrySet:
    .long   SR_FD | SR_IMASK
SrExitSet:
    .long   SR_BL | SR_RB | SR_IMASK

/* EOF */
