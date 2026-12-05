/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     System clock (TMU channel 0)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * TMU0 counts the peripheral clock divided by 4 (12.5 MHz) and interrupts
 * on underflow at CLOCK_LEVEL, every HALP_CLOCK_INCREMENT units of 100 ns.
 */

#include <hal.h>

#define HALP_TMU_CLOCK          (SH4_PERIPHERAL_CLOCK / 4)
#define HALP_CLOCK_RATE         100                              /* Hz */
#define HALP_CLOCK_INCREMENT    (10000000 / HALP_CLOCK_RATE)     /* 100 ns units */

#define TMU_TSTR_STR0           0x01
#define TMU_TCR_UNF             0x0100
#define TMU_TCR_UNIE            0x0020
#define TMU_TCR_TPSC_DIV4       0x0000

#define INTC_IPRA_TMU0_SHIFT    12
#define SH4_INTEVT_TMU0         0x400

/* IRQL observed inside the clock interrupt, for diagnostics */
volatile KIRQL HalpClockInterruptIrql;

/* Clock interrupt routine, registered in the PCR vector table */
static
VOID
NTAPI
HalpClockInterrupt(
    _In_ PKTRAP_FRAME TrapFrame)
{
    KIRQL OldIrql;
    USHORT Control;

    HalBeginSystemInterrupt(CLOCK_LEVEL, SH4_INTEVT_TO_VECTOR(SH4_INTEVT_TMU0), &OldIrql);

    /* Acknowledge the underflow */
    Control = READ_REGISTER_USHORT((PUSHORT)SH4_REG_TMU_TCR0);
    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_TMU_TCR0, Control & ~TMU_TCR_UNF);

    HalpClockInterruptIrql = KeGetPcr()->CurrentIrql;

    /* Let the kernel account the tick (it returns on non-x86) */
    KeUpdateSystemTime(TrapFrame, HALP_CLOCK_INCREMENT, OldIrql);

    HalEndSystemInterrupt(OldIrql, TrapFrame);
}

VOID
NTAPI
HalpInitializeClock(VOID)
{
    PKIPCR Pcr = (PKIPCR)KeGetPcr();
    ULONG Count = (HALP_TMU_CLOCK / HALP_CLOCK_RATE) - 1;
    USHORT Priority;

    /* Tell the kernel how long a tick lasts */
    KeSetTimeIncrement(HALP_CLOCK_INCREMENT, HALP_CLOCK_INCREMENT);

    /* Stop channel 0 and program a periodic underflow interrupt */
    WRITE_REGISTER_UCHAR((PUCHAR)SH4_REG_TMU_TSTR,
                         READ_REGISTER_UCHAR((PUCHAR)SH4_REG_TMU_TSTR) & ~TMU_TSTR_STR0);
    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_TMU_TCR0, TMU_TCR_UNIE | TMU_TCR_TPSC_DIV4);
    WRITE_REGISTER_ULONG((PULONG)SH4_REG_TMU_TCOR0, Count);
    WRITE_REGISTER_ULONG((PULONG)SH4_REG_TMU_TCNT0, Count);

    /* Route it through the kernel's vector table at CLOCK_LEVEL */
    Pcr->InterruptRoutine[SH4_INTEVT_TO_VECTOR(SH4_INTEVT_TMU0)] = HalpClockInterrupt;
    Priority = READ_REGISTER_USHORT((PUSHORT)SH4_REG_INTC_IPRA);
    Priority &= ~(0xF << INTC_IPRA_TMU0_SHIFT);
    Priority |= CLOCK_LEVEL << INTC_IPRA_TMU0_SHIFT;
    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_INTC_IPRA, Priority);

    /* Start counting */
    WRITE_REGISTER_UCHAR((PUCHAR)SH4_REG_TMU_TSTR,
                         READ_REGISTER_UCHAR((PUCHAR)SH4_REG_TMU_TSTR) | TMU_TSTR_STR0);
}

/* EOF */
