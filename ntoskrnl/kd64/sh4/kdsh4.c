/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     KD support routines for SH-4
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The SH-4 has no I/O space, MSRs or debugger-visible buses. "Control
 * space" is the KPROCESSOR_STATE of a processor, as on x86.
 */

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

/* FUNCTIONS *****************************************************************/

VOID
NTAPI
KdpGetStateChange(IN PDBGKD_MANIPULATE_STATE64 State,
                  IN PCONTEXT Context)
{
    UNREFERENCED_PARAMETER(Context);

    /* No single-step support (it needs the user break controller) */
    if (NT_SUCCESS(State->u.Continue2.ContinueStatus))
    {
        /* Check if we have new symbol information */
        if (State->u.Continue2.ControlSet.CurrentSymbolStart != 1)
        {
            KdpCurrentSymbolStart = State->u.Continue2.ControlSet.CurrentSymbolStart;
            KdpCurrentSymbolEnd = State->u.Continue2.ControlSet.CurrentSymbolEnd;
        }
    }
}

VOID
NTAPI
KdpSetContextState(IN PDBGKD_ANY_WAIT_STATE_CHANGE WaitStateChange,
                   IN PCONTEXT Context)
{
    WaitStateChange->ControlReport.Sr = Context->Psr;
}

NTSTATUS
NTAPI
KdpSysReadMsr(
    _In_ ULONG Msr,
    _Out_ PULONGLONG MsrValue)
{
    UNREFERENCED_PARAMETER(Msr);
    *MsrValue = 0;
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS
NTAPI
KdpSysWriteMsr(
    _In_ ULONG Msr,
    _In_ PULONGLONG MsrValue)
{
    UNREFERENCED_PARAMETER(Msr);
    UNREFERENCED_PARAMETER(MsrValue);
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS
NTAPI
KdpSysReadBusData(
    _In_ BUS_DATA_TYPE BusDataType,
    _In_ ULONG BusNumber,
    _In_ ULONG SlotNumber,
    _In_ ULONG Offset,
    _Out_writes_bytes_(Length) PVOID Buffer,
    _In_ ULONG Length,
    _Out_ PULONG ActualLength)
{
    *ActualLength = HalGetBusDataByOffset(BusDataType,
                                          BusNumber,
                                          SlotNumber,
                                          Buffer,
                                          Offset,
                                          Length);
    return (*ActualLength != 0) ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
}

NTSTATUS
NTAPI
KdpSysWriteBusData(
    _In_ BUS_DATA_TYPE BusDataType,
    _In_ ULONG BusNumber,
    _In_ ULONG SlotNumber,
    _In_ ULONG Offset,
    _In_reads_bytes_(Length) PVOID Buffer,
    _In_ ULONG Length,
    _Out_ PULONG ActualLength)
{
    *ActualLength = HalSetBusDataByOffset(BusDataType,
                                          BusNumber,
                                          SlotNumber,
                                          Buffer,
                                          Offset,
                                          Length);
    return (*ActualLength != 0) ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
}

NTSTATUS
NTAPI
KdpSysReadControlSpace(
    _In_ ULONG Processor,
    _In_ ULONG64 BaseAddress,
    _Out_writes_bytes_(Length) PVOID Buffer,
    _In_ ULONG Length,
    _Out_ PULONG ActualLength)
{
    PVOID ControlStart;
    ULONG RealLength;

    if ((Processor >= KeNumberProcessors) ||
        (BaseAddress >= sizeof(KPROCESSOR_STATE)))
    {
        *ActualLength = 0;
        return STATUS_UNSUCCESSFUL;
    }

    ControlStart = (PUCHAR)&KiProcessorBlock[Processor]->ProcessorState +
                   (ULONG_PTR)BaseAddress;
    RealLength = sizeof(KPROCESSOR_STATE) - (ULONG_PTR)BaseAddress;
    if (RealLength < Length) Length = RealLength;

    KdpMoveMemory(Buffer, ControlStart, Length);
    *ActualLength = Length;
    return STATUS_SUCCESS;
}

NTSTATUS
NTAPI
KdpSysWriteControlSpace(
    _In_ ULONG Processor,
    _In_ ULONG64 BaseAddress,
    _In_reads_bytes_(Length) PVOID Buffer,
    _In_ ULONG Length,
    _Out_ PULONG ActualLength)
{
    PVOID ControlStart;

    if ((Processor >= KeNumberProcessors) ||
        (BaseAddress + Length > sizeof(KPROCESSOR_STATE)))
    {
        *ActualLength = 0;
        return STATUS_UNSUCCESSFUL;
    }

    ControlStart = (PUCHAR)&KiProcessorBlock[Processor]->ProcessorState +
                   (ULONG_PTR)BaseAddress;
    KdpMoveMemory(ControlStart, Buffer, Length);
    *ActualLength = Length;
    return STATUS_SUCCESS;
}

NTSTATUS
NTAPI
KdpSysReadIoSpace(
    _In_ INTERFACE_TYPE InterfaceType,
    _In_ ULONG BusNumber,
    _In_ ULONG AddressSpace,
    _In_ ULONG64 IoAddress,
    _Out_writes_bytes_(DataSize) PVOID DataValue,
    _In_ ULONG DataSize,
    _Out_ PULONG ActualDataSize)
{
    /* Devices are memory-mapped on SH-4 */
    *ActualDataSize = 0;
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS
NTAPI
KdpSysWriteIoSpace(
    _In_ INTERFACE_TYPE InterfaceType,
    _In_ ULONG BusNumber,
    _In_ ULONG AddressSpace,
    _In_ ULONG64 IoAddress,
    _In_reads_bytes_(DataSize) PVOID DataValue,
    _In_ ULONG DataSize,
    _Out_ PULONG ActualDataSize)
{
    *ActualDataSize = 0;
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS
NTAPI
KdpSysCheckLowMemory(IN ULONG Flags)
{
    UNREFERENCED_PARAMETER(Flags);

    /* There is no memory above 4 GB */
    return STATUS_SUCCESS;
}

NTSTATUS
NTAPI
KdpAllowDisable(VOID)
{
    /* No hardware breakpoints can be active */
    return STATUS_SUCCESS;
}

/* EOF */
