/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Video device of the PowerVR2 (Holly) framebuffer
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Stands for the video port driver and a miniport: creates \Device\Video0,
 * registers it in HARDWARE\DEVICEMAP\VIDEO for win32k, and answers the
 * IOCTL_VIDEO_* requests of the display driver (framebuf.dll) with the one
 * mode the boot stub programs: 640x480, 32 bits per pixel (x8r8g8b8), in
 * video RAM at physical 0x05000000. The display driver runs in kernel mode,
 * so the frame buffer is given through its uncached P2 alias, which needs
 * no mapping.
 */

#include <ntddk.h>
#include <ntddvdeo.h>
#include <drivers/sh4/dcpnp.h>

#define NDEBUG
#include <debug.h>

#define DCVIDEO_WIDTH           640
#define DCVIDEO_HEIGHT          480
#define DCVIDEO_BPP             32
#define DCVIDEO_STRIDE          (DCVIDEO_WIDTH * DCVIDEO_BPP / 8)
#define DCVIDEO_VRAM_PHYSICAL   0x05000000UL
#define DCVIDEO_VRAM_SIZE       (8 * 1024 * 1024)
#define DCVIDEO_VRAM_P2         ((PVOID)(0xA0000000UL | DCVIDEO_VRAM_PHYSICAL))
#define DCVIDEO_TAG             'diVD'

/* Where the display driver configuration lives (dreamcast.inf) */
#define DCVIDEO_SETTINGS_KEY \
    L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\dcvideo\\Device0"

DRIVER_INITIALIZE DriverEntry;

/* ntoskrnl inbv.c (ndk/inbvfuncs.h, not available to drivers) */
VOID NTAPI InbvNotifyDisplayOwnershipLost(_In_opt_ PVOID Callback);

static
VOID
DcVideoModeInformation(
    _Out_ PVIDEO_MODE_INFORMATION Mode)
{
    RtlZeroMemory(Mode, sizeof(*Mode));
    Mode->Length = sizeof(*Mode);
    Mode->ModeIndex = 0;
    Mode->VisScreenWidth = DCVIDEO_WIDTH;
    Mode->VisScreenHeight = DCVIDEO_HEIGHT;
    Mode->ScreenStride = DCVIDEO_STRIDE;
    Mode->NumberOfPlanes = 1;
    Mode->BitsPerPlane = DCVIDEO_BPP;
    Mode->Frequency = 60;
    Mode->XMillimeter = 320;
    Mode->YMillimeter = 240;
    Mode->NumberRedBits = 8;
    Mode->NumberGreenBits = 8;
    Mode->NumberBlueBits = 8;
    Mode->RedMask = 0x00FF0000;
    Mode->GreenMask = 0x0000FF00;
    Mode->BlueMask = 0x000000FF;
    Mode->AttributeFlags = VIDEO_MODE_COLOR | VIDEO_MODE_GRAPHICS;
    Mode->VideoMemoryBitmapWidth = DCVIDEO_WIDTH;
    Mode->VideoMemoryBitmapHeight = DCVIDEO_HEIGHT;
}

static
NTSTATUS
DcVideoComplete(
    _Inout_ PIRP Irp,
    _In_ NTSTATUS Status,
    _In_ ULONG_PTR Information)
{
    Irp->IoStatus.Status = Status;
    Irp->IoStatus.Information = Information;
    IoCompleteRequest(Irp, IO_VIDEO_INCREMENT);
    return Status;
}

static
NTSTATUS
NTAPI
DcVideoCreateClose(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    UNREFERENCED_PARAMETER(DeviceObject);
    return DcVideoComplete(Irp, STATUS_SUCCESS, 0);
}

