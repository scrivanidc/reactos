/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Reboot, idle, stall and other processor services
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

#include <hal.h>

/* Kernel debugger port in use (the SCIF), set by the kernel */
PUCHAR KdComPortInUse;

/* The boot ROM entry point (reset vector, P2), in HalReturnToFirmware's
   assembly: 0xA0000000 */

/* MMU control register: TI (invalidate the TLB), AT (translation on) */
#define HALP_MMUCR              ((volatile ULONG *)0xFF000010UL)
#define HALP_MMUCR_TI           0x00000004UL

VOID
NTAPI
HalReturnToFirmware(
    _In_ FIRMWARE_REENTRY Action)
{
    UNREFERENCED_PARAMETER(Action);

    /* Every action (halt, reboot, power down) restarts through the boot ROM,
       which reinitializes the hardware. It runs as after a power-on reset,
       which leaves address translation off and exceptions blocked: the
       kernel runs in P1, which is never translated, so translation goes
       off here (the boot ROM reaches RAM through P0 addresses before it
       sets up anything), then SR takes its reset value (MD, RB, BL set,
       IMASK 15) and the CPU jumps to the reset vector. The shut down
       screen does not come here: the kernel halts after drawing it. */
    _disable();
    *HALP_MMUCR = HALP_MMUCR_TI;
    __asm__ __volatile__(
        "nop\n\t"
        "nop\n\t"
        "nop\n\t"
        "nop\n\t"
        "mov.l 1f, r0\n\t"
        "ldc r0, sr\n\t"        /* register bank 1 from here */
        "mov.l 2f, r0\n\t"
        "jmp @r0\n\t"
        " nop\n\t"
        ".balign 4\n"
        "1: .long 0x700000F0\n"
        "2: .long 0xA0000000\n"   /* HALP_BOOT_ROM_RESET */
        :
        :
        : "r0", "memory");

    for (;;);
}

/* Wait for the next interrupt (called by the idle loop at DISPATCH_LEVEL) */
VOID
NTAPI
HalProcessorIdle(VOID)
{
    /* Interrupts on, then sleep until one arrives (STBCR.STBY = 0) */
    _enable();
    __asm__ __volatile__("sleep");
}

/*
 * Busy-wait. The loop count per microsecond starts at a safe guess and is
 * replaced by a value calibrated against TMU1 in phase 0
 * (HalpInitializePerformanceCounter).
 */
VOID
NTAPI
KeStallExecutionProcessor(
    _In_ ULONG MicroSeconds)
{
    volatile ULONG Count = MicroSeconds * KeGetPcr()->StallScaleFactor;

    while (Count)
        Count--;
}

/* EOF */
