/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Disk driver for the SD card on the SCI port
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The card sits on the SCI or on the serial port (SCIF), whichever the boot
 * stub found it on (u.Sh4.SdPort).
 *
 * A legacy (non-PnP) disk driver, linked into the kernel image and started
 * as a built-in driver (IoCreateDriver) since the Dreamcast boot stub loads
 * no driver images. It plays the roles of the class driver and of the
 * partition manager for the one card:
 *
 *   \Device\Harddisk0\DR0          the whole card
 *   \Device\Harddisk0\Partition0   symbolic link to DR0
 *   \Device\Harddisk0\PartitionN   the primary partitions in use (not
 *                                  extended), numbered from 1 in MBR order
 *
 * Transfers are programmed I/O through sdspi.c, one 512-byte block at a
 * time, serialized by a guarded mutex. Writes complete when the card has
 * stored the data, so flushes have nothing left to do.
 *
 * Cache coherency: every cached mapping of a page shares the cache color
 * of its P1 alias (mappings of another color are uncached, see sh4/mm.h),
 * so read data is stored through P1 and written back to memory from
 * there. Data to write is first written back to memory from P1, then read
 * through the uncached P2 alias: a clean P1 line left from earlier could be
 * older than what an uncached mapping stored since.
 */

#include <ntddk.h>
#include <ntdddisk.h>
#include <ntddstor.h>

#include "sdspi.h"

#define NDEBUG
#include <debug.h>

#define DCSD_SECTOR_SIZE        512
#define DCSD_SECTOR_SHIFT       9
#define DCSD_MAX_PARTITIONS     4
#define DCSD_TAG                'DSCD'

/* P1: the cached, untranslated alias of a physical address; P2: uncached */
#define DCSD_P1(Physical)       ((PUCHAR)(0x80000000UL | (ULONG_PTR)(Physical)))
#define DCSD_P2(Physical)       ((PUCHAR)(0xA0000000UL | (ULONG_PTR)(Physical)))

typedef struct _DCSD_EXTENSION
{
    PDEVICE_OBJECT DeviceObject;
    ULONG PartitionNumber;          /* 0: the whole disk */
    UCHAR PartitionType;
    BOOLEAN BootIndicator;
    ULONGLONG StartingSector;
    ULONGLONG SectorCount;
} DCSD_EXTENSION, *PDCSD_EXTENSION;

static KGUARDED_MUTEX DcSdLock;
static uint32_t DcSdSectorCount;
static ULONG DcSdSignature;
static UCHAR DcSdBuffer[DCSD_SECTOR_SIZE] __attribute__((aligned(32)));

DRIVER_INITIALIZE DcSdDriverEntry;

/* Where the boot stub found the card (ke/sh4/kiinit.c); the kernel does not
   probe the SCIF itself, which would disturb the serial debug output */
extern ULONG KiSh4BootSdPort;

/* Fill the geometry the class driver would report: 255 heads, 63 sectors */
static
VOID
DcSdGetGeometry(
    _Out_ PDISK_GEOMETRY Geometry)
{
    Geometry->MediaType = FixedMedia;
    Geometry->TracksPerCylinder = 255;
    Geometry->SectorsPerTrack = 63;
    Geometry->BytesPerSector = DCSD_SECTOR_SIZE;
    Geometry->Cylinders.QuadPart = DcSdSectorCount / (255 * 63);
}

static
VOID
DcSdGetPartitionInformation(
    _In_ PDCSD_EXTENSION Extension,
    _Out_ PPARTITION_INFORMATION_EX Information)
{
    RtlZeroMemory(Information, sizeof(*Information));
    Information->PartitionStyle = PARTITION_STYLE_MBR;
    Information->StartingOffset.QuadPart = Extension->StartingSector << DCSD_SECTOR_SHIFT;
    Information->PartitionLength.QuadPart = Extension->SectorCount << DCSD_SECTOR_SHIFT;
    Information->PartitionNumber = Extension->PartitionNumber;
    Information->RewritePartition = FALSE;
    Information->Mbr.PartitionType = Extension->PartitionType;
    Information->Mbr.BootIndicator = Extension->BootIndicator;
    Information->Mbr.RecognizedPartition = (Extension->PartitionNumber != 0);
    Information->Mbr.HiddenSectors = (ULONG)Extension->StartingSector;
}

