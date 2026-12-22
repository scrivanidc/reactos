/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Driver of the G1 bus: the G1 ATA disk and the GD-ROM drive
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * A legacy disk and CD-ROM driver linked into the kernel image and started
 * as a built-in driver (IoCreateDriver), like the SD card driver: the boot
 * stub loads no driver images, and a disk that may one day hold the system
 * has to be there before the boot device is looked for. One bus carries
 * both devices (g1bus.c); a guarded mutex serializes them.
 *
 * The disk on the G1 ATA mod, after the SD card if there is one:
 *
 *   \Device\HarddiskN\DR N         the whole disk
 *   \Device\HarddiskN\Partition0   symbolic link to DRN
 *   \Device\HarddiskN\PartitionM   the primary partitions in use (not
 *                                  extended), numbered from 1 in MBR order
 *
 * Its data moves by multiword DMA mode 2 only, straight between the disk
 * and the pages of the request where they are physically contiguous and
 * 32-byte aligned (up to 256 sectors per command), through a one-page
 * buffer otherwise. A disk without DMA is not used. Writes are refused
 * until the registry allows them: Services\DcG1, WriteEnabled = 1 (a
 * disk set up for other Dreamcast software should not be changed by
 * mistake); the disk then reports itself write-protected, and the file
 * systems mount it read-only.
 *
 * The GD-ROM drive (or the optical drive emulator in its place):
 *
 *   \Device\CdRom0                 2048-byte sectors, the data tracks of
 *                                  the disc in the drive; audio sectors
 *                                  read as zeros
 *
 * The table of contents and the sessions come from the drive's own packet
 * commands; reads use CD_READ by programmed I/O.
 *
 * Cache coherency, as for the SD card: every cached mapping of a page
 * shares the cache color of its P1 alias. Before a DMA from the disk the
 * pages of the request are written back and dropped from the cache, and
 * the range the DMA filled is dropped again after it; before a DMA to the
 * disk they are written back. The one-page buffer is only ever touched
 * through its uncached P2 alias.
 */

#include <ntddk.h>
#include <ntdddisk.h>
#include <ntddstor.h>
#include <ntddcdrm.h>
#include <ntstrsafe.h>
#include <drivers/sh4/dcpnp.h>

#include "g1bus.h"

#define NDEBUG
#include <debug.h>

#define DCG1_SECTOR_SIZE        512
#define DCG1_SECTOR_SHIFT       9
#define DCG1_RUN_SECTORS        256     /* Sectors per DMA command at most */
#define DCG1_MAX_PARTITIONS     4
#define DCG1_DMA_TIMEOUT_MS     15000   /* A disk may have to spin up */
#define DCG1_CD_SECTOR_SIZE     2048
#define DCG1_CD_READ_SECTORS    16      /* Sectors per CD_READ at most */
#define DCG1_CD_TIMEOUT_MS      20000
#define DCG1_FAD_OFFSET         150     /* Frame address of sector 0 */

#define DCG1_P1(Physical)       ((PUCHAR)(0x80000000UL | (ULONG_PTR)(Physical)))
#define DCG1_P2(Physical)       ((PUCHAR)(0xA0000000UL | (ULONG_PTR)(Physical)))
#define DCG1_PHYSICAL(Address)  ((ULONG)(ULONG_PTR)(Address) & 0x1FFFFFFFUL)

/* The boot disk as the loader named it (ke/sh4/kiinit.c) */
extern ULONG KiSh4BootDiskKnown;
extern ULONG KiSh4BootDiskSignature;
extern ULONG KiSh4BootDiskCheckSum;

/* Kernel cache maintenance (ke/sh4/cachea.S) */
VOID
NTAPI
KiSh4FlushDcacheRange(
    _In_ PVOID BaseAddress,
    _In_ SIZE_T Length,
    _In_ BOOLEAN WriteBack,
    _In_ BOOLEAN Invalidate);

typedef enum _DCG1_KIND
{
    DcG1KindDisk = 1,
    DcG1KindCdrom
} DCG1_KIND;

/* The first member is never the dcpnp.h signature */
typedef struct _DCG1_EXTENSION
{
    ULONG Kind;
    ULONG PartitionNumber;              /* 0: the whole disk */
    UCHAR PartitionType;
    BOOLEAN BootIndicator;
    ULONGLONG StartingSector;
    ULONGLONG SectorCount;
} DCG1_EXTENSION, *PDCG1_EXTENSION;

typedef struct _DCG1_TRACK
{
    UCHAR Number;
    UCHAR Control;                      /* 4: data track */
    UCHAR Adr;
    ULONG Lba;
} DCG1_TRACK, *PDCG1_TRACK;

static KGUARDED_MUTEX DcG1Lock;
static DC_G1_DISK DcG1Disk;
static BOOLEAN DcG1HaveDisk;
static BOOLEAN DcG1WriteEnabled;
static BOOLEAN DcG1BootDisk;           /* The system boots from this disk */
/* Services\DcG1 DmaPieces (1 unless 0): one command for pages that are not
   contiguous, the DMA engine started again for each run of them */
static BOOLEAN DcG1DmaPieces;
static BOOLEAN DcG1SelfTest;           /* Services\DcG1 SelfTest: the 1 MB speed test */
static ULONG DcG1PieceCommands;
/* Under DcG1Lock: a request of DCG1_RUN_SECTORS spans at most one page more */
static DC_G1_PIECE DcG1Pieces[DCG1_RUN_SECTORS * DCG1_SECTOR_SIZE / PAGE_SIZE + 1];
static BOOLEAN DcG1Dirty;              /* Written since the last flush */
static ULONG DcG1DiskNumber;
static ULONG DcG1Failures;
static UCHAR DcG1BounceStorage[PAGE_SIZE] __attribute__((aligned(32)));
#define DcG1BouncePhysical      DCG1_PHYSICAL(DcG1BounceStorage)
#define DcG1Bounce              DCG1_P2(DcG1BouncePhysical)

/* The disc in the drive */
static BOOLEAN DcG1TocValid;
static UCHAR DcG1FirstTrack, DcG1LastTrack;
static ULONG DcG1TrackCount;
static DCG1_TRACK DcG1Tracks[99];
static ULONG DcG1LeadOut;               /* First sector after the last track */
static UCHAR DcG1SessionCount;
static ULONG DcG1LastSessionTrack;      /* Index in DcG1Tracks */

DRIVER_INITIALIZE DcG1DriverEntry;

void DcG1Delay(unsigned Microseconds)
{
    KeStallExecutionProcessor(Microseconds);
}

static
NTSTATUS
DcG1Complete(
    _In_ PIRP Irp,
    _In_ NTSTATUS Status,
    _In_ ULONG_PTR Information)
{
    Irp->IoStatus.Status = Status;
    Irp->IoStatus.Information = Information;
    IoCompleteRequest(Irp, IO_DISK_INCREMENT);
    return Status;
}

/* ------------------------------------------------------------------------
 * The disk
 */

/* One DMA command, tried again once; the failures are logged (the first
   ones in full) */
static
NTSTATUS
DcG1DiskPiecesRetry(
    _In_ ULONGLONG Sector,
    _In_ ULONG Count,
    _In_reads_(PieceCount) const DC_G1_PIECE *Pieces,
    _In_ ULONG PieceCount,
    _In_ BOOLEAN Write)
{
    ULONG Try, Physical = Pieces[0].Physical;

    for (Try = 0; Try < 2; Try++)
    {
        if (DcG1DiskDmaPieces(&DcG1Disk, Sector, Count, Pieces, PieceCount, Write,
                              DCG1_DMA_TIMEOUT_MS) == 0)
        {
            if (Try)
                DPRINT1("DcG1: sectors %I64u-%I64u went through the second time\n",
                        Sector, Sector + Count - 1);
            return STATUS_SUCCESS;
        }
        if (++DcG1Failures <= 16)
        {
            DPRINT1("DcG1: %s sectors %I64u-%I64u to %08lx (%lu pieces): %s (status %02x, "
                    "error %02x, %lu bytes moved)\n", Write ? "writing" : "reading", Sector,
                    Sector + Count - 1, Physical, PieceCount, DcG1Status(), DcG1LastStatus(),
                    DcG1LastError(), DcG1LastDmaCount());
        }
    }
    return STATUS_IO_DEVICE_ERROR;
}

static
NTSTATUS
DcG1DiskDmaRetry(
    _In_ ULONGLONG Sector,
    _In_ ULONG Count,
    _In_ ULONG Physical,
    _In_ BOOLEAN Write)
{
    DC_G1_PIECE Piece;

    Piece.Physical = Physical;
    Piece.Bytes = Count << DCG1_SECTOR_SHIFT;
    return DcG1DiskPiecesRetry(Sector, Count, &Piece, 1, Write);
}

