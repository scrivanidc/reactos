/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Kernel entry point
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The boot loader calls KiSystemStartup(LoaderBlock) in privileged mode,
 * from P1, with interrupts masked (SR.IMASK = 15).
 */

/* FIELD_OFFSET(LOADER_PARAMETER_BLOCK, KernelStack), checked in kiinit.c */
#define LPB_KERNEL_STACK            0x18

/* KI_SH4_BOOT_STACK_RESERVE (ki_sh4.h): room for the idle thread's initial
   frame, which KeInitializeThread builds while this code runs on the stack */
#define BOOT_STACK_RESERVE          0x200

    .text
    .global _KiSystemStartup

_KiSystemStartup:
    /* r4 = LoaderBlock: switch to the idle thread kernel stack */
    mov.l   @(LPB_KERNEL_STACK, r4), r15
    mov.l   BootStackReserve, r0
    sub     r0, r15

    /* KiInitializeSystem(LoaderBlock) never returns */
    mov.l   KiInitializeSystemPtr, r0
    jmp     @r0
    nop

    .align  2
BootStackReserve:
    .long   BOOT_STACK_RESERVE
KiInitializeSystemPtr:
    .long   _KiInitializeSystem

/* EOF */