static
NTSTATUS
NTAPI
DcVideoDeviceControl(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
    ULONG InputLength = Stack->Parameters.DeviceIoControl.InputBufferLength;
    ULONG OutputLength = Stack->Parameters.DeviceIoControl.OutputBufferLength;
    PVOID Buffer = Irp->AssociatedIrp.SystemBuffer;

    UNREFERENCED_PARAMETER(DeviceObject);

    switch (Stack->Parameters.DeviceIoControl.IoControlCode)
    {
        case IOCTL_VIDEO_QUERY_NUM_AVAIL_MODES:
        {
            PVIDEO_NUM_MODES Modes = Buffer;

            if (OutputLength < sizeof(VIDEO_NUM_MODES))
                return DcVideoComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
            Modes->NumModes = 1;
            Modes->ModeInformationLength = sizeof(VIDEO_MODE_INFORMATION);
            return DcVideoComplete(Irp, STATUS_SUCCESS, sizeof(VIDEO_NUM_MODES));
        }

        case IOCTL_VIDEO_QUERY_AVAIL_MODES:
        case IOCTL_VIDEO_QUERY_CURRENT_MODE:
            if (OutputLength < sizeof(VIDEO_MODE_INFORMATION))
                return DcVideoComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
            DcVideoModeInformation(Buffer);
            return DcVideoComplete(Irp, STATUS_SUCCESS, sizeof(VIDEO_MODE_INFORMATION));

        case IOCTL_VIDEO_SET_CURRENT_MODE:
            /* The boot stub programmed the only mode */
            if ((InputLength < sizeof(VIDEO_MODE)) ||
                ((((PVIDEO_MODE)Buffer)->RequestedMode & ~VIDEO_MODE_NO_ZERO_MEMORY) != 0))
            {
                return DcVideoComplete(Irp, STATUS_INVALID_PARAMETER, 0);
            }
            /* The display driver owns the screen from now on: the boot
               video driver (and the screen debug output through it) must
               not draw over it any more, as videoprt does on the first
               open. A bug check takes the display back. */
            InbvNotifyDisplayOwnershipLost(NULL);

            if (!(((PVIDEO_MODE)Buffer)->RequestedMode & VIDEO_MODE_NO_ZERO_MEMORY))
                RtlZeroMemory(DCVIDEO_VRAM_P2, DCVIDEO_STRIDE * DCVIDEO_HEIGHT);
            return DcVideoComplete(Irp, STATUS_SUCCESS, 0);

        case IOCTL_VIDEO_RESET_DEVICE:
        case IOCTL_VIDEO_UNMAP_VIDEO_MEMORY:
        case IOCTL_VIDEO_SET_COLOR_REGISTERS:
            return DcVideoComplete(Irp, STATUS_SUCCESS, 0);

        case IOCTL_VIDEO_MAP_VIDEO_MEMORY:
        {
            PVIDEO_MEMORY_INFORMATION Memory = Buffer;

            if (OutputLength < sizeof(VIDEO_MEMORY_INFORMATION))
                return DcVideoComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
            Memory->VideoRamBase = DCVIDEO_VRAM_P2;
            Memory->VideoRamLength = DCVIDEO_VRAM_SIZE;
            Memory->FrameBufferBase = DCVIDEO_VRAM_P2;
            Memory->FrameBufferLength = DCVIDEO_STRIDE * DCVIDEO_HEIGHT;
            return DcVideoComplete(Irp, STATUS_SUCCESS, sizeof(VIDEO_MEMORY_INFORMATION));
        }

        case IOCTL_VIDEO_ENUM_MONITOR_PDO:
        {
            /* No monitor device objects: an empty list, freed by win32k */
            PVIDEO_MONITOR_DEVICE Monitors;

            if (OutputLength < sizeof(PVIDEO_MONITOR_DEVICE))
                return DcVideoComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
            Monitors = ExAllocatePoolZero(PagedPool, sizeof(VIDEO_MONITOR_DEVICE), DCVIDEO_TAG);
            if (!Monitors)
                return DcVideoComplete(Irp, STATUS_INSUFFICIENT_RESOURCES, 0);
            *(PVIDEO_MONITOR_DEVICE *)Buffer = Monitors;
            return DcVideoComplete(Irp, STATUS_SUCCESS, sizeof(PVIDEO_MONITOR_DEVICE));
        }

        case IOCTL_VIDEO_INIT_WIN32K_CALLBACKS:
        {
            /* No callouts (power, display switching) */
            PVIDEO_WIN32K_CALLBACKS Callbacks = Buffer;

            if (OutputLength >= sizeof(VIDEO_WIN32K_CALLBACKS))
            {
                Callbacks->bACPI = FALSE;
                Callbacks->pPhysDeviceObject = NULL;
                Callbacks->DualviewFlags = 0;
                return DcVideoComplete(Irp, STATUS_SUCCESS, sizeof(VIDEO_WIN32K_CALLBACKS));
            }
            return DcVideoComplete(Irp, STATUS_SUCCESS, 0);
        }

        default:
            DPRINT("DcVideo: IOCTL %lx not supported\n",
                   Stack->Parameters.DeviceIoControl.IoControlCode);
            return DcVideoComplete(Irp, STATUS_NOT_IMPLEMENTED, 0);
    }
}

