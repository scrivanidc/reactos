/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Reboot, idle, stall and other processor services
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

#include <hal.h>

/* Kernel debugger port in use (the SCIF), set by the kernel */
PUCHAR KdComPortInUse;

/* The boot ROM entry point (reset vector, P2) */
#define HALP_BOOT_ROM_RESET     0xA0000000UL

VOID
NTAPI
HalReturnToFirmware(
    _In_ FIRMWARE_REENTRY Action)
{
    UNREFERENCED_PARAMETER(Action);

    /* Every action (halt, reboot, power down) restarts through the boot ROM,
       which reinitializes the hardware like a power-on reset */
    _disable();
    ((VOID (*)(VOID))HALP_BOOT_ROM_RESET)();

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