/* Read sectors into the buffer an MDL describes, through its P1 alias */
static
NTSTATUS
DcSdReadToMdl(
    _In_ PMDL Mdl,
    _In_ ULONGLONG Sector,
    _In_ ULONG Length)
{
    PPFN_NUMBER Page = MmGetMdlPfnArray(Mdl);
    ULONG Offset = MmGetMdlByteOffset(Mdl);
    ULONG Done, Chunk, Copied, Retries;

    for (Done = 0; Done < Length; Done += DCSD_SECTOR_SIZE, Sector++)
    {
        Retries = DcSdRetryCount();
        if (DcSdReadBlock((ULONG)Sector, DcSdBuffer) != 0)
        {
            DPRINT1("DcSd: sector %I64u: %s\n", Sector, DcSdStatus());
            return STATUS_IO_DEVICE_ERROR;
        }
        if (DcSdRetryCount() != Retries)
        {
            DPRINT1("DcSd: sector %I64u read %lu more time(s): %s\n",
                    Sector, DcSdRetryCount() - Retries, DcSdStatus());
        }

        /* A sector may straddle two pages of the buffer */
        for (Copied = 0; Copied < DCSD_SECTOR_SIZE; Copied += Chunk)
        {
            ULONG Position = Offset + Done + Copied;

            Chunk = min(DCSD_SECTOR_SIZE - Copied, PAGE_SIZE - (Position & (PAGE_SIZE - 1)));
            RtlCopyMemory(DCSD_P1((Page[Position >> PAGE_SHIFT] << PAGE_SHIFT) +
                                  (Position & (PAGE_SIZE - 1))),
                          DcSdBuffer + Copied,
                          Chunk);
        }
    }

    /* Write the data back to memory for uncached mappings and devices, and
       drop stale instructions in case the buffer holds code */
    KeFlushIoBuffers(Mdl, TRUE, TRUE);
    KeFlushIoBuffers(Mdl, TRUE, FALSE);
    return STATUS_SUCCESS;
}

/* Write sectors from the buffer an MDL describes, through its P2 alias */
static
NTSTATUS
DcSdWriteFromMdl(
    _In_ PMDL Mdl,
    _In_ ULONGLONG Sector,
    _In_ ULONG Length)
{
    PPFN_NUMBER Page = MmGetMdlPfnArray(Mdl);
    ULONG Offset = MmGetMdlByteOffset(Mdl);
    ULONG Done, Chunk, Copied, Retries;

    /* Dirty cached data to memory first (see the top of this file) */
    KeFlushIoBuffers(Mdl, FALSE, TRUE);

    for (Done = 0; Done < Length; Done += DCSD_SECTOR_SIZE, Sector++)
    {
        /* A sector may straddle two pages of the buffer */
        for (Copied = 0; Copied < DCSD_SECTOR_SIZE; Copied += Chunk)
        {
            ULONG Position = Offset + Done + Copied;

            Chunk = min(DCSD_SECTOR_SIZE - Copied, PAGE_SIZE - (Position & (PAGE_SIZE - 1)));
            RtlCopyMemory(DcSdBuffer + Copied,
                          DCSD_P2((Page[Position >> PAGE_SHIFT] << PAGE_SHIFT) +
                                  (Position & (PAGE_SIZE - 1))),
                          Chunk);
        }

        Retries = DcSdRetryCount();
        if (DcSdWriteBlock((ULONG)Sector, DcSdBuffer) != 0)
        {
            DPRINT1("DcSd: writing sector %I64u: %s\n", Sector, DcSdStatus());
            return STATUS_IO_DEVICE_ERROR;
        }
        if (DcSdRetryCount() != Retries)
        {
            DPRINT1("DcSd: sector %I64u written %lu more time(s): %s\n",
                    Sector, DcSdRetryCount() - Retries, DcSdStatus());
        }
    }
    return STATUS_SUCCESS;
}

static
NTSTATUS
DcSdCompleteRequest(
    _In_ PIRP Irp,
    _In_ NTSTATUS Status,
    _In_ ULONG_PTR Information)
{
    Irp->IoStatus.Status = Status;
    Irp->IoStatus.Information = Information;
    IoCompleteRequest(Irp, IO_DISK_INCREMENT);
    return Status;
}

static
NTSTATUS
NTAPI
DcSdCreateClose(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    UNREFERENCED_PARAMETER(DeviceObject);
    return DcSdCompleteRequest(Irp, STATUS_SUCCESS, 0);
}

