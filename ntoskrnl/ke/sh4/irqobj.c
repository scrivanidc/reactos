/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Interrupt objects
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The exception entry calls the routine of the PCR vector table for the
 * INTEVT code. Connecting an interrupt object puts KiSh4InterruptObjects
 * there, which runs every object chained on the vector at its synchronize
 * IRQL. Vectors are SH-4 vector numbers (SH4_INTEVT_TO_VECTOR), as returned
 * by HalGetInterruptVector.
 */

#include <ntoskrnl.h>
#include "ki_sh4.h"

#define NDEBUG
#include <debug.h>

/* Interrupt objects connected to each vector */
static LIST_ENTRY KiSh4InterruptLists[SH4_MAXIMUM_VECTOR];
static BOOLEAN KiSh4InterruptListsReady;

static
VOID
KiSh4InitializeInterruptLists(VOID)
{
    ULONG i;

    if (KiSh4InterruptListsReady)
        return;

    for (i = 0; i < SH4_MAXIMUM_VECTOR; i++)
        InitializeListHead(&KiSh4InterruptLists[i]);
    KiSh4InterruptListsReady = TRUE;
}

/* Vector routine for interrupts with connected interrupt objects */
static
VOID
NTAPI
KiSh4InterruptObjects(
    _In_ PKTRAP_FRAME TrapFrame)
{
    ULONG Vector = SH4_INTEVT_TO_VECTOR(TrapFrame->EventCode);
    PLIST_ENTRY ListHead = &KiSh4InterruptLists[Vector];
    PLIST_ENTRY Entry;
    PKINTERRUPT Interrupt;
    KIRQL OldIrql;
    BOOLEAN Handled;

    Interrupt = CONTAINING_RECORD(ListHead->Flink, KINTERRUPT, InterruptListEntry);
    HalBeginSystemInterrupt(Interrupt->SynchronizeIrql, Vector, &OldIrql);

    for (Entry = ListHead->Flink; Entry != ListHead; Entry = Entry->Flink)
    {
        Interrupt = CONTAINING_RECORD(Entry, KINTERRUPT, InterruptListEntry);

        KxAcquireSpinLock(Interrupt->ActualLock);
        Handled = Interrupt->ServiceRoutine(Interrupt, Interrupt->ServiceContext);
        KxReleaseSpinLock(Interrupt->ActualLock);

        /* A latched interrupt has a single source */
        if (Handled && (Interrupt->Mode == Latched))
            break;
    }

    HalEndSystemInterrupt(OldIrql, TrapFrame);
}

VOID
NTAPI
KeInitializeInterrupt(IN PKINTERRUPT Interrupt,
                      IN PKSERVICE_ROUTINE ServiceRoutine,
                      IN PVOID ServiceContext,
                      IN PKSPIN_LOCK SpinLock,
                      IN ULONG Vector,
                      IN KIRQL Irql,
                      IN KIRQL SynchronizeIrql,
                      IN KINTERRUPT_MODE InterruptMode,
                      IN BOOLEAN ShareVector,
                      IN CHAR ProcessorNumber,
                      IN BOOLEAN FloatingSave)
{
    /* Set the Interrupt Header */
    Interrupt->Type = InterruptObject;
    Interrupt->Size = sizeof(KINTERRUPT);

    /* Check if we got a spinlock */
    if (SpinLock)
    {
        Interrupt->ActualLock = SpinLock;
    }
    else
    {
        /* Use the built-in one */
        KeInitializeSpinLock(&Interrupt->SpinLock);
        Interrupt->ActualLock = &Interrupt->SpinLock;
    }

    /* Set the other settings */
    Interrupt->ServiceRoutine = ServiceRoutine;
    Interrupt->ServiceContext = ServiceContext;
    Interrupt->Vector = Vector;
    Interrupt->Irql = Irql;
    Interrupt->SynchronizeIrql = SynchronizeIrql;
    Interrupt->Mode = InterruptMode;
    Interrupt->ShareVector = ShareVector;
    Interrupt->Number = ProcessorNumber;
    Interrupt->FloatingSave = FloatingSave;
    Interrupt->TickCount = MAXULONG;
    Interrupt->DispatchCount = MAXULONG;

    /* Disconnect it at first */
    Interrupt->Connected = FALSE;
}

