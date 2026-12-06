/*
 * PROJECT:     ReactOS Run-Time Library
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Debug break points and debug services for SH-4
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * trapa #0x22 is the breakpoint (x86 int 3), trapa #0x23 the debug service
 * (x86 int 2Dh). Debug service registers: r4 = service, r5 = argument 1,
 * r6 = argument 2, r7 = argument 3, r1 = argument 4; the result is in r0.
 */

#define TRAPA_BREAKPOINT        0x22
#define TRAPA_DEBUG_SERVICE     0x23

    .text
    .align  2

/* VOID NTAPI DbgBreakPoint(VOID), DbgUserBreakPoint(VOID) */
    .global _DbgBreakPoint
    .global _DbgUserBreakPoint
_DbgBreakPoint:
_DbgUserBreakPoint:
    trapa   #TRAPA_BREAKPOINT
    rts
    nop

/* VOID NTAPI DbgBreakPointWithStatus(ULONG Status): the status stays in r4 */
    .global _DbgBreakPointWithStatus
    .global _RtlpBreakWithStatusInstruction
_DbgBreakPointWithStatus:
_RtlpBreakWithStatusInstruction:
    trapa   #TRAPA_BREAKPOINT
    rts
    nop

/* NTSTATUS NTAPI DebugService(ULONG Service, PVOID Argument1,
                               PVOID Argument2, PVOID Argument3,
                               PVOID Argument4) */
    .global _DebugService
_DebugService:
    mov.l   @r15, r1                /* Argument 4 */
    trapa   #TRAPA_DEBUG_SERVICE
    rts
    nop

/* NTSTATUS NTAPI DebugService2(PVOID Argument1, PVOID Argument2,
                                ULONG Service) */
    .global _DebugService2
_DebugService2:
    mov     r6, r0                  /* Service */
    mov     r5, r6                  /* Argument 2 */
    mov     r4, r5                  /* Argument 1 */
    mov     r0, r4
    trapa   #TRAPA_DEBUG_SERVICE
    rts
    nop

/* EOF */