static
NTSTATUS
NTAPI
DcSdReadWrite(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    PDCSD_EXTENSION Extension = DeviceObject->DeviceExtension;
    PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
    ULONGLONG Offset = Stack->Parameters.Read.ByteOffset.QuadPart;
    ULONG Length = Stack->Parameters.Read.Length;
    NTSTATUS Status;

    if ((Offset | Length) & (DCSD_SECTOR_SIZE - 1))
        return DcSdCompleteRequest(Irp, STATUS_INVALID_PARAMETER, 0);
    if ((Offset >> DCSD_SECTOR_SHIFT) >= Extension->SectorCount)
        return DcSdCompleteRequest(Irp, STATUS_END_OF_FILE, 0);
    if (((Offset + Length) >> DCSD_SECTOR_SHIFT) > Extension->SectorCount)
        return DcSdCompleteRequest(Irp, STATUS_INVALID_PARAMETER, 0);
    if (!Length)
        return DcSdCompleteRequest(Irp, STATUS_SUCCESS, 0);
    if (!Irp->MdlAddress)
        return DcSdCompleteRequest(Irp, STATUS_INVALID_PARAMETER, 0);

    KeAcquireGuardedMutex(&DcSdLock);
    if (Stack->MajorFunction == IRP_MJ_WRITE)
    {
        Status = DcSdWriteFromMdl(Irp->MdlAddress,
                                  Extension->StartingSector + (Offset >> DCSD_SECTOR_SHIFT),
                                  Length);
    }
    else
    {
        Status = DcSdReadToMdl(Irp->MdlAddress,
                               Extension->StartingSector + (Offset >> DCSD_SECTOR_SHIFT),
                               Length);
    }
    KeReleaseGuardedMutex(&DcSdLock);

    return DcSdCompleteRequest(Irp, Status, NT_SUCCESS(Status) ? Length : 0);
}

static
NTSTATUS
NTAPI
DcSdDeviceControl(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    PDCSD_EXTENSION Extension = DeviceObject->DeviceExtension;
    PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
    ULONG OutputLength = Stack->Parameters.DeviceIoControl.OutputBufferLength;
    PVOID Buffer = Irp->AssociatedIrp.SystemBuffer;
    ULONG Code = Stack->Parameters.DeviceIoControl.IoControlCode;

    switch (Code)
    {
        case IOCTL_DISK_GET_DRIVE_GEOMETRY:
            if (OutputLength < sizeof(DISK_GEOMETRY))
                return DcSdCompleteRequest(Irp, STATUS_BUFFER_TOO_SMALL, 0);
            DcSdGetGeometry(Buffer);
            return DcSdCompleteRequest(Irp, STATUS_SUCCESS, sizeof(DISK_GEOMETRY));

        case IOCTL_DISK_GET_DRIVE_GEOMETRY_EX:
        {
            PDISK_GEOMETRY_EX GeometryEx = Buffer;

            if (OutputLength < FIELD_OFFSET(DISK_GEOMETRY_EX, Data))
                return DcSdCompleteRequest(Irp, STATUS_BUFFER_TOO_SMALL, 0);
            DcSdGetGeometry(&GeometryEx->Geometry);
            GeometryEx->DiskSize.QuadPart = (ULONGLONG)DcSdSectorCount << DCSD_SECTOR_SHIFT;
            return DcSdCompleteRequest(Irp, STATUS_SUCCESS, FIELD_OFFSET(DISK_GEOMETRY_EX, Data));
        }

        case IOCTL_DISK_GET_PARTITION_INFO:
        {
            PPARTITION_INFORMATION Information = Buffer;
            PARTITION_INFORMATION_EX InformationEx;

            if (OutputLength < sizeof(PARTITION_INFORMATION))
                return DcSdCompleteRequest(Irp, STATUS_BUFFER_TOO_SMALL, 0);
            DcSdGetPartitionInformation(Extension, &InformationEx);
            Information->StartingOffset = InformationEx.StartingOffset;
            Information->PartitionLength = InformationEx.PartitionLength;
            Information->HiddenSectors = InformationEx.Mbr.HiddenSectors;
            Information->PartitionNumber = InformationEx.PartitionNumber;
            Information->PartitionType = InformationEx.Mbr.PartitionType;
            Information->BootIndicator = InformationEx.Mbr.BootIndicator;
            Information->RecognizedPartition = InformationEx.Mbr.RecognizedPartition;
            Information->RewritePartition = FALSE;
            return DcSdCompleteRequest(Irp, STATUS_SUCCESS, sizeof(PARTITION_INFORMATION));
        }

        case IOCTL_DISK_GET_PARTITION_INFO_EX:
            if (OutputLength < sizeof(PARTITION_INFORMATION_EX))
                return DcSdCompleteRequest(Irp, STATUS_BUFFER_TOO_SMALL, 0);
            DcSdGetPartitionInformation(Extension, Buffer);
            return DcSdCompleteRequest(Irp, STATUS_SUCCESS, sizeof(PARTITION_INFORMATION_EX));

        case IOCTL_DISK_GET_LENGTH_INFO:
            if (OutputLength < sizeof(GET_LENGTH_INFORMATION))
                return DcSdCompleteRequest(Irp, STATUS_BUFFER_TOO_SMALL, 0);
            ((PGET_LENGTH_INFORMATION)Buffer)->Length.QuadPart =
                Extension->SectorCount << DCSD_SECTOR_SHIFT;
            return DcSdCompleteRequest(Irp, STATUS_SUCCESS, sizeof(GET_LENGTH_INFORMATION));

        case IOCTL_STORAGE_GET_DEVICE_NUMBER:
        {
            PSTORAGE_DEVICE_NUMBER Number = Buffer;

            if (OutputLength < sizeof(STORAGE_DEVICE_NUMBER))
                return DcSdCompleteRequest(Irp, STATUS_BUFFER_TOO_SMALL, 0);
            Number->DeviceType = FILE_DEVICE_DISK;
            Number->DeviceNumber = 0;
            Number->PartitionNumber = Extension->PartitionNumber;
            return DcSdCompleteRequest(Irp, STATUS_SUCCESS, sizeof(STORAGE_DEVICE_NUMBER));
        }

        case IOCTL_DISK_CHECK_VERIFY:
        case IOCTL_STORAGE_CHECK_VERIFY:
        case IOCTL_STORAGE_CHECK_VERIFY2:
            return DcSdCompleteRequest(Irp, STATUS_SUCCESS, 0);

        case IOCTL_DISK_IS_WRITABLE:
            return DcSdCompleteRequest(Irp, STATUS_SUCCESS, 0);

        default:
            DPRINT("DcSd: IOCTL %lx not supported\n", Code);
            return DcSdCompleteRequest(Irp, STATUS_INVALID_DEVICE_REQUEST, 0);
    }
}

