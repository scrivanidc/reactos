/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Boot stub entry point (1ST_READ.BIN, loaded at 0x8C010000)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The boot ROM jumps here in privileged mode, running from P1 with the caches
 * enabled. We take over the CPU completely: interrupts masked, our own stack
 * at the top of main memory, a clean FPSCR and a zeroed .bss.
 */

    .section .text.start, "ax"
    .global _start
    .global start

_start:
start:
    /* SR: privileged, register bank 0, exceptions unblocked, FPU enabled,
       all interrupts masked (IMASK = 15) */
    mov.l   sr_init, r0
    ldc     r0, sr

    /* Stack at the top of the 16 MB of main memory */
    mov.l   stack_top, r15

    /* FPSCR: single precision, round to nearest, denormals flushed to zero */
    mov.l   fpscr_init, r0
    lds     r0, fpscr

    /* The boot ROM starts us with both caches disabled (CCR = 0, seen on
       real hardware). CCR may only be written from uncached code, so jump
       to the P2 alias of the next block, enable and invalidate the caches,
       then come back to P1. */
    mova    ccr_uncached, r0
    mov.l   p2_base, r1
    or      r1, r0
    jmp     @r0
    nop

    .align  2
ccr_uncached:
    mov.l   ccr_address, r1
    mov.l   ccr_init, r0
    mov.l   r0, @r1
    /* No cache access for 8 instructions after writing CCR */
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    mov.l   ccr_done_ptr, r0
    jmp     @r0
    nop

    .align  2
ccr_done:

    /* Zero .bss (the linker script keeps both ends 4-byte aligned) */
    mov.l   bss_start, r1
    mov.l   bss_end, r2
    mov     #0, r0
1:
    cmp/hs  r2, r1              /* T = (r1 >= r2) */
    bt      2f
    mov.l   r0, @r1
    bra     1b
    add     #4, r1
2:
    /* Enter the C code; it never returns */
    mov.l   main_ptr, r0
    jsr     @r0
    nop

    /* Should DcLdrMain return anyway, sleep forever (IMASK = 15) */
3:
    sleep
    bra     3b
    nop

    .align  2
sr_init:
    .long   0x400000F0
stack_top:
    .long   __stack_top
fpscr_init:
    .long   0x00040000
p2_base:
    .long   0xA0000000
ccr_address:
    .long   0xFF00001C
ccr_init:
    /* ICI | ICE | OCI | CB | OCE: both caches on and invalidated, P1
       copy-back (same setting as KallistiOS) */
    .long   0x0000090D
ccr_done_ptr:
    .long   ccr_done
bss_start:
    .long   __bss_start
bss_end:
    .long   __bss_end
main_ptr:
    .long   _DcLdrMain

/* EOF */