/* Copy between the one-page buffer and the bytes of an MDL from byte Done
   on, a page at a time: the MDL through P1 when it receives the data, P2
   when it gives it (written back to memory by then) */
static
VOID
DcG1CopyMdl(
    _In_ PMDL Mdl,
    _In_ ULONG Done,
    _In_ ULONG Length,
    _In_ BOOLEAN ToMdl)
{
    PPFN_NUMBER Page = MmGetMdlPfnArray(Mdl);
    ULONG Offset = MmGetMdlByteOffset(Mdl);
    ULONG Copied, Chunk, Position, Physical;

    for (Copied = 0; Copied < Length; Copied += Chunk)
    {
        Position = Offset + Done + Copied;
        Chunk = min(Length - Copied, PAGE_SIZE - (Position & (PAGE_SIZE - 1)));
        Physical = (Page[Position >> PAGE_SHIFT] << PAGE_SHIFT) + (Position & (PAGE_SIZE - 1));
        if (ToMdl)
            RtlCopyMemory(DCG1_P1(Physical), DcG1Bounce + Copied, Chunk);
        else
            RtlCopyMemory(DcG1Bounce + Copied, DCG1_P2(Physical), Chunk);
    }
}

static
NTSTATUS
DcG1DiskTransfer(
    _In_ PMDL Mdl,
    _In_ ULONGLONG Sector,
    _In_ ULONG Length,
    _In_ BOOLEAN Write)
{
    PPFN_NUMBER Page = MmGetMdlPfnArray(Mdl);
    ULONG Offset = MmGetMdlByteOffset(Mdl);
    ULONG Done, Run, Position, Physical, FirstPage, Next, PieceCount, Piece, Room, Here;
    NTSTATUS Status = STATUS_SUCCESS;

    /* Write the data back to memory; before a read, drop the lines too */
    KeFlushIoBuffers(Mdl, !Write, TRUE);

    for (Done = 0; Done < Length; Done += Run, Sector += Run >> DCG1_SECTOR_SHIFT)
    {
        Position = Offset + Done;
        FirstPage = Position >> PAGE_SHIFT;
        Physical = (Page[FirstPage] << PAGE_SHIFT) + (Position & (PAGE_SIZE - 1));

        if (DcG1DmaPieces && !(Position & 31))
        {
            /* One command for up to DCG1_RUN_SECTORS, its data in the
               request's pages wherever they are: a piece for each run of
               contiguous pages (the paging file's pages are scattered) */
            Room = min(Length - Done, DCG1_RUN_SECTORS * DCG1_SECTOR_SIZE);
            PieceCount = 0;
            for (Run = 0; Run < Room; Run += Here)
            {
                Next = Position + Run;
                Here = min(PAGE_SIZE - (Next & (PAGE_SIZE - 1)), Room - Run);
                Physical = (Page[Next >> PAGE_SHIFT] << PAGE_SHIFT) + (Next & (PAGE_SIZE - 1));
                if (PieceCount &&
                    DcG1Pieces[PieceCount - 1].Physical + DcG1Pieces[PieceCount - 1].Bytes == Physical)
                {
                    DcG1Pieces[PieceCount - 1].Bytes += Here;
                }
                else
                {
                    DcG1Pieces[PieceCount].Physical = Physical;
                    DcG1Pieces[PieceCount].Bytes = Here;
                    PieceCount++;
                }
            }

            Status = DcG1DiskPiecesRetry(Sector, Run >> DCG1_SECTOR_SHIFT, DcG1Pieces, PieceCount, Write);
            if (!NT_SUCCESS(Status))
                break;
            if (PieceCount > 1 && DcG1PieceCommands++ == 0)
            {
                DPRINT1("DcG1: first %s in %lu separate pieces of memory went through "
                        "(sectors %I64u-%I64u)\n", Write ? "write" : "read", PieceCount,
                        Sector, Sector + (Run >> DCG1_SECTOR_SHIFT) - 1);
            }
            if (!Write)
            {
                for (Piece = 0; Piece < PieceCount; Piece++)
                {
                    KiSh4FlushDcacheRange(DCG1_P1(DcG1Pieces[Piece].Physical),
                                          DcG1Pieces[Piece].Bytes, FALSE, TRUE);
                }
            }
            continue;
        }

        /* How far the pages stay physically contiguous */
        Run = PAGE_SIZE - (Position & (PAGE_SIZE - 1));
        while (Run < Length - Done && Run < DCG1_RUN_SECTORS * DCG1_SECTOR_SIZE)
        {
            Next = (Position + Run) >> PAGE_SHIFT;
            if (Page[Next] != Page[FirstPage] + (Next - FirstPage))
                break;
            Run += PAGE_SIZE;
        }
        Run = min(Run, min(Length - Done, DCG1_RUN_SECTORS * DCG1_SECTOR_SIZE));
        Run &= ~(DCG1_SECTOR_SIZE - 1);

        if (!(Physical & 31) && Run)
        {
            /* Straight between the disk and the pages */
            Status = DcG1DiskDmaRetry(Sector, Run >> DCG1_SECTOR_SHIFT, Physical, Write);
            if (!NT_SUCCESS(Status))
                break;
            if (!Write)
                KiSh4FlushDcacheRange(DCG1_P1(Physical), Run, FALSE, TRUE);
        }
        else
        {
            /* Unaligned, or a sector across two separate pages */
            Run = min(Length - Done, PAGE_SIZE);
            if (Write)
                DcG1CopyMdl(Mdl, Done, Run, FALSE);
            Status = DcG1DiskDmaRetry(Sector, Run >> DCG1_SECTOR_SHIFT, DcG1BouncePhysical, Write);
            if (!NT_SUCCESS(Status))
                break;
            if (!Write)
                DcG1CopyMdl(Mdl, Done, Run, TRUE);
        }
    }

    /* Data copied in through P1 goes to memory; the data may be code */
    if (!Write)
        KeFlushIoBuffers(Mdl, TRUE, FALSE);
    else if (NT_SUCCESS(Status))
        DcG1Dirty = TRUE;
    return Status;
}

static
VOID
DcG1DiskGeometry(
    _Out_ PDISK_GEOMETRY Geometry)
{
    Geometry->MediaType = FixedMedia;
    Geometry->TracksPerCylinder = 255;
    Geometry->SectorsPerTrack = 63;
    Geometry->BytesPerSector = DCG1_SECTOR_SIZE;
    Geometry->Cylinders.QuadPart = DcG1Disk.Sectors / (255 * 63);
}

static
VOID
DcG1PartitionInformation(
    _In_ PDCG1_EXTENSION Extension,
    _Out_ PPARTITION_INFORMATION_EX Information)
{
    RtlZeroMemory(Information, sizeof(*Information));
    Information->PartitionStyle = PARTITION_STYLE_MBR;
    Information->StartingOffset.QuadPart = Extension->StartingSector << DCG1_SECTOR_SHIFT;
    Information->PartitionLength.QuadPart = Extension->SectorCount << DCG1_SECTOR_SHIFT;
    Information->PartitionNumber = Extension->PartitionNumber;
    Information->Mbr.PartitionType = Extension->PartitionType;
    Information->Mbr.BootIndicator = Extension->BootIndicator;
    Information->Mbr.RecognizedPartition = (Extension->PartitionNumber != 0);
    Information->Mbr.HiddenSectors = (ULONG)Extension->StartingSector;
}

static
NTSTATUS
DcG1DiskReadWrite(
    _In_ PDCG1_EXTENSION Extension,
    _Inout_ PIRP Irp)
{
    PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
    ULONGLONG Offset = Stack->Parameters.Read.ByteOffset.QuadPart;
    ULONG Length = Stack->Parameters.Read.Length;
    BOOLEAN Write = (Stack->MajorFunction == IRP_MJ_WRITE);
    NTSTATUS Status;

    if (Write && !DcG1WriteEnabled)
    {
        static ULONG Refused;

        if (Refused++ < 4)
        {
            DPRINT1("DcG1: write of %lu bytes at %I64u of partition %lu refused (writes off)\n",
                    Length, Offset, Extension->PartitionNumber);
        }
        return DcG1Complete(Irp, STATUS_MEDIA_WRITE_PROTECTED, 0);
    }
    if ((Offset | Length) & (DCG1_SECTOR_SIZE - 1))
        return DcG1Complete(Irp, STATUS_INVALID_PARAMETER, 0);
    if ((Offset >> DCG1_SECTOR_SHIFT) >= Extension->SectorCount)
        return DcG1Complete(Irp, STATUS_END_OF_FILE, 0);
    if (((Offset + Length) >> DCG1_SECTOR_SHIFT) > Extension->SectorCount)
        return DcG1Complete(Irp, STATUS_INVALID_PARAMETER, 0);
    if (!Length)
        return DcG1Complete(Irp, STATUS_SUCCESS, 0);
    if (!Irp->MdlAddress)
        return DcG1Complete(Irp, STATUS_INVALID_PARAMETER, 0);

    KeAcquireGuardedMutex(&DcG1Lock);
    Status = DcG1DiskTransfer(Irp->MdlAddress,
                              Extension->StartingSector + (Offset >> DCG1_SECTOR_SHIFT),
                              Length, Write);
    KeReleaseGuardedMutex(&DcG1Lock);

    return DcG1Complete(Irp, Status, NT_SUCCESS(Status) ? Length : 0);
}