/* HARDWARE\DEVICEMAP\VIDEO: \Device\Video0 and its settings key */
static
NTSTATUS
DcVideoRegisterDevice(VOID)
{
    UNICODE_STRING KeyName = RTL_CONSTANT_STRING(L"\\Registry\\Machine\\HARDWARE\\DEVICEMAP\\VIDEO");
    UNICODE_STRING DeviceValue = RTL_CONSTANT_STRING(L"\\Device\\Video0");
    UNICODE_STRING MaxValue = RTL_CONSTANT_STRING(L"MaxObjectNumber");
    static const WCHAR Settings[] = DCVIDEO_SETTINGS_KEY;
    OBJECT_ATTRIBUTES ObjectAttributes;
    ULONG MaxObjectNumber = 0;
    HANDLE Key;
    NTSTATUS Status;

    InitializeObjectAttributes(&ObjectAttributes, &KeyName,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    Status = ZwCreateKey(&Key, KEY_SET_VALUE, &ObjectAttributes, 0, NULL,
                         REG_OPTION_VOLATILE, NULL);
    if (!NT_SUCCESS(Status))
        return Status;

    Status = ZwSetValueKey(Key, &DeviceValue, 0, REG_SZ, (PVOID)Settings, sizeof(Settings));
    if (NT_SUCCESS(Status))
        Status = ZwSetValueKey(Key, &MaxValue, 0, REG_DWORD, &MaxObjectNumber, sizeof(ULONG));
    ZwClose(Key);
    return Status;
}

NTSTATUS
NTAPI
DriverEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath)
{
    UNICODE_STRING DeviceName = RTL_CONSTANT_STRING(L"\\Device\\Video0");
    PDEVICE_OBJECT DeviceObject;
    NTSTATUS Status;

    UNREFERENCED_PARAMETER(RegistryPath);

    Status = IoCreateDevice(DriverObject, 0, &DeviceName, FILE_DEVICE_VIDEO, 0,
                            FALSE, &DeviceObject);
    if (!NT_SUCCESS(Status))
        return Status;

    DriverObject->MajorFunction[IRP_MJ_CREATE] = DcVideoCreateClose;
    DriverObject->MajorFunction[IRP_MJ_CLOSE] = DcVideoCreateClose;
    DriverObject->MajorFunction[IRP_MJ_CLEANUP] = DcVideoCreateClose;
    DriverObject->MajorFunction[IRP_MJ_DEVICE_CONTROL] = DcVideoDeviceControl;
    /* The display adapter's node of the device tree (Enum\Root\DC_VIDEO) */
    DriverObject->DriverExtension->AddDevice = DcPnpAddDevice;
    DriverObject->MajorFunction[IRP_MJ_PNP] = DcPnpDispatchPnp;
    DriverObject->MajorFunction[IRP_MJ_POWER] = DcPnpDispatchPower;
    DeviceObject->Flags &= ~DO_DEVICE_INITIALIZING;

    Status = DcVideoRegisterDevice();
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DcVideo: cannot register \\Device\\Video0 (0x%lx)\n", Status);
        IoDeleteDevice(DeviceObject);
        return Status;
    }

    DPRINT1("DcVideo: %ux%u, %u bits per pixel, frame buffer at %p\n",
            DCVIDEO_WIDTH, DCVIDEO_HEIGHT, DCVIDEO_BPP, DCVIDEO_VRAM_P2);
    return STATUS_SUCCESS;
}
