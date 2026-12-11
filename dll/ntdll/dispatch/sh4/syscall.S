/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     User-mode system call stubs (Nt* and Zw*) for SH-4
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * One stub per service of sysfuncs.h, numbered in the same order as the
 * kernel service table (and ntoskrnl/ke/sh4/zw.S): R0 = service number,
 * arguments in R4-R7 then on the caller's stack, trapa #0x20, status in R0
 * (ke/sh4/trapc.c, KiSh4SystemService). NtX and ZwX are the same stub.
 *
 * The kernel ABI (-mrenesas) leaves the upper bits of an 8 or 16-bit
 * return value to the caller, the user-mode ABI expects them extended:
 * the one service returning BOOLEAN extends it here.
 */

#define KI_SH4_TRAPA_SYSTEM_SERVICE 0x20

    .text
    .set    SyscallId, 0

    .macro  STUB_U name
    .global _Nt\name
    .global _Zw\name
    .align  2
_Nt\name:
_Zw\name:
    mov.l   1f, r0
    trapa   #KI_SH4_TRAPA_SYSTEM_SERVICE
    .ifc    \name,IsSystemResumeAutomatic
    rts
    extu.b  r0, r0
    .else
    rts
    nop
    .endif
    .align  2
1:
    .long   SyscallId
    .set    SyscallId, SyscallId + 1
    .endm

#define SVC_(name, argcount) STUB_U name

#include <sysfuncs.h>

/* EOF */