static
NTSTATUS
DcG1DiskControl(
    _In_ PDCG1_EXTENSION Extension,
    _Inout_ PIRP Irp)
{
    PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
    ULONG OutputLength = Stack->Parameters.DeviceIoControl.OutputBufferLength;
    PVOID Buffer = Irp->AssociatedIrp.SystemBuffer;

    switch (Stack->Parameters.DeviceIoControl.IoControlCode)
    {
        case IOCTL_DISK_GET_DRIVE_GEOMETRY:
            if (OutputLength < sizeof(DISK_GEOMETRY))
                return DcG1Complete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
            DcG1DiskGeometry(Buffer);
            return DcG1Complete(Irp, STATUS_SUCCESS, sizeof(DISK_GEOMETRY));

        case IOCTL_DISK_GET_DRIVE_GEOMETRY_EX:
        {
            PDISK_GEOMETRY_EX GeometryEx = Buffer;

            if (OutputLength < FIELD_OFFSET(DISK_GEOMETRY_EX, Data))
                return DcG1Complete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
            DcG1DiskGeometry(&GeometryEx->Geometry);
            GeometryEx->DiskSize.QuadPart = DcG1Disk.Sectors << DCG1_SECTOR_SHIFT;
            return DcG1Complete(Irp, STATUS_SUCCESS, FIELD_OFFSET(DISK_GEOMETRY_EX, Data));
        }

        case IOCTL_DISK_GET_PARTITION_INFO:
        {
            PPARTITION_INFORMATION Information = Buffer;
            PARTITION_INFORMATION_EX InformationEx;

            if (OutputLength < sizeof(PARTITION_INFORMATION))
                return DcG1Complete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
            DcG1PartitionInformation(Extension, &InformationEx);
            Information->StartingOffset = InformationEx.StartingOffset;
            Information->PartitionLength = InformationEx.PartitionLength;
            Information->HiddenSectors = InformationEx.Mbr.HiddenSectors;
            Information->PartitionNumber = InformationEx.PartitionNumber;
            Information->PartitionType = InformationEx.Mbr.PartitionType;
            Information->BootIndicator = InformationEx.Mbr.BootIndicator;
            Information->RecognizedPartition = InformationEx.Mbr.RecognizedPartition;
            Information->RewritePartition = FALSE;
            return DcG1Complete(Irp, STATUS_SUCCESS, sizeof(PARTITION_INFORMATION));
        }

        case IOCTL_DISK_GET_PARTITION_INFO_EX:
            if (OutputLength < sizeof(PARTITION_INFORMATION_EX))
                return DcG1Complete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
            DcG1PartitionInformation(Extension, Buffer);
            return DcG1Complete(Irp, STATUS_SUCCESS, sizeof(PARTITION_INFORMATION_EX));

        case IOCTL_DISK_GET_LENGTH_INFO:
            if (OutputLength < sizeof(GET_LENGTH_INFORMATION))
                return DcG1Complete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
            ((PGET_LENGTH_INFORMATION)Buffer)->Length.QuadPart =
                Extension->SectorCount << DCG1_SECTOR_SHIFT;
            return DcG1Complete(Irp, STATUS_SUCCESS, sizeof(GET_LENGTH_INFORMATION));

        case IOCTL_STORAGE_GET_DEVICE_NUMBER:
        {
            PSTORAGE_DEVICE_NUMBER Number = Buffer;

            if (OutputLength < sizeof(STORAGE_DEVICE_NUMBER))
                return DcG1Complete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
            Number->DeviceType = FILE_DEVICE_DISK;
            Number->DeviceNumber = DcG1DiskNumber;
            Number->PartitionNumber = Extension->PartitionNumber;
            return DcG1Complete(Irp, STATUS_SUCCESS, sizeof(STORAGE_DEVICE_NUMBER));
        }

        case IOCTL_DISK_CHECK_VERIFY:
        case IOCTL_STORAGE_CHECK_VERIFY:
        case IOCTL_STORAGE_CHECK_VERIFY2:
            return DcG1Complete(Irp, STATUS_SUCCESS, 0);

        case IOCTL_DISK_IS_WRITABLE:
            return DcG1Complete(Irp, DcG1WriteEnabled ? STATUS_SUCCESS : STATUS_MEDIA_WRITE_PROTECTED, 0);

        default:
            return DcG1Complete(Irp, STATUS_INVALID_DEVICE_REQUEST, 0);
    }
}

static
NTSTATUS
DcG1DiskFlushNow(VOID)
{
    NTSTATUS Status = STATUS_SUCCESS;

    KeAcquireGuardedMutex(&DcG1Lock);
    if (DcG1Dirty)
    {
        if (DcG1DiskFlush(&DcG1Disk) == 0)
        {
            DcG1Dirty = FALSE;
        }
        else
        {
            DPRINT1("DcG1: flushing the disk cache: %s\n", DcG1Status());
            Status = STATUS_IO_DEVICE_ERROR;
        }
    }
    KeReleaseGuardedMutex(&DcG1Lock);
    return Status;
}

/*
 * The disk's write cache is flushed at the latest 2 s after a write (the
 * paging file writes often, so not after each one): a console switched off
 * at the desktop, without Shut Down, keeps what the file systems wrote. A
 * timer looks every 2 s; the flush itself runs in a system worker thread
 * (it waits on the disk, and takes the bus lock).
 */
#define DCG1_FLUSH_PERIOD_MS    2000

static KTIMER DcG1FlushTimer;
static KDPC DcG1FlushDpc;
static WORK_QUEUE_ITEM DcG1FlushItem;
static LONG DcG1FlushQueued;

static
VOID
NTAPI
DcG1FlushWorker(
    _In_ PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);

    DcG1DiskFlushNow();
    InterlockedExchange(&DcG1FlushQueued, 0);
}

static
VOID
NTAPI
DcG1FlushTimerDpc(
    _In_ PKDPC Dpc,
    _In_opt_ PVOID Context,
    _In_opt_ PVOID Argument1,
    _In_opt_ PVOID Argument2)
{
    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(Argument1);
    UNREFERENCED_PARAMETER(Argument2);

    if (DcG1Dirty && InterlockedCompareExchange(&DcG1FlushQueued, 1, 0) == 0)
        ExQueueWorkItem(&DcG1FlushItem, DelayedWorkQueue);
}

static
VOID
DcG1StartFlushTimer(VOID)
{
    LARGE_INTEGER Due;

    ExInitializeWorkItem(&DcG1FlushItem, DcG1FlushWorker, NULL);
    KeInitializeDpc(&DcG1FlushDpc, DcG1FlushTimerDpc, NULL);
    KeInitializeTimerEx(&DcG1FlushTimer, NotificationTimer);
    Due.QuadPart = -(LONGLONG)DCG1_FLUSH_PERIOD_MS * 10000;
    KeSetTimerEx(&DcG1FlushTimer, Due, DCG1_FLUSH_PERIOD_MS, &DcG1FlushDpc);
}

/* ------------------------------------------------------------------------
 * The GD-ROM drive
 */

typedef struct _DCG1_FLAT_SINK
{
    PUCHAR Buffer;
    ULONG Size;
} DCG1_FLAT_SINK, *PDCG1_FLAT_SINK;

static
uint8_t *
DcG1FlatSink(
    _In_ void *Context,
    _In_ unsigned Offset,
    _Out_ unsigned *Room)
{
    PDCG1_FLAT_SINK Sink = Context;

    *Room = Sink->Size - Offset;
    return Sink->Buffer + Offset;
}

