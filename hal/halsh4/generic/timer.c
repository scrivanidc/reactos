/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     System clock (TMU0) and performance counter (TMU1)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Both channels count the peripheral clock divided by 4 (12.5 MHz).
 * TMU0 interrupts on underflow at CLOCK_LEVEL, every HALP_CLOCK_INCREMENT
 * units of 100 ns. TMU1 runs free from 0xFFFFFFFF down (it wraps every
 * 343 seconds); the clock interrupt samples it often enough to extend it
 * to 64 bits.
 */

#include <hal.h>

#define HALP_TMU_CLOCK          (SH4_PERIPHERAL_CLOCK / 4)
#define HALP_CLOCK_RATE         100                              /* Hz */
#define HALP_CLOCK_INCREMENT    (10000000 / HALP_CLOCK_RATE)     /* 100 ns units */

#define TMU_TSTR_STR0           0x01
#define TMU_TSTR_STR1           0x02
#define TMU_TSTR_STR2           0x04
#define TMU_TCR_UNF             0x0100
#define TMU_TCR_UNIE            0x0020
#define TMU_TCR_TPSC_DIV4       0x0000

#define INTC_IPRA_TMU0_SHIFT    12
#define INTC_IPRA_TMU2_SHIFT    4
#define SH4_INTEVT_TMU0         0x400
#define SH4_INTEVT_TMU2         0x440

/* Profile interrupt (TMU2): priority 14, above the clock; PROFILE_LEVEL
   masks it (irql.c). Interval in 100 ns units, a multiple of 100 us. */
#define HALP_PROFILE_PRIORITY       14
#define HALP_PROFILE_MIN_INTERVAL   1000
#define HALP_PROFILE_MAX_INTERVAL   1000000

/* Loop iterations used to calibrate KeStallExecutionProcessor */
#define HALP_STALL_CALIBRATION_LOOPS 100000

/* Performance counter: 64-bit extension of the TMU1 count */
static ULONG HalpPerfLastElapsed;
static ULONGLONG HalpPerfBase;

/* IRQL observed inside the clock interrupt, for diagnostics */
volatile KIRQL HalpClockInterruptIrql;

/* Ticks elapsed on TMU1 since it started (it counts down) */
FORCEINLINE
ULONG
HalpReadPerformanceTicks(VOID)
{
    return ~READ_REGISTER_ULONG((PULONG)SH4_REG_TMU_TCNT1);
}

/* Extend TMU1 to 64 bits; called with interrupts masked */
static
ULONGLONG
HalpUpdatePerformanceCounter(VOID)
{
    ULONG Elapsed = HalpReadPerformanceTicks();

    if (Elapsed < HalpPerfLastElapsed)
        HalpPerfBase += 0x100000000ULL;
    HalpPerfLastElapsed = Elapsed;

    return HalpPerfBase + Elapsed;
}

LARGE_INTEGER
NTAPI
KeQueryPerformanceCounter(
    _Out_opt_ PLARGE_INTEGER PerformanceFrequency)
{
    LARGE_INTEGER Value;
    ULONG Sr;

    if (PerformanceFrequency)
        PerformanceFrequency->QuadPart = HALP_TMU_CLOCK;

    /* Mask interrupts, then restore the previous mask */
    Sr = __sh4_read_sr();
    _disable();
    Value.QuadPart = HalpUpdatePerformanceCounter();
    __sh4_write_sr(Sr);

    return Value;
}

VOID
NTAPI
HalCalibratePerformanceCounter(
    _In_ volatile PLONG Count,
    _In_ ULONGLONG NewCount)
{
    UNREFERENCED_PARAMETER(NewCount);

    /* Single processor: nothing to synchronize */
    InterlockedDecrement(Count);
}

/*
 * Start TMU1 and calibrate the stall loop against it. Called in phase 0,
 * before anything needs an accurate KeStallExecutionProcessor.
 */
VOID
NTAPI
HalpInitializePerformanceCounter(VOID)
{
    volatile ULONG Loops = HALP_STALL_CALIBRATION_LOOPS;
    ULONG Start, Ticks, Factor;

    WRITE_REGISTER_UCHAR((PUCHAR)SH4_REG_TMU_TSTR,
                         READ_REGISTER_UCHAR((PUCHAR)SH4_REG_TMU_TSTR) & ~TMU_TSTR_STR1);
    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_TMU_TCR1, TMU_TCR_TPSC_DIV4);
    WRITE_REGISTER_ULONG((PULONG)SH4_REG_TMU_TCOR1, 0xFFFFFFFF);
    WRITE_REGISTER_ULONG((PULONG)SH4_REG_TMU_TCNT1, 0xFFFFFFFF);
    WRITE_REGISTER_UCHAR((PUCHAR)SH4_REG_TMU_TSTR,
                         READ_REGISTER_UCHAR((PUCHAR)SH4_REG_TMU_TSTR) | TMU_TSTR_STR1);

    HalpPerfLastElapsed = 0;
    HalpPerfBase = 0;

    /* Time the same loop as KeStallExecutionProcessor (12.5 ticks/us) */
    Start = HalpReadPerformanceTicks();
    while (Loops)
        Loops--;
    Ticks = HalpReadPerformanceTicks() - Start;

    /* Iterations per microsecond = loops / (ticks / 12.5) */
    if (Ticks)
    {
        Factor = (ULONG)(((ULONGLONG)HALP_STALL_CALIBRATION_LOOPS * 25) / (Ticks * 2));
        KeGetPcr()->StallScaleFactor = Factor ? Factor : 1;
    }
}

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

    /* Keep the performance counter extension up to date */
    _disable();
    HalpUpdatePerformanceCounter();
    _enable();

    /* Let the kernel account the tick (it returns on non-x86) */
    KeUpdateSystemTime(TrapFrame, HALP_CLOCK_INCREMENT, OldIrql);

    HalEndSystemInterrupt(OldIrql, TrapFrame);
}

