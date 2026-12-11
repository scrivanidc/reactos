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
 *
 * Return values narrower than 32 bits: win32k is built with the kernel ABI
 * (-mrenesas), whose functions leave the upper bits of R0 to the caller;
 * user-mode code (the GCC ABI) expects them extended by the function. The
 * stubs of the services with such return types (ntuser.h, ntgdi.h) extend
 * R0: an RTL_ATOM came back as 0xFFFFC035, which IS_ATOM rejects.
 */

#define KI_SH4_TRAPA_SYSTEM_SERVICE 0x20

    .text
    .set    SyscallId, 0x1000

    /* W32kExtend 1: BOOLEAN, 2: WORD and RTL_ATOM, 3: SHORT */
    .macro  STUB_W32K_RETURN name
    .set    W32kExtend, 0
    .irp    service, UserDestroyAcceleratorTable, UserDestroyWindow, UserGetTitleBarInfo, GdiDdDDICheckExclusiveOwnership
    .ifc    \name,\service
    .set    W32kExtend, 1
    .endif
    .endr
    .irp    service, UserRegisterClassExWOW, UserSetClassWord, UserSetWindowWord
    .ifc    \name,\service
    .set    W32kExtend, 2
    .endif
    .endr
    .irp    service, UserGetKeyState, UserGetAsyncKeyState
    .ifc    \name,\service
    .set    W32kExtend, 3
    .endif
    .endr
    .if     W32kExtend == 1
    rts
    extu.b  r0, r0
    .elseif W32kExtend == 2
    rts
    extu.w  r0, r0
    .elseif W32kExtend == 3
    rts
    exts.w  r0, r0
    .else
    rts
    nop
    .endif
    .endm

    .macro  STUB_W32K name
    .global _Nt\name
    .align  2
_Nt\name:
    mov.l   1f, r0
    trapa   #KI_SH4_TRAPA_SYSTEM_SERVICE
    STUB_W32K_RETURN \name
    .align  2
1:
    .long   SyscallId
    .set    SyscallId, SyscallId + 1
    .endm

#define SVC_(name, argcount) STUB_W32K name

#include <w32ksvc32.h>

/* EOF */