/* A packet command whose data fits in a small buffer */
static
int
DcG1GdQuery(
    _In_ const UCHAR Packet[12],
    _Out_writes_bytes_(Size) PUCHAR Buffer,
    _In_ ULONG Size,
    _Out_ PULONG Received)
{
    DCG1_FLAT_SINK Sink = { Buffer, Size };
    unsigned Got = 0;
    int Result;

    RtlZeroMemory(Buffer, Size);
    Result = DcG1GdPacket(Packet, DcG1FlatSink, &Sink, Size, &Got, 5000);
    *Received = Got;
    return Result;
}

/* REQ_ERROR: sense key and additional sense code of the last error */
static
VOID
DcG1GdSense(
    _Out_ PUCHAR Key,
    _Out_ PUCHAR Code)
{
    static const UCHAR Packet[12] = { 0x13, 0, 0, 0, 10 };
    UCHAR Data[10];
    ULONG Got;

    *Key = *Code = 0xFF;
    if (DcG1GdQuery(Packet, Data, sizeof(Data), &Got) == 0 && Got >= 9)
    {
        *Key = Data[2] & 0x0F;
        *Code = Data[8];
    }
}

/* REQ_STAT: the drive state (low nibble of byte 0: 6 tray open, 7 no
   disc) and the disc format (high nibble of byte 1) */
static
BOOLEAN
DcG1GdDiscPresent(
    _Out_opt_ PUCHAR State,
    _Out_opt_ PUCHAR Format)
{
    static const UCHAR Packet[12] = { 0x10, 0, 0, 0, 10 };
    UCHAR Data[10];
    ULONG Got;

    if (DcG1GdQuery(Packet, Data, sizeof(Data), &Got) != 0 || Got < 2)
    {
        if (State)
            *State = 0xFF;
        return FALSE;
    }
    if (State)
        *State = Data[0] & 0x0F;
    if (Format)
        *Format = Data[1] >> 4;
    return ((Data[0] & 0x0F) != 6 && (Data[0] & 0x0F) != 7);
}

/*
 * GET_TOC of the single-density area: 102 little-endian words, one per
 * track (99), then the first track, the last track and the lead-out. A
 * track word holds control and ADR in its low byte and the frame address
 * in its other three bytes, most significant first; the first and last
 * track words hold the track number in their second byte.
 */
static
NTSTATUS
DcG1GdReadToc(VOID)
{
    static const UCHAR TocPacket[12] = { 0x14, 0, 0, 0x01, 0x98 };
    UCHAR Toc[408], Session[6];
    UCHAR SessionPacket[12] = { 0x15, 0, 0, 0, 6 };
    ULONG Got, i, Fad;
    const UCHAR *Word;
    UCHAR First, Last;

    DcG1TocValid = FALSE;
    DcG1TrackCount = 0;

    if (DcG1GdQuery(TocPacket, Toc, sizeof(Toc), &Got) != 0 || Got < sizeof(Toc))
    {
        UCHAR Key, Code;

        DcG1GdSense(&Key, &Code);
        DPRINT1("DcG1: GD-ROM table of contents: %s (sense key %x, code %02x)\n",
                DcG1Status(), Key, Code);
        return STATUS_NO_MEDIA_IN_DEVICE;
    }

    First = Toc[99 * 4 + 1];
    Last = Toc[100 * 4 + 1];
    if (!First || First > Last || Last > 99)
    {
        DPRINT1("DcG1: GD-ROM table of contents without tracks (%u-%u)\n", First, Last);
        return STATUS_DISK_CORRUPT_ERROR;
    }

    for (i = First; i <= Last; i++)
    {
        Word = &Toc[(i - 1) * 4];
        Fad = (Word[1] << 16) | (Word[2] << 8) | Word[3];
        DcG1Tracks[DcG1TrackCount].Number = (UCHAR)i;
        DcG1Tracks[DcG1TrackCount].Control = Word[0] >> 4;
        DcG1Tracks[DcG1TrackCount].Adr = Word[0] & 0x0F;
        DcG1Tracks[DcG1TrackCount].Lba = (Fad >= DCG1_FAD_OFFSET) ? Fad - DCG1_FAD_OFFSET : 0;
        DcG1TrackCount++;
    }
    Word = &Toc[101 * 4];
    Fad = (Word[1] << 16) | (Word[2] << 8) | Word[3];
    DcG1LeadOut = (Fad >= DCG1_FAD_OFFSET) ? Fad - DCG1_FAD_OFFSET : 0;
    DcG1FirstTrack = First;
    DcG1LastTrack = Last;

    /* REQ_SES: session 0 gives the number of sessions, session N its
       first track (byte 2 of the reply) */
    DcG1SessionCount = 1;
    DcG1LastSessionTrack = 0;
    if (DcG1GdQuery(SessionPacket, Session, sizeof(Session), &Got) == 0 && Got >= 3 &&
        Session[2] > 1 && Session[2] < 100)
    {
        SessionPacket[2] = Session[2];
        if (DcG1GdQuery(SessionPacket, Session, sizeof(Session), &Got) == 0 && Got >= 3 &&
            Session[2] >= First && Session[2] <= Last)
        {
            DcG1SessionCount = SessionPacket[2];
            DcG1LastSessionTrack = Session[2] - First;
        }
    }
    else if (DcG1TrackCount > 1 && !(DcG1Tracks[0].Control & 4) &&
             (DcG1Tracks[DcG1TrackCount - 1].Control & 4))
    {
        /* No session information: audio then data, as discs for the
           Dreamcast's CD boot are made (two sessions) */
        DcG1SessionCount = 2;
        DcG1LastSessionTrack = DcG1TrackCount - 1;
    }

    DcG1TocValid = TRUE;
    return STATUS_SUCCESS;
}

static
NTSTATUS
DcG1GdEnsureToc(VOID)
{
    if (!DcG1GdDiscPresent(NULL, NULL))
    {
        DcG1TocValid = FALSE;
        return STATUS_NO_MEDIA_IN_DEVICE;
    }
    return DcG1TocValid ? STATUS_SUCCESS : DcG1GdReadToc();
}

/* The track holding a sector, NULL past the lead-out */
static
PDCG1_TRACK
DcG1GdTrackOf(
    _In_ ULONG Lba,
    _Out_ PULONG End)
{
    ULONG i;

    for (i = DcG1TrackCount; i-- > 0;)
    {
        if (Lba >= DcG1Tracks[i].Lba)
        {
            *End = (i + 1 < DcG1TrackCount) ? DcG1Tracks[i + 1].Lba : DcG1LeadOut;
            return (Lba < *End) ? &DcG1Tracks[i] : NULL;
        }
    }
    return NULL;
}

typedef struct _DCG1_MDL_SINK
{
    PPFN_NUMBER Page;
    ULONG Offset;                       /* Byte offset of the MDL in its first page */
    ULONG Done;                         /* Bytes of the MDL already filled */
} DCG1_MDL_SINK, *PDCG1_MDL_SINK;

/* The data of a packet command goes to the pages of the MDL through P1 */
static
uint8_t *
DcG1MdlSink(
    _In_ void *Context,
    _In_ unsigned Offset,
    _Out_ unsigned *Room)
{
    PDCG1_MDL_SINK Sink = Context;
    ULONG Position = Sink->Offset + Sink->Done + Offset;

    *Room = PAGE_SIZE - (Position & (PAGE_SIZE - 1));
    return DCG1_P1((Sink->Page[Position >> PAGE_SHIFT] << PAGE_SHIFT) +
                   (Position & (PAGE_SIZE - 1)));
}

