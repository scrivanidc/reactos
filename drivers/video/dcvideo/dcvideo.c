/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Video device of the PowerVR2 (Holly) framebuffer
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Stands for the video port driver and a miniport: creates \Device\Video0,
 * registers it in HARDWARE\DEVICEMAP\VIDEO for win32k, and answers the
 * IOCTL_VIDEO_* requests of the display driver (framebuf.dll). Two modes,
 * both 640x480 in video RAM at physical 0x05000000:
 *   0  32 bits per pixel (x8r8g8b8), the one the boot stub programs;
 *   1  16 bits per pixel (r5g6b5): half the bytes to move for every
 *      drawing operation, which is what the SH-4 spends its time on.
 * Setting a mode reprograms the pixel format and the displayed size of the
 * framebuffer; the timings the boot stub chose (VGA or interlaced TV)
 * stay.
 *
 * The display driver runs in kernel mode and is given a mapping of the
 * framebuffer. By default it is cached write-through (the memory manager
 * maps device memory that way when asked for a cached mapping): writes
 * still reach the video RAM at once, but reads (screen to screen copies,
 * blending, the pixels under the pointer) come from the cache instead of
 * the slow bus. DcVramCache = 0 (REG_DWORD, in the Device0 key) gives the
 * uncached P2 alias instead, as before.
 *
 * Single writes to the video RAM go at about 32 MB/s whatever their width;
 * the SH-4 store queues send 32 bytes in one burst, at about 81 MB/s. The
 * kernel's TLB miss handler maps the video RAM in the store queue area
 * (ke/sh4/trap.S); after a self-test, IOCTL_DCVIDEO_QUERY_STORE_QUEUES
 * tells the display driver where the frame buffer is there.
 * DcStoreQueues = 0 (REG_DWORD, Device0 key) switches that off.
 */

#include <ntddk.h>
#include <ntddvdeo.h>
#include <drivers/sh4/dcpnp.h>
#include <drivers/sh4/dcvideo.h>
#include <sh4/dreamcast.h>

#define NDEBUG
#include <debug.h>

#define DCVIDEO_WIDTH           640
#define DCVIDEO_HEIGHT          480
#define DCVIDEO_MAX_STRIDE      (DCVIDEO_WIDTH * 4)
#define DCVIDEO_FRAME_SIZE      (DCVIDEO_MAX_STRIDE * DCVIDEO_HEIGHT)
#define DCVIDEO_VRAM_P2         ((PVOID)(0xA0000000UL | PVR_VRAM_PHYS_BASE))
#define DCVIDEO_TAG             'diVD'

/* The video RAM in the store queue area, and where the self-test writes
   (past any frame buffer, never displayed) */
#define DCVIDEO_SQ_AREA         0xE0000000UL
#define DCVIDEO_SQ_TEST_OFFSET  0x00400000UL

/* Where the display driver configuration lives (dreamcast.inf) */
#define DCVIDEO_SETTINGS_KEY \
    L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\dcvideo\\Device0"

DRIVER_INITIALIZE DriverEntry;

/* ntoskrnl inbv.c (ndk/inbvfuncs.h, not available to drivers) */
typedef BOOLEAN (NTAPI *DCVIDEO_RESET_DISPLAY)(_In_ ULONG Columns, _In_ ULONG Rows);
VOID NTAPI InbvNotifyDisplayOwnershipLost(_In_opt_ DCVIDEO_RESET_DISPLAY Callback);

typedef struct _DCVIDEO_MODE
{
    ULONG BitsPerPixel;
    ULONG Depth;            /* PVR_FB_DEPTH_* */
    ULONG RedMask;
    ULONG GreenMask;
    ULONG BlueMask;
    UCHAR RedBits;
    UCHAR GreenBits;
    UCHAR BlueBits;
} DCVIDEO_MODE;

static const DCVIDEO_MODE DcVideoModes[] =
{
    { 32, PVR_FB_DEPTH_RGB0888, 0x00FF0000, 0x0000FF00, 0x000000FF, 8, 8, 8 },
    { 16, PVR_FB_DEPTH_RGB565,  0x0000F800, 0x000007E0, 0x0000001F, 5, 6, 5 },
};

