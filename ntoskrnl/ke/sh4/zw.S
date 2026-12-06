/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Kernel-mode system service stubs (Zw*)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Each ZwXxx loads its service number in R0 and enters the system service
 * dispatcher with "trapa #0x20" (KiSh4SystemService in trapc.c), which
 * sets the previous mode to KernelMode. The arguments stay where the
 * caller put them: R4-R7, then the stack.
 */

#define KI_SH4_TRAPA_SYSTEM_SERVICE 0x20

    .text
    .set    SyscallId, 0

    .macro  STUB_K name
    .global _Zw\name
    .align  2
_Zw\name:
    mov.l   1f, r0
    trapa   #KI_SH4_TRAPA_SYSTEM_SERVICE
    rts
    nop
    .align  2
1:
    .long   SyscallId
    .set    SyscallId, SyscallId + 1
    .endm

#define SVC_(name, argcount) STUB_K name

#include <sysfuncs.h>

/* EOF */