static
NTSTATUS
DcG1GdRead(
    _In_ PMDL Mdl,
    _In_ ULONG Lba,
    _In_ ULONG Length)
{
    DCG1_MDL_SINK Sink;
    UCHAR Packet[12];
    PDCG1_TRACK Track;
    ULONG Count, End, Fad, Bytes, Try, Room;
    unsigned Got, Piece;
    PUCHAR Target;
    UCHAR Key, Code;
    const char *Reason;

    Sink.Page = MmGetMdlPfnArray(Mdl);
    Sink.Offset = MmGetMdlByteOffset(Mdl);

    for (Sink.Done = 0; Sink.Done < Length; Sink.Done += Bytes, Lba += Count)
    {
        Track = DcG1GdTrackOf(Lba, &End);
        if (!Track)
            return STATUS_END_OF_FILE;
        Count = min((Length - Sink.Done) / DCG1_CD_SECTOR_SIZE, End - Lba);
        Bytes = Count * DCG1_CD_SECTOR_SIZE;

        if (!(Track->Control & 4))
        {
            /* An audio track has no 2048-byte sectors: zeros (a file
               system looking for its structures there finds nothing) */
            for (Room = 0; Room < Bytes; Room += Piece)
            {
                Target = DcG1MdlSink(&Sink, Room, &Piece);
                Piece = min(Piece, Bytes - Room);
                RtlZeroMemory(Target, Piece);
            }
            continue;
        }

        Count = min(Count, DCG1_CD_READ_SECTORS);
        Bytes = Count * DCG1_CD_SECTOR_SIZE;
        Fad = Lba + DCG1_FAD_OFFSET;

        /* CD_READ: data only, any sector type, by frame address */
        RtlZeroMemory(Packet, sizeof(Packet));
        Packet[0] = 0x30;
        Packet[1] = 0x20;
        Packet[2] = (UCHAR)(Fad >> 16);
        Packet[3] = (UCHAR)(Fad >> 8);
        Packet[4] = (UCHAR)Fad;
        Packet[8] = (UCHAR)(Count >> 16);
        Packet[9] = (UCHAR)(Count >> 8);
        Packet[10] = (UCHAR)Count;

        for (Try = 0; Try < 2; Try++)
        {
            if (DcG1GdPacket(Packet, DcG1MdlSink, &Sink, Bytes, &Got, DCG1_CD_TIMEOUT_MS) == 0 &&
                Got == Bytes)
            {
                break;
            }
            /* The reason first: the sense command sets its own */
            Reason = (Got == Bytes) ? DcG1Status() : (Got ? "the drive ended the data early" : DcG1Status());
            DcG1GdSense(&Key, &Code);
            if (++DcG1Failures <= 16)
            {
                DPRINT1("DcG1: GD-ROM sectors %lu-%lu: %s, %u of %lu bytes (sense key %x, code %02x)\n",
                        Lba, Lba + Count - 1, Reason, Got, Bytes, Key, Code);
            }
        }
        if (Try == 2)
            return STATUS_IO_DEVICE_ERROR;
    }

    /* Stored through P1: to memory for uncached mappings; may be code */
    KeFlushIoBuffers(Mdl, TRUE, FALSE);
    return STATUS_SUCCESS;
}

static
NTSTATUS
DcG1CdReadIrp(
    _Inout_ PIRP Irp)
{
    PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
    ULONGLONG Offset = Stack->Parameters.Read.ByteOffset.QuadPart;
    ULONG Length = Stack->Parameters.Read.Length;
    NTSTATUS Status;

    if (Stack->MajorFunction == IRP_MJ_WRITE)
        return DcG1Complete(Irp, STATUS_MEDIA_WRITE_PROTECTED, 0);
    if ((Offset | Length) & (DCG1_CD_SECTOR_SIZE - 1))
        return DcG1Complete(Irp, STATUS_INVALID_PARAMETER, 0);
    if (!Length)
        return DcG1Complete(Irp, STATUS_SUCCESS, 0);
    if (!Irp->MdlAddress)
        return DcG1Complete(Irp, STATUS_INVALID_PARAMETER, 0);

    KeAcquireGuardedMutex(&DcG1Lock);
    Status = DcG1GdEnsureToc();
    if (NT_SUCCESS(Status))
    {
        if (Offset / DCG1_CD_SECTOR_SIZE + Length / DCG1_CD_SECTOR_SIZE > DcG1LeadOut)
            Status = STATUS_INVALID_PARAMETER;
        else
            Status = DcG1GdRead(Irp->MdlAddress, (ULONG)(Offset / DCG1_CD_SECTOR_SIZE), Length);
    }
    KeReleaseGuardedMutex(&DcG1Lock);

    return DcG1Complete(Irp, Status, NT_SUCCESS(Status) ? Length : 0);
}

/* A track entry: address as LBA (big-endian) or as minute, second, frame */
static
VOID
DcG1TrackData(
    _Out_ PTRACK_DATA Data,
    _In_ UCHAR Number,
    _In_ UCHAR Control,
    _In_ UCHAR Adr,
    _In_ ULONG Lba,
    _In_ BOOLEAN Msf)
{
    ULONG Fad = Lba + DCG1_FAD_OFFSET;

    RtlZeroMemory(Data, sizeof(*Data));
    Data->Control = Control;
    Data->Adr = Adr;
    Data->TrackNumber = Number;
    if (Msf)
    {
        Data->Address[1] = (UCHAR)(Fad / (60 * 75));
        Data->Address[2] = (UCHAR)((Fad / 75) % 60);
        Data->Address[3] = (UCHAR)(Fad % 75);
    }
    else
    {
        Data->Address[0] = (UCHAR)(Lba >> 24);
        Data->Address[1] = (UCHAR)(Lba >> 16);
        Data->Address[2] = (UCHAR)(Lba >> 8);
        Data->Address[3] = (UCHAR)Lba;
    }
}

/* The whole table of contents, the lead-out last; bytes filled */
static
ULONG
DcG1BuildToc(
    _Out_ PCDROM_TOC Toc,
    _In_ ULONG Size,
    _In_ BOOLEAN Msf)
{
    CDROM_TOC Full;
    ULONG i, Length;

    RtlZeroMemory(&Full, sizeof(Full));
    Full.FirstTrack = DcG1FirstTrack;
    Full.LastTrack = DcG1LastTrack;
    for (i = 0; i < DcG1TrackCount; i++)
    {
        DcG1TrackData(&Full.TrackData[i], DcG1Tracks[i].Number, DcG1Tracks[i].Control,
                      DcG1Tracks[i].Adr, DcG1Tracks[i].Lba, Msf);
    }
    DcG1TrackData(&Full.TrackData[i], 0xAA, DcG1Tracks[i - 1].Control, 1, DcG1LeadOut, Msf);

    Length = FIELD_OFFSET(CDROM_TOC, TrackData[i + 1]);
    Full.Length[0] = (UCHAR)((Length - 2) >> 8);
    Full.Length[1] = (UCHAR)(Length - 2);

    Length = min(Length, Size);
    RtlCopyMemory(Toc, &Full, Length);
    return Length;
}

/* The first track of the last session */
static
ULONG
DcG1BuildSession(
    _Out_ PCDROM_TOC_SESSION_DATA Session,
    _In_ ULONG Size,
    _In_ BOOLEAN Msf)
{
    CDROM_TOC_SESSION_DATA Data;
    PDCG1_TRACK Track = &DcG1Tracks[DcG1LastSessionTrack];
    ULONG Length = sizeof(Data);

    RtlZeroMemory(&Data, sizeof(Data));
    Data.Length[0] = (UCHAR)((Length - 2) >> 8);
    Data.Length[1] = (UCHAR)(Length - 2);
    Data.FirstCompleteSession = 1;
    Data.LastCompleteSession = DcG1SessionCount;
    DcG1TrackData(&Data.TrackData[0], Track->Number, Track->Control, Track->Adr, Track->Lba, Msf);

    Length = min(Length, Size);
    RtlCopyMemory(Session, &Data, Length);
    return Length;
}

static
VOID
DcG1CdGeometry(
    _Out_ PDISK_GEOMETRY Geometry)
{
    Geometry->MediaType = RemovableMedia;
    Geometry->TracksPerCylinder = 64;
    Geometry->SectorsPerTrack = 32;
    Geometry->BytesPerSector = DCG1_CD_SECTOR_SIZE;
    Geometry->Cylinders.QuadPart = (DcG1LeadOut + 64 * 32 - 1) / (64 * 32);
}

