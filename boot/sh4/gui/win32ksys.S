/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     User-mode win32k system call stubs (NtGdi*, NtUser*) for SH-4
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The win32ksys library of gdi32, user32 and winsrv: one stub per service of
 * win32ss/w32ksvc32.h, numbered in the order of win32k's service table, in
 * the second table (0x1000). Same convention as the ntdll stubs
 * (dll/ntdll/dispatch/sh4/syscall.S): R0 = service number, arguments in
 * R4-R7 then on the caller's stack, trapa #0x20, status in R0. The first
 * GUI call converts the thread to a GUI thread (ke/sh4/trapc.c).
 */

#define KI_SH4_TRAPA_SYSTEM_SERVICE 0x20

    .text
    .set    SyscallId, 0x1000

    .macro  STUB_W32K name
    .global _Nt\name
    .align  2
_Nt\name:
    mov.l   1f, r0
    trapa   #KI_SH4_TRAPA_SYSTEM_SERVICE
    rts
    nop
    .align  2
1:
    .long   SyscallId
    .set    SyscallId, SyscallId + 1
    .endm

#define SVC_(name, argcount) STUB_W32K name

#include <w32ksvc32.h>

/* EOF */
