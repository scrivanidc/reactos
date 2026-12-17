/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Plug and Play side of the Dreamcast's own drivers
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The Dreamcast's drivers (dcvideo, dcmaple, dcsd) make their devices in
 * DriverEntry, the way legacy drivers do. For the device tree (Device
 * Manager, the Hardware pages of the Control Panel) the registry has a
 * root-enumerated device node for each device, Enum\Root\DC_*, whose
 * service is the driver (dcwin32 writes them). The driver adds a function
 * device object on each one, which only passes the Plug and Play and power
 * requests down to the PDO of the root: the devices that do the work stay
 * the ones made in DriverEntry. A device cannot be stopped or removed
 * while the system runs (the display, the keyboard, the boot disk), so the
 * queries to stop or remove one fail and it says it cannot be disabled.
 *
 * Include it in one file of the driver, which sets in DriverEntry:
 *     DriverObject->DriverExtension->AddDevice = DcPnpAddDevice;
 *     DriverObject->MajorFunction[IRP_MJ_PNP] = DcPnpDispatchPnp;
 *     DriverObject->MajorFunction[IRP_MJ_POWER] = DcPnpDispatchPower;
 */

#pragma once

#define DC_PNP_FDO_SIGNATURE  0x63446E50   /* "PnDc" */

typedef struct _DC_PNP_FDO
{
    ULONG Signature;
    PDEVICE_OBJECT LowerDevice;
} DC_PNP_FDO, *PDC_PNP_FDO;

static DRIVER_ADD_DEVICE DcPnpAddDevice;
static DRIVER_DISPATCH DcPnpDispatchPnp;
static DRIVER_DISPATCH DcPnpDispatchPower;

static
NTSTATUS
NTAPI
DcPnpAddDevice(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PDEVICE_OBJECT PhysicalDeviceObject)
{
    PDEVICE_OBJECT Fdo;
    PDC_PNP_FDO Extension;
    NTSTATUS Status;

    Status = IoCreateDevice(DriverObject, sizeof(DC_PNP_FDO), NULL, FILE_DEVICE_UNKNOWN,
                            FILE_DEVICE_SECURE_OPEN, FALSE, &Fdo);
    if (!NT_SUCCESS(Status))
        return Status;

    Extension = Fdo->DeviceExtension;
    Extension->Signature = DC_PNP_FDO_SIGNATURE;
    Extension->LowerDevice = IoAttachDeviceToDeviceStack(Fdo, PhysicalDeviceObject);
    if (!Extension->LowerDevice)
    {
        IoDeleteDevice(Fdo);
        return STATUS_NO_SUCH_DEVICE;
    }

    Fdo->Flags |= DO_POWER_PAGABLE;
    Fdo->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

/* The function device object, NULL for the driver's own devices (their
   extension, if any, starts with a lock, a pointer or a counter) */
static
PDC_PNP_FDO
DcPnpFdo(
    _In_ PDEVICE_OBJECT DeviceObject)
{
    PDC_PNP_FDO Extension = DeviceObject->DeviceExtension;

    if (Extension && Extension->Signature == DC_PNP_FDO_SIGNATURE)
        return Extension;
    return NULL;
}

static
NTSTATUS
NTAPI
DcPnpDispatchPnp(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    PDC_PNP_FDO Extension = DcPnpFdo(DeviceObject);
    PDEVICE_OBJECT Lower;
    NTSTATUS Status;

    if (!Extension)
    {
        Status = Irp->IoStatus.Status;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return Status;
    }
    Lower = Extension->LowerDevice;

    switch (IoGetCurrentIrpStackLocation(Irp)->MinorFunction)
    {
        case IRP_MN_START_DEVICE:
        case IRP_MN_CANCEL_STOP_DEVICE:
        case IRP_MN_CANCEL_REMOVE_DEVICE:
        case IRP_MN_STOP_DEVICE:
        case IRP_MN_SURPRISE_REMOVAL:
            Irp->IoStatus.Status = STATUS_SUCCESS;
            break;

        /* The device keeps working until the system stops */
        case IRP_MN_QUERY_STOP_DEVICE:
        case IRP_MN_QUERY_REMOVE_DEVICE:
            Irp->IoStatus.Status = STATUS_UNSUCCESSFUL;
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return STATUS_UNSUCCESSFUL;

        case IRP_MN_QUERY_PNP_DEVICE_STATE:
            Irp->IoStatus.Information |= PNP_DEVICE_NOT_DISABLEABLE;
            Irp->IoStatus.Status = STATUS_SUCCESS;
            break;

        case IRP_MN_REMOVE_DEVICE:
            Irp->IoStatus.Status = STATUS_SUCCESS;
            IoSkipCurrentIrpStackLocation(Irp);
            Status = IoCallDriver(Lower, Irp);
            IoDetachDevice(Lower);
            IoDeleteDevice(DeviceObject);
            return Status;
    }

    IoSkipCurrentIrpStackLocation(Irp);
    return IoCallDriver(Lower, Irp);
}

static
NTSTATUS
NTAPI
DcPnpDispatchPower(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    PDC_PNP_FDO Extension = DcPnpFdo(DeviceObject);
    NTSTATUS Status;

    PoStartNextPowerIrp(Irp);
    if (!Extension)
    {
        Status = Irp->IoStatus.Status;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return Status;
    }

    IoSkipCurrentIrpStackLocation(Irp);
    return PoCallDriver(Extension->LowerDevice, Irp);
}