static
NTSTATUS
DcSdCreateDisk(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PCWSTR Name,
    _In_ ULONG PartitionNumber,
    _In_opt_ const UCHAR *Entry)
{
    UNICODE_STRING DeviceName;
    PDEVICE_OBJECT DeviceObject;
    PDCSD_EXTENSION Extension;
    NTSTATUS Status;

    RtlInitUnicodeString(&DeviceName, Name);
    Status = IoCreateDevice(DriverObject,
                            sizeof(DCSD_EXTENSION),
                            &DeviceName,
                            FILE_DEVICE_DISK,
                            0,
                            FALSE,
                            &DeviceObject);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DcSd: cannot create %wZ (0x%lx)\n", &DeviceName, Status);
        return Status;
    }

    Extension = DeviceObject->DeviceExtension;
    RtlZeroMemory(Extension, sizeof(*Extension));
    Extension->DeviceObject = DeviceObject;
    Extension->PartitionNumber = PartitionNumber;
    if (Entry)
    {
        Extension->BootIndicator = (Entry[0] & 0x80) ? TRUE : FALSE;
        Extension->PartitionType = Entry[4];
        Extension->StartingSector = Entry[8] | (Entry[9] << 8) | (Entry[10] << 16) |
                                    ((ULONG)Entry[11] << 24);
        Extension->SectorCount = Entry[12] | (Entry[13] << 8) | (Entry[14] << 16) |
                                 ((ULONG)Entry[15] << 24);
    }
    else
    {
        Extension->SectorCount = DcSdSectorCount;
    }

    DeviceObject->Flags |= DO_DIRECT_IO;
    DeviceObject->AlignmentRequirement = FILE_BYTE_ALIGNMENT;
    DeviceObject->SectorSize = DCSD_SECTOR_SIZE;
    DeviceObject->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