static
NTSTATUS
DcG1CdControl(
    _Inout_ PIRP Irp)
{
    PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
    ULONG OutputLength = Stack->Parameters.DeviceIoControl.OutputBufferLength;
    ULONG InputLength = Stack->Parameters.DeviceIoControl.InputBufferLength;
    ULONG Code = Stack->Parameters.DeviceIoControl.IoControlCode;
    PVOID Buffer = Irp->AssociatedIrp.SystemBuffer;
    ULONG_PTR Information = 0;
    NTSTATUS Status;

    switch (Code)
    {
        case IOCTL_STORAGE_GET_DEVICE_NUMBER:
        {
            PSTORAGE_DEVICE_NUMBER Number = Buffer;

            if (OutputLength < sizeof(STORAGE_DEVICE_NUMBER))
                return DcG1Complete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
            Number->DeviceType = FILE_DEVICE_CD_ROM;
            Number->DeviceNumber = 0;
            Number->PartitionNumber = (ULONG)-1;
            return DcG1Complete(Irp, STATUS_SUCCESS, sizeof(STORAGE_DEVICE_NUMBER));
        }

        case IOCTL_DISK_IS_WRITABLE:
            return DcG1Complete(Irp, STATUS_MEDIA_WRITE_PROTECTED, 0);

        case IOCTL_STORAGE_MEDIA_REMOVAL:
        case IOCTL_CDROM_MEDIA_REMOVAL:
            return DcG1Complete(Irp, STATUS_SUCCESS, 0);

        case IOCTL_CDROM_CHECK_VERIFY:
        case IOCTL_DISK_CHECK_VERIFY:
        case IOCTL_STORAGE_CHECK_VERIFY:
        case IOCTL_STORAGE_CHECK_VERIFY2:
        case IOCTL_CDROM_GET_DRIVE_GEOMETRY:
        case IOCTL_DISK_GET_DRIVE_GEOMETRY:
        case IOCTL_CDROM_GET_DRIVE_GEOMETRY_EX:
        case IOCTL_DISK_GET_DRIVE_GEOMETRY_EX:
        case IOCTL_DISK_GET_LENGTH_INFO:
        case IOCTL_CDROM_READ_TOC:
        case IOCTL_CDROM_READ_TOC_EX:
        case IOCTL_CDROM_GET_LAST_SESSION:
            break;

        default:
            return DcG1Complete(Irp, STATUS_INVALID_DEVICE_REQUEST, 0);
    }

    /* Everything below needs the disc */
    KeAcquireGuardedMutex(&DcG1Lock);
    Status = DcG1GdEnsureToc();
    if (!NT_SUCCESS(Status))
        goto Done;

    switch (Code)
    {
        case IOCTL_CDROM_CHECK_VERIFY:
        case IOCTL_DISK_CHECK_VERIFY:
        case IOCTL_STORAGE_CHECK_VERIFY:
        case IOCTL_STORAGE_CHECK_VERIFY2:
            /* The media change count, if asked for: the disc stays */
            if (OutputLength >= sizeof(ULONG))
            {
                *(PULONG)Buffer = 0;
                Information = sizeof(ULONG);
            }
            break;

        case IOCTL_CDROM_GET_DRIVE_GEOMETRY:
        case IOCTL_DISK_GET_DRIVE_GEOMETRY:
            if (OutputLength < sizeof(DISK_GEOMETRY))
            {
                Status = STATUS_BUFFER_TOO_SMALL;
                break;
            }
            DcG1CdGeometry(Buffer);
            Information = sizeof(DISK_GEOMETRY);
            break;

        case IOCTL_CDROM_GET_DRIVE_GEOMETRY_EX:
        case IOCTL_DISK_GET_DRIVE_GEOMETRY_EX:
        {
            PDISK_GEOMETRY_EX GeometryEx = Buffer;

            if (OutputLength < FIELD_OFFSET(DISK_GEOMETRY_EX, Data))
            {
                Status = STATUS_BUFFER_TOO_SMALL;
                break;
            }
            DcG1CdGeometry(&GeometryEx->Geometry);
            GeometryEx->DiskSize.QuadPart = (ULONGLONG)DcG1LeadOut * DCG1_CD_SECTOR_SIZE;
            Information = FIELD_OFFSET(DISK_GEOMETRY_EX, Data);
            break;
        }

        case IOCTL_DISK_GET_LENGTH_INFO:
            if (OutputLength < sizeof(GET_LENGTH_INFORMATION))
            {
                Status = STATUS_BUFFER_TOO_SMALL;
                break;
            }
            ((PGET_LENGTH_INFORMATION)Buffer)->Length.QuadPart =
                (ULONGLONG)DcG1LeadOut * DCG1_CD_SECTOR_SIZE;
            Information = sizeof(GET_LENGTH_INFORMATION);
            break;

        case IOCTL_CDROM_READ_TOC:
            if (OutputLength < FIELD_OFFSET(CDROM_TOC, TrackData[0]))
            {
                Status = STATUS_BUFFER_TOO_SMALL;
                break;
            }
            Information = DcG1BuildToc(Buffer, OutputLength, TRUE);
            break;

        case IOCTL_CDROM_GET_LAST_SESSION:
            if (OutputLength < FIELD_OFFSET(CDROM_TOC_SESSION_DATA, TrackData[0]))
            {
                Status = STATUS_BUFFER_TOO_SMALL;
                break;
            }
            Information = DcG1BuildSession(Buffer, OutputLength, FALSE);
            break;

        case IOCTL_CDROM_READ_TOC_EX:
        {
            CDROM_READ_TOC_EX Request;

            if (InputLength < sizeof(Request))
            {
                Status = STATUS_INVALID_PARAMETER;
                break;
            }
            RtlCopyMemory(&Request, Buffer, sizeof(Request));
            if (OutputLength < FIELD_OFFSET(CDROM_TOC, TrackData[0]))
            {
                Status = STATUS_BUFFER_TOO_SMALL;
                break;
            }
            if (Request.Format == CDROM_READ_TOC_EX_FORMAT_TOC)
                Information = DcG1BuildToc(Buffer, OutputLength, Request.Msf);
            else if (Request.Format == CDROM_READ_TOC_EX_FORMAT_SESSION)
                Information = DcG1BuildSession(Buffer, OutputLength, Request.Msf);
            else
                Status = STATUS_INVALID_DEVICE_REQUEST;
            break;
        }
    }

Done:
    KeReleaseGuardedMutex(&DcG1Lock);
    return DcG1Complete(Irp, Status, NT_SUCCESS(Status) ? Information : 0);
}

/* ------------------------------------------------------------------------
 * Dispatch
 */

static
NTSTATUS
NTAPI
DcG1CreateClose(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    UNREFERENCED_PARAMETER(DeviceObject);
    return DcG1Complete(Irp, STATUS_SUCCESS, 0);
}

static
NTSTATUS
NTAPI
DcG1ReadWrite(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    PDCG1_EXTENSION Extension = DeviceObject->DeviceExtension;

    if (Extension->Kind == DcG1KindCdrom)
        return DcG1CdReadIrp(Irp);
    return DcG1DiskReadWrite(Extension, Irp);
}

static
NTSTATUS
NTAPI
DcG1DeviceControl(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    PDCG1_EXTENSION Extension = DeviceObject->DeviceExtension;

    if (Extension->Kind == DcG1KindCdrom)
        return DcG1CdControl(Irp);
    return DcG1DiskControl(Extension, Irp);
}

/* Flushes and the shut down: the disk stores its write cache */
static
NTSTATUS
NTAPI
DcG1Flush(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    PDCG1_EXTENSION Extension = DeviceObject->DeviceExtension;

    if (Extension->Kind == DcG1KindCdrom || !DcG1HaveDisk)
        return DcG1Complete(Irp, STATUS_SUCCESS, 0);
    return DcG1Complete(Irp, DcG1DiskFlushNow(), 0);
}

/* ------------------------------------------------------------------------
 * Start
 */

static
NTSTATUS
DcG1CreateDevice(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PCWSTR Name,
    _In_ DCG1_KIND Kind,
    _In_ ULONG PartitionNumber,
    _In_opt_ const UCHAR *Entry,
    _Out_opt_ PDEVICE_OBJECT *Created)
{
    UNICODE_STRING DeviceName;
    PDEVICE_OBJECT DeviceObject;
    PDCG1_EXTENSION Extension;
    NTSTATUS Status;

    RtlInitUnicodeString(&DeviceName, Name);
    Status = IoCreateDevice(DriverObject,
                            sizeof(DCG1_EXTENSION),
                            &DeviceName,
                            (Kind == DcG1KindCdrom) ? FILE_DEVICE_CD_ROM : FILE_DEVICE_DISK,
                            (Kind == DcG1KindCdrom) ? (FILE_REMOVABLE_MEDIA | FILE_READ_ONLY_DEVICE) : 0,
                            FALSE,
                            &DeviceObject);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DcG1: cannot create %wZ (0x%lx)\n", &DeviceName, Status);
        return Status;
    }

    Extension = DeviceObject->DeviceExtension;
    RtlZeroMemory(Extension, sizeof(*Extension));
    Extension->Kind = Kind;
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
        Extension->SectorCount = DcG1Disk.Sectors;
    }

    DeviceObject->Flags |= DO_DIRECT_IO;
    DeviceObject->AlignmentRequirement = FILE_WORD_ALIGNMENT;
    DeviceObject->SectorSize = (Kind == DcG1KindCdrom) ? DCG1_CD_SECTOR_SIZE : DCG1_SECTOR_SIZE;
    DeviceObject->Flags &= ~DO_DEVICE_INITIALIZING;
    if (Created)
        *Created = DeviceObject;
    return STATUS_SUCCESS;
}

