/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     HAL initialization
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

#include <hal.h>

/* The Dreamcast has one CPU; record its basic characteristics in the PCR */
VOID
NTAPI
HalInitializeProcessor(
    _In_ ULONG ProcessorNumber,
    _In_ PLOADER_PARAMETER_BLOCK LoaderBlock)
{
    PKIPCR Pcr = (PKIPCR)KeGetPcr();

    UNREFERENCED_PARAMETER(LoaderBlock);

    ASSERT(ProcessorNumber == 0);

    Pcr->StallScaleFactor = HALP_SH4_INITIAL_STALL_FACTOR;

    /* Separate 8 KB instruction and 16 KB operand caches, no level 2 */
    Pcr->SecondLevelCacheSize = 0;
    Pcr->SecondLevelCacheAssociativity = 0;
}

BOOLEAN
NTAPI
HalInitSystem(
    _In_ ULONG BootPhase,
    _In_ PLOADER_PARAMETER_BLOCK LoaderBlock)
{
    UNREFERENCED_PARAMETER(LoaderBlock);

    if (BootPhase == 0)
    {
        /* Priority 0 masks every on-chip interrupt source (TMU, RTC,
           SCIF, DMAC...) whatever the boot ROM left programmed */
        WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_INTC_IPRA, 0);
        WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_INTC_IPRB, 0);
        WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_INTC_IPRC, 0);

        /* Make sure no Holly interrupt can reach the CPU until the
           interrupt dispatcher is set up */
        WRITE_REGISTER_ULONG((PULONG)ASIC_IRQD_A, 0);
        WRITE_REGISTER_ULONG((PULONG)ASIC_IRQD_B, 0);
        WRITE_REGISTER_ULONG((PULONG)ASIC_IRQD_C, 0);
        WRITE_REGISTER_ULONG((PULONG)ASIC_IRQB_A, 0);
        WRITE_REGISTER_ULONG((PULONG)ASIC_IRQB_B, 0);
        WRITE_REGISTER_ULONG((PULONG)ASIC_IRQB_C, 0);
        WRITE_REGISTER_ULONG((PULONG)ASIC_IRQ9_A, 0);
        WRITE_REGISTER_ULONG((PULONG)ASIC_IRQ9_B, 0);
        WRITE_REGISTER_ULONG((PULONG)ASIC_IRQ9_C, 0);

        /* Free-running TMU1: performance counter and stall calibration */
        HalpInitializePerformanceCounter();

        /* The clock starts in phase 1, but its tick length is needed now */
        HalpSetClockIncrement();
    }
    else if (BootPhase == 1)
    {
        /* The kernel can now take interrupts: start the system clock */
        HalpInitializeClock();
    }

    return TRUE;
}

/* EOF */
