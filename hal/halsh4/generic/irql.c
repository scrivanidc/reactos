/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     IRQL management and software interrupts
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * SR.IMASK is the hardware IRQL: levels 3-14 map 1:1, HIGH_LEVEL (and
 * PROFILE_LEVEL, 15) maps to 14, PASSIVE/APC/DISPATCH run with IMASK 0.
 * IMASK 15 is reserved for _disable(): no interrupt source is programmed
 * at priority 15 (TMU0 uses 13, the Holly IRLs 13/11/9), so HIGH_LEVEL
 * still masks everything, and IMASK 15 always means "interrupts disabled".
 * The PCR keeps the current IRQL and the matching SR bits (read by
 * _enable()). APC and DISPATCH requests are flags in the PCR, delivered
 * when the IRQL drops below their level.
 */

#include <hal.h>

#undef KeGetCurrentIrql

#define HALP_MAXIMUM_IRQL_IMASK     14

FORCEINLINE
ULONG
HalpIrqlToSrImask(
    _In_ KIRQL Irql)
{
    if (Irql <= DISPATCH_LEVEL)
        return 0;
    return (ULONG)min(Irql, HALP_MAXIMUM_IRQL_IMASK) << SH4_SR_IMASK_SHIFT;
}

/*
 * Set the IRQL in the PCR and in SR.IMASK. SR.IMASK doubles as the
 * interrupt enable: code that called _disable() runs with IMASK = 15, which
 * no IRQL uses, and changing the IRQL keeps interrupts disabled for it,
 * like the x86 IF flag. (When HIGH_LEVEL also used 15, a raise to HIGH
 * then a lower with interrupts disabled re-enabled them: the clock then
 * broke into KdEnterDebugger's locked section, SPIN_LOCK_ALREADY_OWNED on
 * KdpDebuggerLock.) Interrupt routines (HalBeginSystemInterrupt) pass
 * Enable = TRUE to let higher priority interrupts in.
 */
static
VOID
HalpSetIrqlEx(
    _In_ PKIPCR Pcr,
    _In_ KIRQL NewIrql,
    _In_ BOOLEAN Enable)
{
    ULONG Sr = __sh4_read_sr();
    BOOLEAN Disabled = !Enable && ((Sr & SH4_SR_IMASK) == SH4_SR_IMASK);

    __sh4_write_sr(Sr | SH4_SR_IMASK);
    Pcr->CurrentIrql = NewIrql;
    Pcr->IrqlSrImask = HalpIrqlToSrImask(NewIrql);
    if (!Disabled)
        __sh4_write_sr((Sr & ~SH4_SR_IMASK) | Pcr->IrqlSrImask);
}

static
VOID
HalpSetIrql(
    _In_ PKIPCR Pcr,
    _In_ KIRQL NewIrql)
{
    HalpSetIrqlEx(Pcr, NewIrql, FALSE);
}

/* Deliver the software interrupts allowed at the given IRQL */
static
VOID
HalpDispatchSoftwareInterrupts(
    _In_ PKIPCR Pcr,
    _In_ KIRQL Irql)
{
    for (;;)
    {
        if ((Irql < DISPATCH_LEVEL) && Pcr->DispatchInterrupt)
        {
            HalpSetIrql(Pcr, DISPATCH_LEVEL);
            Pcr->DispatchInterrupt = 0;
            KiDispatchInterrupt();
            HalpSetIrql(Pcr, Irql);
            continue;
        }

        if ((Irql < APC_LEVEL) && Pcr->ApcInterrupt)
        {
            HalpSetIrql(Pcr, APC_LEVEL);
            Pcr->ApcInterrupt = 0;
            KiDeliverApc(KernelMode, NULL, NULL);
            HalpSetIrql(Pcr, Irql);
            continue;
        }

        break;
    }
}

KIRQL
NTAPI
KeGetCurrentIrql(VOID)
{
    return KeGetPcr()->CurrentIrql;
}

KIRQL
FASTCALL
KfRaiseIrql(
    _In_ KIRQL NewIrql)
{
    PKIPCR Pcr = (PKIPCR)KeGetPcr();
    KIRQL OldIrql = Pcr->CurrentIrql;

    if (NewIrql < OldIrql)
        KeBugCheckEx(IRQL_NOT_GREATER_OR_EQUAL, OldIrql, NewIrql, 0, 0);

    HalpSetIrql(Pcr, NewIrql);
    return OldIrql;
}

VOID
FASTCALL
KfLowerIrql(
    _In_ KIRQL NewIrql)
{
    PKIPCR Pcr = (PKIPCR)KeGetPcr();

    if (NewIrql > Pcr->CurrentIrql)
        KeBugCheckEx(IRQL_NOT_LESS_OR_EQUAL, NewIrql, Pcr->CurrentIrql, 0, 0);

    HalpSetIrql(Pcr, NewIrql);
    if (NewIrql < DISPATCH_LEVEL)
        HalpDispatchSoftwareInterrupts(Pcr, NewIrql);
}

KIRQL
NTAPI
KeRaiseIrqlToDpcLevel(VOID)
{
    return KfRaiseIrql(DISPATCH_LEVEL);
}

KIRQL
NTAPI
KeRaiseIrqlToSynchLevel(VOID)
{
    return KfRaiseIrql(SYNCH_LEVEL);
}

VOID
FASTCALL
HalRequestSoftwareInterrupt(
    _In_ KIRQL Irql)
{
    PKIPCR Pcr = (PKIPCR)KeGetPcr();

    if (Irql == DISPATCH_LEVEL)
        Pcr->DispatchInterrupt = 1;
    else if (Irql == APC_LEVEL)
        Pcr->ApcInterrupt = 1;

    /* Deliver it right away if the IRQL allows it */
    if (Pcr->CurrentIrql < Irql)
        HalpDispatchSoftwareInterrupts(Pcr, Pcr->CurrentIrql);
}

VOID
FASTCALL
HalClearSoftwareInterrupt(
    _In_ KIRQL Irql)
{
    PKIPCR Pcr = (PKIPCR)KeGetPcr();

    if (Irql == DISPATCH_LEVEL)
        Pcr->DispatchInterrupt = 0;
    else if (Irql == APC_LEVEL)
        Pcr->ApcInterrupt = 0;
}

/*
 * Called by interrupt routines with interrupts masked: raise to the
 * device IRQL, which lets higher priority interrupts in again
 */
BOOLEAN
NTAPI
HalBeginSystemInterrupt(
    _In_ KIRQL Irql,
    _In_ ULONG Vector,
    _Out_ PKIRQL OldIrql)
{
    PKIPCR Pcr = (PKIPCR)KeGetPcr();

    UNREFERENCED_PARAMETER(Vector);

    *OldIrql = Pcr->CurrentIrql;
    HalpSetIrqlEx(Pcr, Irql, TRUE);
    return TRUE;
}

VOID
NTAPI
HalEndSystemInterrupt(
    _In_ KIRQL OldIrql,
    _In_ PKTRAP_FRAME TrapFrame)
{
    PKIPCR Pcr = (PKIPCR)KeGetPcr();

    UNREFERENCED_PARAMETER(TrapFrame);

    HalpSetIrqlEx(Pcr, OldIrql, TRUE);
    if (OldIrql < DISPATCH_LEVEL)
        HalpDispatchSoftwareInterrupts(Pcr, OldIrql);

    /* The trap exit masks interrupts again and restores SR from SSR */
}

/* EOF */