/* Services\DcG1: WriteEnabled, DmaPieces, SelfTest */
static
VOID
DcG1ReadSettings(VOID)
{
    RTL_QUERY_REGISTRY_TABLE Table[4];
    ULONG WriteEnabled = 0, Off = 0, DmaPieces = 1, On = 1, SelfTest = 0;

    RtlZeroMemory(Table, sizeof(Table));
    Table[0].Flags = RTL_QUERY_REGISTRY_DIRECT;
    Table[0].Name = L"WriteEnabled";
    Table[0].EntryContext = &WriteEnabled;
    Table[0].DefaultType = REG_DWORD;
    Table[0].DefaultData = &Off;
    Table[0].DefaultLength = sizeof(ULONG);
    Table[1].Flags = RTL_QUERY_REGISTRY_DIRECT;
    Table[1].Name = L"DmaPieces";
    Table[1].EntryContext = &DmaPieces;
    Table[1].DefaultType = REG_DWORD;
    Table[1].DefaultData = &On;
    Table[1].DefaultLength = sizeof(ULONG);
    Table[2].Flags = RTL_QUERY_REGISTRY_DIRECT;
    Table[2].Name = L"SelfTest";
    Table[2].EntryContext = &SelfTest;
    Table[2].DefaultType = REG_DWORD;
    Table[2].DefaultData = &Off;
    Table[2].DefaultLength = sizeof(ULONG);
    RtlQueryRegistryValues(RTL_REGISTRY_SERVICES, L"DcG1", Table, NULL, NULL);
    DcG1WriteEnabled = (WriteEnabled != 0);
    DcG1DmaPieces = (DmaPieces != 0);
    DcG1SelfTest = (SelfTest != 0);
}

/* A link for dcwin32, which writes the device nodes of what is there */
static
VOID
DcG1Link(
    _In_ PCWSTR Link,
    _In_ PCWSTR Target)
{
    UNICODE_STRING LinkName, TargetName;

    RtlInitUnicodeString(&LinkName, Link);
    RtlInitUnicodeString(&TargetName, Target);
    IoCreateSymbolicLink(&LinkName, &TargetName);
}

/* The loader boots from this disk: the signature and the checksum of its
   first sector match the boot disk's (as IopCreateArcNames matches them) */
static
BOOLEAN
DcG1IsBootDisk(
    _In_reads_bytes_(512) const UCHAR *Mbr)
{
    ULONG CheckSum = 0, Signature, i;

    if (!KiSh4BootDiskKnown)
        return FALSE;
    for (i = 0; i < 512; i += 4)
        CheckSum += Mbr[i] | (Mbr[i + 1] << 8) | (Mbr[i + 2] << 16) | ((ULONG)Mbr[i + 3] << 24);
    Signature = Mbr[440] | (Mbr[441] << 8) | (Mbr[442] << 16) | ((ULONG)Mbr[443] << 24);
    return (Signature == KiSh4BootDiskSignature && CheckSum + KiSh4BootDiskCheckSum == 0);
}

/* Sum of a page, to compare what two reads of the same sectors gave */
static
ULONG
DcG1PageSum(
    _In_ PVOID Page)
{
    const ULONG *Words = Page;
    ULONG Sum = 0, i;

    for (i = 0; i < PAGE_SIZE / sizeof(ULONG); i++)
        Sum = (Sum << 1 | Sum >> 31) ^ Words[i];
    return Sum;
}

/* The reads in pieces against the plain ones: the last 64 KB of the speed
   test again, its 16 pages taken in the opposite order (16 pieces in one
   command), also timed over the same 1 MB. Data that differs turns the
   pieces off before anything is written that way. */
static
VOID
DcG1DiskPiecesCheck(
    _In_ PVOID Buffer,
    _In_ ULONG Physical)
{
    DC_G1_PIECE Pieces[16];
    ULONG Sums[16], Sector, Microseconds, i;
    LARGE_INTEGER Start, End, Frequency;
    PUCHAR Pages = DCG1_P1(Physical);

    /* The buffer holds sectors 1920-2047, read in one piece */
    for (i = 0; i < 16; i++)
        Sums[i] = DcG1PageSum(Pages + i * PAGE_SIZE);
    for (i = 0; i < 16; i++)
    {
        Pieces[i].Physical = Physical + (15 - i) * PAGE_SIZE;
        Pieces[i].Bytes = PAGE_SIZE;
    }

    Start = KeQueryPerformanceCounter(&Frequency);
    for (Sector = DcG1SelfTest ? 0 : 1920; Sector < 2048; Sector += 128)
    {
        KiSh4FlushDcacheRange(Pages, 64 * 1024, TRUE, TRUE);
        if (!NT_SUCCESS(DcG1DiskPiecesRetry(Sector, 128, Pieces, 16, FALSE)))
            break;
    }
    End = KeQueryPerformanceCounter(NULL);
    KiSh4FlushDcacheRange(Pages, 64 * 1024, FALSE, TRUE);

    if (Sector < 2048)
    {
        DcG1DmaPieces = FALSE;
        DPRINT1("DcG1: DMA in pieces failed: turned off\n");
        return;
    }
    for (i = 0; i < 16; i++)
    {
        if (DcG1PageSum(Pages + (15 - i) * PAGE_SIZE) != Sums[i])
        {
            DcG1DmaPieces = FALSE;
            DPRINT1("DcG1: DMA in pieces gave other data (page %lu): turned off\n", i);
            return;
        }
    }

    if (!DcG1SelfTest)
        return;
    Microseconds = (ULONG)(((End.QuadPart - Start.QuadPart) * 1000000) / Frequency.QuadPart);
    if (!Microseconds)
        Microseconds = 1;
    DPRINT1("DcG1: disk read 1024 KB by DMA in 16 pieces a command in %lu ms (%lu KB/s), "
            "same data\n", Microseconds / 1000, (ULONG)((1024ULL * 1000000) / Microseconds));
}

/* How fast the disk reads: 1 MB from its start, 64 KB per command, into
   contiguous memory taken for the test */
static
VOID
DcG1DiskSpeed(VOID)
{
    PHYSICAL_ADDRESS Highest, Physical;
    LARGE_INTEGER Start, End, Frequency;
    ULONG Sector, Microseconds;
    PVOID Buffer;

    if (DcG1Disk.Sectors < 2048)
        return;
    Highest.QuadPart = 0x1FFFFFFF;
    Buffer = MmAllocateContiguousMemory(64 * 1024, Highest);
    if (!Buffer)
    {
        DPRINT1("DcG1: no 64 KB of contiguous memory for the speed test\n");
        return;
    }
    Physical = MmGetPhysicalAddress(Buffer);

    Start = KeQueryPerformanceCounter(&Frequency);
    /* Without the speed test only the last 64 KB, which the check of the
       reads in pieces compares against */
    for (Sector = DcG1SelfTest ? 0 : 1920; Sector < 2048; Sector += 128)
    {
        KiSh4FlushDcacheRange(DCG1_P1(Physical.LowPart), 64 * 1024, TRUE, TRUE);
        if (!NT_SUCCESS(DcG1DiskDmaRetry(Sector, 128, Physical.LowPart, FALSE)))
            break;
    }
    End = KeQueryPerformanceCounter(NULL);

    if (Sector < 2048)
    {
        MmFreeContiguousMemory(Buffer);
        return;
    }
    if (DcG1SelfTest)
    {
        Microseconds = (ULONG)(((End.QuadPart - Start.QuadPart) * 1000000) /
                               Frequency.QuadPart);
        if (!Microseconds)
            Microseconds = 1;
        DPRINT1("DcG1: disk read 1024 KB by DMA in %lu ms (%lu KB/s)\n",
                Microseconds / 1000, (ULONG)((1024ULL * 1000000) / Microseconds));
    }

    if (DcG1DmaPieces)
        DcG1DiskPiecesCheck(Buffer, Physical.LowPart);
    MmFreeContiguousMemory(Buffer);
}