/*
 * Phase 0: tell the kernel how long a tick lasts. The executive computes
 * the tick count multiplier (GetTickCount) from it in phase 0, before the
 * clock starts in phase 1.
 */
VOID
NTAPI
HalpSetClockIncrement(VOID)
{
    KeSetTimeIncrement(HALP_CLOCK_INCREMENT, HALP_CLOCK_INCREMENT);
}

VOID
NTAPI
HalpInitializeClock(VOID)
{
    PKIPCR Pcr = (PKIPCR)KeGetPcr();
    ULONG Count = (HALP_TMU_CLOCK / HALP_CLOCK_RATE) - 1;
    USHORT Priority;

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

/*
 * Profiling (NtCreateProfile): TMU2 interrupts every profile interval and
 * the kernel counts the interrupted program counter in the buckets of the
 * profile objects that cover it. Only the time source.
 */
static ULONG HalpProfileInterval = 10000;   /* 1 ms */

static
VOID
NTAPI
HalpProfileInterrupt(
    _In_ PKTRAP_FRAME TrapFrame)
{
    KIRQL OldIrql;
    USHORT Control;

    HalBeginSystemInterrupt(PROFILE_LEVEL, SH4_INTEVT_TO_VECTOR(SH4_INTEVT_TMU2), &OldIrql);

    /* Acknowledge the underflow */
    Control = READ_REGISTER_USHORT((PUSHORT)SH4_REG_TMU_TCR2);
    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_TMU_TCR2, Control & ~TMU_TCR_UNF);

    KeProfileInterrupt(TrapFrame);

    HalEndSystemInterrupt(OldIrql, TrapFrame);
}

VOID
NTAPI
HalStartProfileInterrupt(
    _In_ KPROFILE_SOURCE ProfileSource)
{
    PKIPCR Pcr = (PKIPCR)KeGetPcr();
    ULONG Count;
    USHORT Priority;

    if (ProfileSource != ProfileTime)
        return;

    /* TMU counts per 100 us, times the interval in 100 us units */
    Count = (HalpProfileInterval / 1000) * (HALP_TMU_CLOCK / 10000) - 1;

    WRITE_REGISTER_UCHAR((PUCHAR)SH4_REG_TMU_TSTR,
                         READ_REGISTER_UCHAR((PUCHAR)SH4_REG_TMU_TSTR) & ~TMU_TSTR_STR2);
    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_TMU_TCR2, TMU_TCR_UNIE | TMU_TCR_TPSC_DIV4);
    WRITE_REGISTER_ULONG((PULONG)SH4_REG_TMU_TCOR2, Count);
    WRITE_REGISTER_ULONG((PULONG)SH4_REG_TMU_TCNT2, Count);

    Pcr->InterruptRoutine[SH4_INTEVT_TO_VECTOR(SH4_INTEVT_TMU2)] = HalpProfileInterrupt;
    Priority = READ_REGISTER_USHORT((PUSHORT)SH4_REG_INTC_IPRA);
    Priority &= ~(0xF << INTC_IPRA_TMU2_SHIFT);
    Priority |= HALP_PROFILE_PRIORITY << INTC_IPRA_TMU2_SHIFT;
    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_INTC_IPRA, Priority);

    WRITE_REGISTER_UCHAR((PUCHAR)SH4_REG_TMU_TSTR,
                         READ_REGISTER_UCHAR((PUCHAR)SH4_REG_TMU_TSTR) | TMU_TSTR_STR2);
}

VOID
NTAPI
HalStopProfileInterrupt(
    _In_ KPROFILE_SOURCE ProfileSource)
{
    if (ProfileSource != ProfileTime)
        return;

    WRITE_REGISTER_UCHAR((PUCHAR)SH4_REG_TMU_TSTR,
                         READ_REGISTER_UCHAR((PUCHAR)SH4_REG_TMU_TSTR) & ~TMU_TSTR_STR2);
    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_TMU_TCR2, 0);
}

/* The next start uses it */
ULONG_PTR
NTAPI
HalSetProfileInterval(
    _In_ ULONG_PTR Interval)
{
    if (Interval < HALP_PROFILE_MIN_INTERVAL)
        Interval = HALP_PROFILE_MIN_INTERVAL;
    else if (Interval > HALP_PROFILE_MAX_INTERVAL)
        Interval = HALP_PROFILE_MAX_INTERVAL;
    HalpProfileInterval = (ULONG)(Interval / 1000) * 1000;
    return HalpProfileInterval;
}

/* EOF */