#define DCVIDEO_MODE_COUNT      (sizeof(DcVideoModes) / sizeof(DcVideoModes[0]))

/* The mode on the screen (the boot stub's is mode 0) */
static ULONG DcVideoCurrentMode;

/* The framebuffer as the display driver sees it */
static PVOID DcVideoFrameBuffer = DCVIDEO_VRAM_P2;

/* Its store queue alias, 0 when not to be used */
static ULONG_PTR DcVideoStoreQueues;

static
ULONG
DcVideoStride(
    _In_ ULONG ModeIndex)
{
    return DCVIDEO_WIDTH * DcVideoModes[ModeIndex].BitsPerPixel / 8;
}

static
ULONG
DcVideoRead(
    _In_ ULONG Offset)
{
    return READ_REGISTER_ULONG((volatile ULONG *)PVR_REG(Offset));
}

static
VOID
DcVideoWrite(
    _In_ ULONG Offset,
    _In_ ULONG Value)
{
    WRITE_REGISTER_ULONG((volatile ULONG *)PVR_REG(Offset), Value);
}

/* Pixel format and displayed size of a mode; also called at a bug check,
   so registers only */
static
VOID
DcVideoProgramMode(
    _In_ ULONG ModeIndex)
{
    ULONG Pitch = DcVideoStride(ModeIndex);
    ULONG Words = Pitch / 4;
    BOOLEAN Interlaced = (DcVideoRead(PVR_IL_CFG) & PVR_IL_CFG_INTERLACE) != 0;
    ULONG Value;

    /* Displayed size: line length in 32-bit words, line count and the
       modulo between lines; in interlaced mode each field skips one line
       (boot/sh4/video.c) */
    Value = Words - 1;
    if (Interlaced)
    {
        Value |= ((Words + 1) << 20) | (((DCVIDEO_HEIGHT / 2) - 1) << 10);
        DcVideoWrite(PVR_FB_IL_ADDR, DcVideoRead(PVR_FB_ADDR) + Pitch);
    }
    else
    {
        Value |= (1 << 20) | ((DCVIDEO_HEIGHT - 1) << 10);
    }
    DcVideoWrite(PVR_FB_SIZE, Value);
    DcVideoWrite(PVR_RENDER_MODULO, Pitch / 8);

    Value = DcVideoRead(PVR_FB_CFG_1) & ~(3UL << PVR_FB_CFG_1_DEPTH_SHIFT);
    Value |= DcVideoModes[ModeIndex].Depth << PVR_FB_CFG_1_DEPTH_SHIFT;
    DcVideoWrite(PVR_FB_CFG_1, Value);

    DcVideoCurrentMode = ModeIndex;
}

/* A bug check takes the screen back for the boot video driver, which draws
   in the boot stub's mode */
static
BOOLEAN
NTAPI
DcVideoResetDisplay(
    _In_ ULONG Columns,
    _In_ ULONG Rows)
{
    UNREFERENCED_PARAMETER(Columns);
    UNREFERENCED_PARAMETER(Rows);

    if (DcVideoCurrentMode != 0)
        DcVideoProgramMode(0);
    return TRUE;
}