static
VOID
DcG1StartDisk(
    _In_ PDRIVER_OBJECT DriverObject)
{
    WCHAR Directory[32], DiskName[48], LinkName[48], PartitionName[48];
    UNICODE_STRING Name;
    OBJECT_ATTRIBUTES ObjectAttributes;
    HANDLE Handle;
    PDEVICE_OBJECT DiskDevice;
    UCHAR Mbr[512];
    const UCHAR *Entry;
    ULONG i, Partitions = 0, Start, Count;
    NTSTATUS Status;

    if (DcG1DiskProbe(&DcG1Disk) != 0)
    {
        DPRINT1("DcG1: %s\n", DcG1Status());
        return;
    }
    if (DcG1DiskSetDma(&DcG1Disk) != 0)
    {
        DPRINT1("DcG1: disk %s (%I64u MB) not used: %s\n", DcG1Disk.Model,
                DcG1Disk.Sectors / 2048, DcG1Status());
        return;
    }

    /* The partition table, through the DMA buffer */
    if (!NT_SUCCESS(DcG1DiskDmaRetry(0, 1, DcG1BouncePhysical, FALSE)))
    {
        DPRINT1("DcG1: disk %s: sector 0 cannot be read, not used\n", DcG1Disk.Model);
        return;
    }
    RtlCopyMemory(Mbr, DcG1Bounce, sizeof(Mbr));

    DcG1ReadSettings();
    if (DcG1IsBootDisk(Mbr))
        DcG1BootDisk = DcG1WriteEnabled = TRUE;
    DcG1DiskNumber = IoGetConfigurationInformation()->DiskCount;
    RtlStringCbPrintfW(Directory, sizeof(Directory), L"\\Device\\Harddisk%lu", DcG1DiskNumber);
    RtlStringCbPrintfW(DiskName, sizeof(DiskName), L"\\Device\\Harddisk%lu\\DR%lu",
                       DcG1DiskNumber, DcG1DiskNumber);
    RtlStringCbPrintfW(LinkName, sizeof(LinkName), L"\\Device\\Harddisk%lu\\Partition0",
                       DcG1DiskNumber);

    RtlInitUnicodeString(&Name, Directory);
    InitializeObjectAttributes(&ObjectAttributes, &Name,
                               OBJ_CASE_INSENSITIVE | OBJ_PERMANENT | OBJ_KERNEL_HANDLE,
                               NULL, NULL);
    Status = ZwCreateDirectoryObject(&Handle, DIRECTORY_ALL_ACCESS, &ObjectAttributes);
    if (!NT_SUCCESS(Status))
        return;
    ZwClose(Handle);

    if (!NT_SUCCESS(DcG1CreateDevice(DriverObject, DiskName, DcG1KindDisk, 0, NULL, &DiskDevice)))
        return;
    DcG1Link(LinkName, DiskName);
    DcG1Link(L"\\Device\\DcG1Disk", DiskName);
    IoGetConfigurationInformation()->DiskCount++;
    IoRegisterShutdownNotification(DiskDevice);
    DcG1HaveDisk = TRUE;

    DPRINT1("DcG1: disk %s, firmware %s, %I64u MB, %s, multiword DMA 2, %wZ, writes %s\n",
            DcG1Disk.Model, DcG1Disk.Firmware, DcG1Disk.Sectors / 2048,
            DcG1Disk.Lba48 ? "48-bit LBA" : "28-bit LBA", &Name,
            DcG1BootDisk ? "allowed (the system's disk)" :
            DcG1WriteEnabled ? "allowed" : "refused (Services\\DcG1 WriteEnabled)");
    DPRINT1("DcG1: DMA across separate pages %s (Services\\DcG1 DmaPieces)\n",
            DcG1DmaPieces ? "in one command" : "a command per piece");
    if (DcG1WriteEnabled)
        DcG1StartFlushTimer();

    if (Mbr[510] != 0x55 || Mbr[511] != 0xAA)
    {
        DPRINT1("DcG1: no partition table on the disk\n");
    }
    else
    {
        for (i = 0; i < DCG1_MAX_PARTITIONS; i++)
        {
            Entry = &Mbr[446 + i * 16];
            if (!Entry[4])
                continue;
            Start = Entry[8] | (Entry[9] << 8) | (Entry[10] << 16) | ((ULONG)Entry[11] << 24);
            Count = Entry[12] | (Entry[13] << 8) | (Entry[14] << 16) | ((ULONG)Entry[15] << 24);
            if (Entry[4] == PARTITION_EXTENDED || Entry[4] == PARTITION_XINT13_EXTENDED ||
                Entry[4] == 0x85)
            {
                DPRINT1("DcG1: table entry %lu: extended partition, start %lu, %lu MB "
                        "(its logical partitions are not used yet)\n", i + 1, Start, Count / 2048);
                continue;
            }
            RtlStringCbPrintfW(PartitionName, sizeof(PartitionName),
                               L"\\Device\\Harddisk%lu\\Partition%lu", DcG1DiskNumber, Partitions + 1);
            if (NT_SUCCESS(DcG1CreateDevice(DriverObject, PartitionName, DcG1KindDisk,
                                            Partitions + 1, Entry, NULL)))
            {
                Partitions++;
                DPRINT1("DcG1: partition %lu: type %02x, start %lu, %lu MB\n",
                        Partitions, Entry[4], Start, Count / 2048);
            }
        }
    }

    KeAcquireGuardedMutex(&DcG1Lock);
    DcG1DiskSpeed();
    KeReleaseGuardedMutex(&DcG1Lock);
}

static
VOID
DcG1StartCdrom(
    _In_ PDRIVER_OBJECT DriverObject)
{
    CHAR Identity[64];
    UCHAR State = 0xFF, Format = 0;
    NTSTATUS Status;

    if (DcG1GdIdentify(Identity, sizeof(Identity)) != 0)
    {
        DPRINT1("DcG1: no GD-ROM drive: %s (status %02x)\n", DcG1Status(), DcG1LastStatus());
        return;
    }

    if (!NT_SUCCESS(DcG1CreateDevice(DriverObject, L"\\Device\\CdRom0", DcG1KindCdrom,
                                     0, NULL, NULL)))
    {
        return;
    }
    DcG1Link(L"\\Device\\DcGdRom", L"\\Device\\CdRom0");
    IoGetConfigurationInformation()->CdRomCount++;

    if (!DcG1GdDiscPresent(&State, &Format))
    {
        DPRINT1("DcG1: GD-ROM drive %s, \\Device\\CdRom0, no disc (state %u)\n", Identity, State);
        return;
    }
    Status = DcG1GdReadToc();
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DcG1: GD-ROM drive %s, \\Device\\CdRom0, disc format %u, no table of contents\n",
                Identity, Format);
        return;
    }
    DPRINT1("DcG1: GD-ROM drive %s, \\Device\\CdRom0, disc format %u, tracks %u-%u, "
            "%lu MB, %u session(s), last from track %u at sector %lu\n",
            Identity, Format, DcG1FirstTrack, DcG1LastTrack, DcG1LeadOut / 512,
            DcG1SessionCount, DcG1Tracks[DcG1LastSessionTrack].Number,
            DcG1Tracks[DcG1LastSessionTrack].Lba);
}

NTSTATUS
NTAPI
DcG1DriverEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath)
{
    UNREFERENCED_PARAMETER(RegistryPath);

    KeInitializeGuardedMutex(&DcG1Lock);
    {
        UCHAR CheckBefore, CheckAfter, BusStatus, BusDevice;
        int Open = (DcG1Init() == 0);

        DcG1BusState(&CheckBefore, &CheckAfter, &BusStatus, &BusDevice);
        DPRINT1("DcG1: G1 bus %s, boot ROM check state %u before, %u after "
                "(3: passed), status %02x, device select %02x\n",
                Open ? "open" : "closed", CheckBefore, CheckAfter, BusStatus, BusDevice);
    }

    /* The DMA buffer is only touched uncached: no line of it may linger */
    KiSh4FlushDcacheRange(DcG1BounceStorage, sizeof(DcG1BounceStorage), TRUE, TRUE);

    DriverObject->MajorFunction[IRP_MJ_CREATE] = DcG1CreateClose;
    DriverObject->MajorFunction[IRP_MJ_CLOSE] = DcG1CreateClose;
    DriverObject->MajorFunction[IRP_MJ_CLEANUP] = DcG1CreateClose;
    DriverObject->MajorFunction[IRP_MJ_READ] = DcG1ReadWrite;
    DriverObject->MajorFunction[IRP_MJ_WRITE] = DcG1ReadWrite;
    DriverObject->MajorFunction[IRP_MJ_DEVICE_CONTROL] = DcG1DeviceControl;
    DriverObject->MajorFunction[IRP_MJ_FLUSH_BUFFERS] = DcG1Flush;
    DriverObject->MajorFunction[IRP_MJ_SHUTDOWN] = DcG1Flush;
    /* The nodes of the device tree (Enum\Root\DC_G1DISK, DC_GDROM) */
    DriverObject->DriverExtension->AddDevice = DcPnpAddDevice;
    DriverObject->MajorFunction[IRP_MJ_PNP] = DcPnpDispatchPnp;
    DriverObject->MajorFunction[IRP_MJ_POWER] = DcPnpDispatchPower;

    DcG1StartDisk(DriverObject);
    DcG1StartCdrom(DriverObject);
    DcG1Release();

    /* Nothing on the bus is not fatal */
    return STATUS_SUCCESS;
}

/* EOF */