BOOLEAN
NTAPI
KeConnectInterrupt(IN PKINTERRUPT Interrupt)
{
    PKIPCR Pcr = (PKIPCR)KeGetPcr();
    ULONG Vector = Interrupt->Vector;
    PLIST_ENTRY ListHead;
    PKINTERRUPT First;
    BOOLEAN Connected = FALSE;
    KIRQL OldIrql;

    /* Validate the settings */
    if ((Interrupt->Irql > HIGH_LEVEL) ||
        (Interrupt->SynchronizeIrql < Interrupt->Irql) ||
        (Vector >= SH4_MAXIMUM_VECTOR) ||
        (Interrupt->Number != 0) ||
        (Interrupt->FloatingSave))
    {
        return FALSE;
    }

    OldIrql = KfRaiseIrql(HIGH_LEVEL);
    KiSh4InitializeInterruptLists();
    ListHead = &KiSh4InterruptLists[Vector];

    if (!Interrupt->Connected)
    {
        if (IsListEmpty(ListHead))
        {
            /* The vector must be free of other users (the HAL clock) */
            if (!Pcr->InterruptRoutine[Vector])
            {
                InsertTailList(ListHead, &Interrupt->InterruptListEntry);
                Pcr->InterruptRoutine[Vector] = KiSh4InterruptObjects;
                HalEnableSystemInterrupt(Vector, Interrupt->Irql, Interrupt->Mode);
                Connected = TRUE;
            }
        }
        else
        {
            /* Share the vector if everyone agrees to */
            First = CONTAINING_RECORD(ListHead->Flink, KINTERRUPT, InterruptListEntry);
            if (Interrupt->ShareVector && First->ShareVector &&
                (Interrupt->Mode == First->Mode))
            {
                InsertTailList(ListHead, &Interrupt->InterruptListEntry);
                Connected = TRUE;
            }
        }

        Interrupt->Connected = Connected;
    }

    KeLowerIrql(OldIrql);
    return Connected;
}

BOOLEAN
NTAPI
KeDisconnectInterrupt(IN PKINTERRUPT Interrupt)
{
    PKIPCR Pcr = (PKIPCR)KeGetPcr();
    ULONG Vector = Interrupt->Vector;
    BOOLEAN WasConnected;
    KIRQL OldIrql;

    OldIrql = KfRaiseIrql(HIGH_LEVEL);

    WasConnected = Interrupt->Connected;
    if (WasConnected)
    {
        RemoveEntryList(&Interrupt->InterruptListEntry);
        if (IsListEmpty(&KiSh4InterruptLists[Vector]))
        {
            HalDisableSystemInterrupt(Vector, Interrupt->Irql);
            Pcr->InterruptRoutine[Vector] = NULL;
        }
        Interrupt->Connected = FALSE;
    }

    KeLowerIrql(OldIrql);
    return WasConnected;
}

BOOLEAN
NTAPI
KeSynchronizeExecution(IN OUT PKINTERRUPT Interrupt,
                       IN PKSYNCHRONIZE_ROUTINE SynchronizeRoutine,
                       IN PVOID SynchronizeContext OPTIONAL)
{
    BOOLEAN Success;
    KIRQL OldIrql;

    /* Raise IRQL and acquire the interrupt lock */
    OldIrql = KfRaiseIrql(Interrupt->SynchronizeIrql);
    KxAcquireSpinLock(Interrupt->ActualLock);

    /* Call the routine */
    Success = SynchronizeRoutine(SynchronizeContext);

    /* Release the lock and lower IRQL */
    KxReleaseSpinLock(Interrupt->ActualLock);
    KeLowerIrql(OldIrql);

    return Success;
}

/* EOF */