static
VOID
DcVideoModeInformation(
    _In_ ULONG ModeIndex,
    _Out_ PVIDEO_MODE_INFORMATION Mode)
{
    const DCVIDEO_MODE *Format = &DcVideoModes[ModeIndex];

    RtlZeroMemory(Mode, sizeof(*Mode));
    Mode->Length = sizeof(*Mode);
    Mode->ModeIndex = ModeIndex;
    Mode->VisScreenWidth = DCVIDEO_WIDTH;
    Mode->VisScreenHeight = DCVIDEO_HEIGHT;
    Mode->ScreenStride = DcVideoStride(ModeIndex);
    Mode->NumberOfPlanes = 1;
    Mode->BitsPerPlane = Format->BitsPerPixel;
    Mode->Frequency = 60;
    Mode->XMillimeter = 320;
    Mode->YMillimeter = 240;
    Mode->NumberRedBits = Format->RedBits;
    Mode->NumberGreenBits = Format->GreenBits;
    Mode->NumberBlueBits = Format->BlueBits;
    Mode->RedMask = Format->RedMask;
    Mode->GreenMask = Format->GreenMask;
    Mode->BlueMask = Format->BlueMask;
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
            Modes->NumModes = DCVIDEO_MODE_COUNT;
            Modes->ModeInformationLength = sizeof(VIDEO_MODE_INFORMATION);
            return DcVideoComplete(Irp, STATUS_SUCCESS, sizeof(VIDEO_NUM_MODES));
        }

        case IOCTL_VIDEO_QUERY_AVAIL_MODES:
        {
            PVIDEO_MODE_INFORMATION Modes = Buffer;
            ULONG i;

            if (OutputLength < DCVIDEO_MODE_COUNT * sizeof(VIDEO_MODE_INFORMATION))
                return DcVideoComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
            for (i = 0; i < DCVIDEO_MODE_COUNT; i++)
                DcVideoModeInformation(i, &Modes[i]);
            return DcVideoComplete(Irp, STATUS_SUCCESS,
                                   DCVIDEO_MODE_COUNT * sizeof(VIDEO_MODE_INFORMATION));
        }

        case IOCTL_VIDEO_QUERY_CURRENT_MODE:
            if (OutputLength < sizeof(VIDEO_MODE_INFORMATION))
                return DcVideoComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
            DcVideoModeInformation(DcVideoCurrentMode, Buffer);
            return DcVideoComplete(Irp, STATUS_SUCCESS, sizeof(VIDEO_MODE_INFORMATION));

        case IOCTL_VIDEO_SET_CURRENT_MODE:
        {
            ULONG ModeIndex;

            if (InputLength < sizeof(VIDEO_MODE))
                return DcVideoComplete(Irp, STATUS_INVALID_PARAMETER, 0);
            ModeIndex = ((PVIDEO_MODE)Buffer)->RequestedMode & ~VIDEO_MODE_NO_ZERO_MEMORY;
            if (ModeIndex >= DCVIDEO_MODE_COUNT)
                return DcVideoComplete(Irp, STATUS_INVALID_PARAMETER, 0);

            /* The display driver owns the screen from now on: the boot
               video driver (and the screen debug output through it) must
               not draw over it any more, as videoprt does on the first
               open. A bug check takes the display back. */
            InbvNotifyDisplayOwnershipLost(DcVideoResetDisplay);

            DcVideoProgramMode(ModeIndex);
            if (!(((PVIDEO_MODE)Buffer)->RequestedMode & VIDEO_MODE_NO_ZERO_MEMORY))
                RtlZeroMemory(DcVideoFrameBuffer, DcVideoStride(ModeIndex) * DCVIDEO_HEIGHT);
            DPRINT1("DcVideo: mode %lu: %ux%u, %lu bits per pixel\n",
                    ModeIndex, DCVIDEO_WIDTH, DCVIDEO_HEIGHT,
                    DcVideoModes[ModeIndex].BitsPerPixel);
            return DcVideoComplete(Irp, STATUS_SUCCESS, 0);
        }

        case IOCTL_VIDEO_RESET_DEVICE:
        case IOCTL_VIDEO_UNMAP_VIDEO_MEMORY:
        case IOCTL_VIDEO_SET_COLOR_REGISTERS:
            return DcVideoComplete(Irp, STATUS_SUCCESS, 0);

        case IOCTL_VIDEO_MAP_VIDEO_MEMORY:
        {
            /* The mapping made at load time stays for good */
            PVIDEO_MEMORY_INFORMATION Memory = Buffer;

            if (OutputLength < sizeof(VIDEO_MEMORY_INFORMATION))
                return DcVideoComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
            Memory->VideoRamBase = DcVideoFrameBuffer;
            Memory->VideoRamLength = DCVIDEO_FRAME_SIZE;
            Memory->FrameBufferBase = DcVideoFrameBuffer;
            Memory->FrameBufferLength = DcVideoStride(DcVideoCurrentMode) * DCVIDEO_HEIGHT;
            return DcVideoComplete(Irp, STATUS_SUCCESS, sizeof(VIDEO_MEMORY_INFORMATION));
        }

        case IOCTL_DCVIDEO_QUERY_STORE_QUEUES:
        {
            PDCVIDEO_STORE_QUEUES Queues = Buffer;

            if (!DcVideoStoreQueues)
                return DcVideoComplete(Irp, STATUS_NOT_SUPPORTED, 0);
            if (OutputLength < sizeof(DCVIDEO_STORE_QUEUES))
                return DcVideoComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
            Queues->FrameBuffer = DcVideoStoreQueues;
            return DcVideoComplete(Irp, STATUS_SUCCESS, sizeof(DCVIDEO_STORE_QUEUES));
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

/*
 * Two bursts through the store queues to video RAM past the frame buffer,
 * read back uncached: the TLB mapping and the bus take them as they should
 * before the display driver draws that way. A write to a queue waits for
 * its previous burst (as KallistiOS sq_wait does).
 */
static
BOOLEAN
DcVideoTestStoreQueues(VOID)
{
    volatile ULONG *Queue = (volatile ULONG *)(DCVIDEO_SQ_AREA + DCVIDEO_SQ_TEST_OFFSET);
    volatile ULONG *Check = (volatile ULONG *)(0xA0000000UL |
                                               (PVR_VRAM_PHYS_BASE + DCVIDEO_SQ_TEST_OFFSET));
    ULONG i;

    for (i = 0; i < 16; i++)
        Check[i] = 0;
    for (i = 0; i < 16; i++)
        Queue[i] = 0x5AC30000UL ^ (i * 0x01010101UL);
    __asm__ __volatile__("pref @%0" : : "r"(&Queue[0]) : "memory");
    __asm__ __volatile__("pref @%0" : : "r"(&Queue[8]) : "memory");
    Queue[0] = 0;
    Queue[8] = 0;

    for (i = 0; i < 16; i++)
    {
        if (Check[i] != (0x5AC30000UL ^ (i * 0x01010101UL)))
        {
            DPRINT1("DcVideo: store queue self-test failed at word %lu: %08lx\n",
                    i, Check[i]);
            return FALSE;
        }
    }
    return TRUE;
}

/* The framebuffer mapping for the display driver (see the top) */
static
VOID
DcVideoMapFrameBuffer(VOID)
{
    RTL_QUERY_REGISTRY_TABLE Table[3];
    ULONG Cached = 1, StoreQueues = 1, Default = 1;
    PHYSICAL_ADDRESS Physical;
    PVOID Mapping;

    RtlZeroMemory(Table, sizeof(Table));
    Table[0].Flags = RTL_QUERY_REGISTRY_DIRECT;
    Table[0].Name = L"DcVramCache";
    Table[0].EntryContext = &Cached;
    Table[0].DefaultType = REG_DWORD;
    Table[0].DefaultData = &Default;
    Table[0].DefaultLength = sizeof(ULONG);
    Table[1].Flags = RTL_QUERY_REGISTRY_DIRECT;
    Table[1].Name = L"DcStoreQueues";
    Table[1].EntryContext = &StoreQueues;
    Table[1].DefaultType = REG_DWORD;
    Table[1].DefaultData = &Default;
    Table[1].DefaultLength = sizeof(ULONG);
    RtlQueryRegistryValues(RTL_REGISTRY_ABSOLUTE, DCVIDEO_SETTINGS_KEY, Table, NULL, NULL);

    /* The frame buffer is at the start of the video RAM */
    if (StoreQueues && DcVideoTestStoreQueues())
        DcVideoStoreQueues = DCVIDEO_SQ_AREA;

    if (!Cached)
        return;

    Physical.QuadPart = PVR_VRAM_PHYS_BASE;
    Mapping = MmMapIoSpace(Physical, DCVIDEO_FRAME_SIZE, MmCached);
    if (Mapping)
        DcVideoFrameBuffer = Mapping;
    else
        DPRINT1("DcVideo: cannot map the frame buffer cached, using it uncached\n");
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

    DcVideoMapFrameBuffer();
    DPRINT1("DcVideo: %ux%u, %lu modes, frame buffer at %p (%s)\n",
            DCVIDEO_WIDTH, DCVIDEO_HEIGHT, (ULONG)DCVIDEO_MODE_COUNT, DcVideoFrameBuffer,
            (DcVideoFrameBuffer == DCVIDEO_VRAM_P2) ? "uncached" : "cached write-through");
    DPRINT1("DcVideo: store queues %s\n", DcVideoStoreQueues ? "on" : "off");
    return STATUS_SUCCESS;
}