NTSTATUS
NTAPI
DcSdDriverEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath)
{
    static const PCWSTR PartitionNames[DCSD_MAX_PARTITIONS] =
    {
        L"\\Device\\Harddisk0\\Partition1",
        L"\\Device\\Harddisk0\\Partition2",
        L"\\Device\\Harddisk0\\Partition3",
        L"\\Device\\Harddisk0\\Partition4",
    };
    UNICODE_STRING Name = RTL_CONSTANT_STRING(L"\\Device\\Harddisk0");
    UNICODE_STRING DiskName = RTL_CONSTANT_STRING(L"\\Device\\Harddisk0\\DR0");
    UNICODE_STRING LinkName = RTL_CONSTANT_STRING(L"\\Device\\Harddisk0\\Partition0");
    OBJECT_ATTRIBUTES ObjectAttributes;
    HANDLE Directory;
    NTSTATUS Status;
    ULONG i, Partitions = 0;
    const UCHAR *Entry;

    UNREFERENCED_PARAMETER(RegistryPath);

    KeInitializeGuardedMutex(&DcSdLock);

    DcSdSelectPort((KiSh4BootSdPort == DC_SD_PORT_SCIF) ? DC_SD_PORT_SCIF : DC_SD_PORT_SCI);
    if (DcSdInit() != 0 || DcSdReadCapacity(&DcSdSectorCount) != 0)
    {
        DPRINT1("DcSd: no SD card on the %s port: %s\n",
                (DcSdGetPort() == DC_SD_PORT_SCIF) ? "SCIF" : "SCI", DcSdStatus());
        return STATUS_NO_SUCH_DEVICE;
    }

    InitializeObjectAttributes(&ObjectAttributes,
                               &Name,
                               OBJ_CASE_INSENSITIVE | OBJ_PERMANENT | OBJ_KERNEL_HANDLE,
                               NULL,
                               NULL);
    Status = ZwCreateDirectoryObject(&Directory, DIRECTORY_ALL_ACCESS, &ObjectAttributes);
    if (!NT_SUCCESS(Status))
        return Status;
    ZwClose(Directory);

    DriverObject->MajorFunction[IRP_MJ_CREATE] = DcSdCreateClose;
    DriverObject->MajorFunction[IRP_MJ_CLOSE] = DcSdCreateClose;
    DriverObject->MajorFunction[IRP_MJ_CLEANUP] = DcSdCreateClose;
    /* Writes are synchronous: nothing to flush */
    DriverObject->MajorFunction[IRP_MJ_FLUSH_BUFFERS] = DcSdCreateClose;
    DriverObject->MajorFunction[IRP_MJ_SHUTDOWN] = DcSdCreateClose;
    DriverObject->MajorFunction[IRP_MJ_READ] = DcSdReadWrite;
    DriverObject->MajorFunction[IRP_MJ_WRITE] = DcSdReadWrite;
    DriverObject->MajorFunction[IRP_MJ_DEVICE_CONTROL] = DcSdDeviceControl;

    Status = DcSdCreateDisk(DriverObject, DiskName.Buffer, 0, NULL);
    if (!NT_SUCCESS(Status))
        return Status;
    IoCreateSymbolicLink(&LinkName, &DiskName);
    IoGetConfigurationInformation()->DiskCount++;

    /* The partition devices: the primary partitions in use, not extended */
    KeAcquireGuardedMutex(&DcSdLock);
    i = DcSdReadBlock(0, DcSdBuffer);
    KeReleaseGuardedMutex(&DcSdLock);
    if (i != 0 || DcSdBuffer[510] != 0x55 || DcSdBuffer[511] != 0xAA)
    {
        DPRINT1("DcSd: no partition table\n");
        return STATUS_SUCCESS;
    }

    DcSdSignature = DcSdBuffer[440] | (DcSdBuffer[441] << 8) | (DcSdBuffer[442] << 16) |
                    ((ULONG)DcSdBuffer[443] << 24);

    for (i = 0; i < DCSD_MAX_PARTITIONS; i++)
    {
        Entry = &DcSdBuffer[446 + i * 16];
        if (!Entry[4] || Entry[4] == PARTITION_EXTENDED ||
            Entry[4] == PARTITION_XINT13_EXTENDED || Entry[4] == 0x85)
        {
            continue;
        }

        if (NT_SUCCESS(DcSdCreateDisk(DriverObject, PartitionNames[Partitions],
                                      Partitions + 1, Entry)))
        {
            Partitions++;
        }
    }

    DPRINT1("DcSd: SD card on %s, %s, %lu MB, signature %08lx, %lu partition(s), CRC %s\n",
            (DcSdGetPort() == DC_SD_PORT_SCIF) ? "SCIF" : "SCI",
            DcSdStatus(), DcSdSectorCount / 2048, DcSdSignature, Partitions,
            DcSdCrcEnabled() ? "checked" : "unchecked");
    return STATUS_SUCCESS;
}

/* EOF */
