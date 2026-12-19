/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     G1 bus ATA access: a disk on the G1 ATA mod and the GD-ROM drive
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The GD-ROM drive is an ATA device with Sega's own packet commands, the
 * master (device 0) of the one ATA channel on the G1 bus. The bus takes a
 * second device: the "G1 ATA" mod wires an IDE connector to it, for a hard
 * disk, a CompactFlash card or an SSD through an IDE adapter, the slave
 * (device 1). An optical drive emulator (GDEMU and the like) stands in for
 * the GD-ROM drive and answers the same way.
 *
 * Register map and protocol, from the ATA standard and from how other
 * Dreamcast software drives this hardware (KallistiOS hardware/g1ata.c and
 * cdrom.c; DreamShell's isoldr firmware/isoldr/loader/dev/ide/ide.c, GPL-2,
 * by SWAT and Megavolt85, whose device scan and DMA sequence this follows;
 * the Linux gdrom driver):
 *
 *   0xA05F7018  alternate status (read) / device control (write)
 *   0xA05F7080  data, 16 bits
 *   0xA05F7084  error (read) / features (write)
 *   0xA05F7088  interrupt reason (read) / sector count (write)
 *   0xA05F708C  LBA low      0xA05F7090  LBA mid (packets: byte count low)
 *   0xA05F7094  LBA high (packets: byte count high)
 *   0xA05F7098  device select
 *   0xA05F709C  status (read, clears the device interrupt) / command
 *   0xA05F7404  G1 DMA: physical address, 0x7408 length, 0x740C direction
 *               (1: to memory), 0x7414 enable, 0x7418 start (reads nonzero
 *               while running), 0x74F8 bytes moved
 *   0xA05F74A0  DMA read and 0x74A4 DMA write timing
 *   0xA05F74B8  DMA protection: which memory the G1 DMA may reach
 *
 * The disk moves its data by multiword DMA mode 2 only (the boot stub reads
 * by programmed I/O); the drive's packet commands move theirs by
 * programmed I/O. Everything is polled: the Holly interrupts of the G1 bus
 * stay masked, and the "GD-ROM DMA done" event is acknowledged after each
 * transfer. The bus timing for programmed I/O is left as the boot ROM set
 * it for the drive (slow enough for any disk).
 *
 * Freestanding code: the boot stub and the kernel driver (dcg1.c) both
 * build this file.
 */

#include "g1bus.h"

#define G1_ALTSTATUS        0xA05F7018  /* Read */
#define G1_CONTROL          0xA05F7018  /* Write */
#define G1_DATA             0xA05F7080
#define G1_ERROR            0xA05F7084  /* Read */
#define G1_FEATURES         0xA05F7084  /* Write */
#define G1_COUNT            0xA05F7088
#define G1_LBA_LOW          0xA05F708C
#define G1_LBA_MID          0xA05F7090
#define G1_LBA_HIGH         0xA05F7094
#define G1_DEVICE           0xA05F7098
#define G1_STATUS           0xA05F709C  /* Read */
#define G1_COMMAND          0xA05F709C  /* Write */

#define G1_DMA_ADDRESS      0xA05F7404
#define G1_DMA_LENGTH       0xA05F7408
#define G1_DMA_DIRECTION    0xA05F740C
#define G1_DMA_ENABLE       0xA05F7414
#define G1_DMA_START        0xA05F7418
#define G1_DMA_READ_TIMING  0xA05F74A0
#define G1_DMA_WRITE_TIMING 0xA05F74A4
#define G1_DMA_PROTECTION   0xA05F74B8
#define G1_DMA_MOVED        0xA05F74F8

/* The Holly opens the G1 ATA bus only after it has watched the whole boot
   ROM go across the G1 bus (the boot ROM does this at power-on). Until the
   check has passed, every ATA register reads 0xFF. A program that started
   another way may find the bus closed: write the size of the ROM less one,
   then read the ROM through. A ROM with a "magic bootstrap" (0xE6FF as its
   first word instead of 0xE3FF) passes with its first 1 KB. (As KallistiOS
   cdrom_init() does.) */
#define G1_ROM_CHECK_SIZE   0xA05F74E4
#define G1_ROM_CHECK_STATE  0xA05F74EC  /* 0: running, 2: failed, 3: passed */
#define G1_ROM_CHECK_PASSED 3
#define BOOT_ROM            0xA0000000

#define G1_DMA_TO_DEVICE    0
#define G1_DMA_TO_MEMORY    1
#define G1_DMA_UNLOCK_ALL   0x8843007F  /* Any memory */
#define G1_TIMING_WDMA2     0x00001001

/* Holly interrupt events of the G1 DMA */
#define ASIC_ACK_A          0xA05F6900
#define ASIC_ACK_C          0xA05F6908
#define ASIC_A_GD_DMA_DONE  0x00004000
#define ASIC_C_G1_ERRORS    0x00000007  /* Overrun, illegal address, ROM/flash access */

/* Status register */
#define SR_ERR              0x01
#define SR_DRQ              0x08
#define SR_DF               0x20
#define SR_DRDY             0x40
#define SR_BSY              0x80

/* Device select: bit 4 picks the device, bit 6 asks for LBA addressing;
   bits 7 and 5 are set as older devices expect */
#define DEV_GDROM           0xA0
#define DEV_DISK            0xB0
#define DEV_LBA             0x40

#define ATA_READ_SECTORS    0x20
#define ATA_READ_SECTORS_EXT 0x24
#define ATA_READ_DMA_EXT    0x25
#define ATA_WRITE_DMA_EXT   0x35
#define ATA_READ_DMA        0xC8
#define ATA_WRITE_DMA       0xCA
#define ATA_FLUSH_CACHE     0xE7
#define ATA_FLUSH_CACHE_EXT 0xEA
#define ATA_IDENTIFY        0xEC
#define ATA_SET_FEATURES    0xEF
#define ATA_PACKET          0xA0
#define ATA_GD_IDENTIFY     0xA1        /* The drive's own identify command */

#define FEATURE_TRANSFER_MODE   0x03
#define MODE_PIO_DEFAULT        0x00
#define MODE_WDMA2              0x22

#define IN8(a)              (*(volatile uint8_t *)(uintptr_t)(a))
#define IN16(a)             (*(volatile uint16_t *)(uintptr_t)(a))
#define IN32(a)             (*(volatile uint32_t *)(uintptr_t)(a))
#define OUT8(a, v)          (*(volatile uint8_t *)(uintptr_t)(a) = (uint8_t)(v))
#define OUT16(a, v)         (*(volatile uint16_t *)(uintptr_t)(a) = (uint16_t)(v))
#define OUT32(a, v)         (*(volatile uint32_t *)(uintptr_t)(a) = (uint32_t)(v))

static uint8_t DcG1BootDevice;
static uint8_t DcG1CheckBefore, DcG1CheckAfter, DcG1InitialStatus;
static const char *DcG1Reason = "ready";
static uint8_t DcG1Status_, DcG1Error_;
static uint32_t DcG1DmaMoved;

const char *DcG1Status(void)
{
    return DcG1Reason;
}

uint8_t DcG1LastStatus(void)
{
    return DcG1Status_;
}

uint8_t DcG1LastError(void)
{
    return DcG1Error_;
}

uint32_t DcG1LastDmaCount(void)
{
    return DcG1DmaMoved;
}

static int DcG1Fail(const char *Reason)
{
    DcG1Reason = Reason;
    DcG1Status_ = IN8(G1_ALTSTATUS);
    DcG1Error_ = IN8(G1_ERROR);
    return -1;
}

/* The device needs 400 ns after a command or a device change before its
   status means anything: four reads of the alternate status */
static void DcG1Settle(void)
{
    (void)IN8(G1_ALTSTATUS);
    (void)IN8(G1_ALTSTATUS);
    (void)IN8(G1_ALTSTATUS);
    (void)IN8(G1_ALTSTATUS);
}

/* Wait until the selected device is not busy; the status, or -1 after
   TimeoutUs microseconds */
static int DcG1WaitNotBusy(unsigned TimeoutUs)
{
    uint8_t Status;

    for (;;)
    {
        Status = IN8(G1_ALTSTATUS);
        if (!(Status & SR_BSY))
            return Status;
        if (TimeoutUs-- == 0)
            return -1;
        DcG1Delay(1);
    }
}

/* Wait until the selected device is neither busy nor asking for data */
static int DcG1WaitIdle(unsigned TimeoutUs)
{
    uint8_t Status;

    for (;;)
    {
        Status = IN8(G1_ALTSTATUS);
        if (!(Status & (SR_BSY | SR_DRQ)))
            return Status;
        if (TimeoutUs-- == 0)
            return -1;
        DcG1Delay(1);
    }
}

/* A packet command that ended early leaves the drive offering the rest of
   its data, and the drive keeps the bus (DRQ) until that is read: read it
   and drop it, a data block at a time. Only for the drive: a disk asking
   for DMA is not served by reading its data register. */
static void DcG1GdDrain(void)
{
    unsigned Blocks, Block, i;
    int Status;

    if (IN8(G1_DEVICE) & 0x10)
        return;
    for (Blocks = 0; Blocks < 256; Blocks++)
    {
        DcG1Settle();
        Status = DcG1WaitNotBusy(1000000);
        if (Status < 0 || !(Status & SR_DRQ))
            break;
        Block = IN8(G1_LBA_MID) | (IN8(G1_LBA_HIGH) << 8);
        if (!Block)
            Block = 2;
        for (i = 0; i < Block; i += 2)
            (void)IN16(G1_DATA);
    }
    (void)IN8(G1_STATUS);
}

/* Select a device. Changing it while the current one is busy or moving
   data has no defined result (ATA), so wait for that first. */
static int DcG1Select(uint8_t Device, unsigned TimeoutUs)
{
    if (DcG1WaitIdle(TimeoutUs) < 0)
    {
        /* The drive still offering data from a command that ended early */
        if (!(IN8(G1_ALTSTATUS) & SR_DRQ))
            return DcG1Fail("bus busy before the device change");
        DcG1GdDrain();
        if (DcG1WaitIdle(TimeoutUs) < 0)
            return DcG1Fail("bus busy before the device change");
    }
    OUT8(G1_DEVICE, Device);
    DcG1Settle();
    return 0;
}

/* For the probes: a device that is stuck (or a bus that floats) must not
   keep the other device from being looked at, so select it anyway after a
   short wait (DreamShell's g1_dev_scan selects without waiting) */
static void DcG1SelectForProbe(uint8_t Device)
{
    (void)DcG1WaitIdle(10000);
    OUT8(G1_DEVICE, Device);
    DcG1Settle();
}

int DcG1Init(void)
{
    volatile uint32_t *Rom = (volatile uint32_t *)(uintptr_t)BOOT_ROM;
    uint32_t i, Size;

    DcG1CheckBefore = (uint8_t)IN32(G1_ROM_CHECK_STATE);
    if (DcG1CheckBefore != G1_ROM_CHECK_PASSED)
    {
        Size = (IN16(BOOT_ROM) == 0xE6FF) ? 0x400 : 0x200000;
        OUT32(G1_ROM_CHECK_SIZE, Size - 1);
        for (i = 0; i < Size / sizeof(uint32_t); i++)
            (void)Rom[i];
        /* The verdict may take a moment after the last read */
        for (i = 0; i < 100000 && (uint8_t)IN32(G1_ROM_CHECK_STATE) == 0; i++)
            DcG1Delay(1);
    }
    DcG1CheckAfter = (uint8_t)IN32(G1_ROM_CHECK_STATE);
    DcG1InitialStatus = IN8(G1_ALTSTATUS);
    DcG1BootDevice = IN8(G1_DEVICE);
    return (DcG1CheckAfter == G1_ROM_CHECK_PASSED) ? 0 : -1;
}

void DcG1BusState(uint8_t *CheckBefore, uint8_t *CheckAfter, uint8_t *Status, uint8_t *Device)
{
    *CheckBefore = DcG1CheckBefore;
    *CheckAfter = DcG1CheckAfter;
    *Status = DcG1InitialStatus;
    *Device = DcG1BootDevice;
}

void DcG1Release(void)
{
    if (DcG1WaitIdle(100000) >= 0)
        OUT8(G1_DEVICE, DcG1BootDevice);
}

/* IDENTIFY strings: two characters per word, the first in the high byte;
   trailing spaces dropped */
static void DcG1IdString(const uint16_t *Words, unsigned Count, char *Text)
{
    unsigned i, Length = 0;

    for (i = 0; i < Count; i++)
    {
        Text[2 * i] = (char)(Words[i] >> 8);
        Text[2 * i + 1] = (char)(Words[i] & 0xFF);
    }
    for (i = 0; i < 2 * Count; i++)
    {
        if (Text[i] != ' ' && Text[i] != 0)
            Length = i + 1;
        if ((unsigned char)Text[i] < ' ' || (unsigned char)Text[i] > '~')
            Text[i] = '?';
    }
    Text[Length] = 0;
}

int DcG1DiskProbe(DC_G1_DISK *Disk)
{
    uint16_t Id[256];
    unsigned i;
    int Status;

    Disk->Sectors = 0;
    Disk->Lba48 = Disk->DmaCapable = Disk->Dma = 0;
    Disk->Model[0] = Disk->Firmware[0] = 0;

    DcG1SelectForProbe(DEV_DISK | DEV_LBA);
    DcG1Delay(1000);

    /* Nothing drives the bus for a missing device: all ones; the drive
       answers for a missing slave with a zero status */
    Status = IN8(G1_ALTSTATUS);
    if (Status == 0xFF)
    {
        DcG1Release();
        return DcG1Fail("no disk (device 1 does not answer)");
    }

    OUT8(G1_COUNT, 0);
    OUT8(G1_LBA_LOW, 0);
    OUT8(G1_LBA_MID, 0);
    OUT8(G1_LBA_HIGH, 0);
    OUT8(G1_COMMAND, ATA_IDENTIFY);
    DcG1Delay(1000);

    Status = IN8(G1_STATUS);
    if (Status == 0xFF || Status == 0)
    {
        DcG1Release();
        return DcG1Fail("no disk (no status after IDENTIFY)");
    }

    /* A disk spinning up may stay busy for seconds */
    Status = DcG1WaitNotBusy(15000000);
    if (Status < 0)
    {
        DcG1Fail("disk busy for 15 s after IDENTIFY");
        DcG1Release();
        return -1;
    }
    if (Status & SR_ERR)
    {
        /* An ATAPI device puts its signature in the LBA registers */
        if (IN8(G1_LBA_MID) == 0x14 && IN8(G1_LBA_HIGH) == 0xEB)
            DcG1Fail("device 1 is an ATAPI device, not a disk");
        else
            DcG1Fail("device 1 refused IDENTIFY");
        DcG1Release();
        return -1;
    }
    if (!(Status & SR_DRQ))
    {
        DcG1Fail("device 1 gave no IDENTIFY data");
        DcG1Release();
        return -1;
    }

    for (i = 0; i < 256; i++)
        Id[i] = IN16(G1_DATA);
    (void)IN8(G1_STATUS);

    DcG1IdString(&Id[27], 20, Disk->Model);
    DcG1IdString(&Id[23], 4, Disk->Firmware);

    if (!(Id[49] & 0x0200))
    {
        DcG1Release();
        return DcG1Fail("disk without LBA addressing (CHS only)");
    }

    Disk->Lba48 = (Id[83] & 0x0400) ? 1 : 0;
    if (Disk->Lba48)
    {
        Disk->Sectors = (uint64_t)Id[100] | ((uint64_t)Id[101] << 16) |
                        ((uint64_t)Id[102] << 32) | ((uint64_t)Id[103] << 48);
    }
    if (!Disk->Sectors)
        Disk->Sectors = (uint32_t)Id[60] | ((uint32_t)Id[61] << 16);
    Disk->DmaCapable = (Id[63] & 0x0004) ? 1 : 0;

    DcG1Release();
    DcG1Reason = "ready";
    return 0;
}

static int DcG1SetTransferMode(uint8_t Mode)
{
    int Status;

    OUT8(G1_FEATURES, FEATURE_TRANSFER_MODE);
    OUT8(G1_COUNT, Mode);
    OUT8(G1_LBA_LOW, 0);
    OUT8(G1_LBA_MID, 0);
    OUT8(G1_LBA_HIGH, 0);
    OUT8(G1_COMMAND, ATA_SET_FEATURES);
    DcG1Delay(1000);

    Status = DcG1WaitNotBusy(1000000);
    if (Status < 0)
        return DcG1Fail("disk busy after SET FEATURES");
    Status = IN8(G1_STATUS);
    if (Status & (SR_ERR | SR_DF))
        return DcG1Fail("disk refused the transfer mode");
    return 0;
}

int DcG1DiskSetDma(DC_G1_DISK *Disk)
{
    int Result = -1;

    Disk->Dma = 0;
    if (!Disk->DmaCapable)
        return DcG1Fail("disk without multiword DMA mode 2");
    if (DcG1Select(DEV_DISK | DEV_LBA, 1000000) != 0)
        return -1;

    if (DcG1SetTransferMode(MODE_PIO_DEFAULT) == 0 &&
        DcG1SetTransferMode(MODE_WDMA2) == 0)
    {
        OUT32(G1_DMA_READ_TIMING, G1_TIMING_WDMA2);
        OUT32(G1_DMA_WRITE_TIMING, G1_TIMING_WDMA2);
        OUT32(G1_DMA_PROTECTION, G1_DMA_UNLOCK_ALL);
        Disk->Dma = 1;
        DcG1Reason = "ready";
        Result = 0;
    }

    DcG1Release();
    return Result;
}

/* Device select, sector count and sector number of a command; 48-bit
   commands take the high bytes first in the same registers */
static void DcG1SetSectors(uint64_t Sector, unsigned Count, int Lba48)
{
    if (Lba48)
    {
        OUT8(G1_DEVICE, DEV_DISK | DEV_LBA);
        OUT8(G1_COUNT, Count >> 8);
        OUT8(G1_LBA_LOW, Sector >> 24);
        OUT8(G1_LBA_MID, Sector >> 32);
        OUT8(G1_LBA_HIGH, Sector >> 40);
    }
    else
    {
        OUT8(G1_DEVICE, DEV_DISK | DEV_LBA | ((Sector >> 24) & 0x0F));
    }
    OUT8(G1_COUNT, Count & 0xFF);      /* 0 means 256 */
    OUT8(G1_LBA_LOW, Sector);
    OUT8(G1_LBA_MID, Sector >> 8);
    OUT8(G1_LBA_HIGH, Sector >> 16);
}

/* 28-bit commands reach the first 2^28 sectors, 256 at a time */
static int DcG1UseLba48(const DC_G1_DISK *Disk, uint64_t Sector, unsigned Count)
{
    return Disk->Lba48 && (Sector + Count > 0x0FFFFFFF);
}

int DcG1DiskReadPio(const DC_G1_DISK *Disk, uint64_t Sector, unsigned Count, void *Buffer)
{
    uint8_t *Bytes = Buffer;
    unsigned i, j;
    uint16_t Word;
    int Status, Lba48 = DcG1UseLba48(Disk, Sector, Count);

    if (!Count || Count > 256 || Sector + Count > Disk->Sectors)
        return DcG1Fail("sectors out of range");
    if (!Lba48 && Sector + Count > 0x0FFFFFFF)
        return DcG1Fail("sectors beyond 128 GB on a 28-bit disk");
    if (DcG1Select(DEV_DISK | DEV_LBA, 1000000) != 0)
        return -1;

    DcG1SetSectors(Sector, Count, Lba48);
    if (DcG1WaitNotBusy(1000000) < 0)
    {
        DcG1Fail("disk busy before READ SECTORS");
        DcG1Release();
        return -1;
    }
    OUT8(G1_COMMAND, Lba48 ? ATA_READ_SECTORS_EXT : ATA_READ_SECTORS);

    for (i = 0; i < Count; i++)
    {
        DcG1Settle();
        Status = DcG1WaitNotBusy(10000000);
        if (Status < 0 || (Status & (SR_ERR | SR_DF)) || !(Status & SR_DRQ))
        {
            DcG1Fail(Status < 0 ? "disk busy reading" : "disk read error");
            DcG1Release();
            return -1;
        }
        for (j = 0; j < 256; j++)
        {
            Word = IN16(G1_DATA);
            *Bytes++ = (uint8_t)Word;
            *Bytes++ = (uint8_t)(Word >> 8);
        }
    }

    (void)IN8(G1_STATUS);
    DcG1Release();
    return 0;
}

int DcG1DiskDma(const DC_G1_DISK *Disk, uint64_t Sector, unsigned Count,
                uint32_t Physical, int Write, unsigned TimeoutMs)
{
    DC_G1_PIECE Piece;

    Piece.Physical = Physical;
    Piece.Bytes = Count * 512;
    return DcG1DiskDmaPieces(Disk, Sector, Count, &Piece, 1, Write, TimeoutMs);
}

int DcG1DiskDmaPieces(const DC_G1_DISK *Disk, uint64_t Sector, unsigned Count,
                      const DC_G1_PIECE *Pieces, unsigned PieceCount, int Write,
                      unsigned TimeoutMs)
{
    int Lba48 = DcG1UseLba48(Disk, Sector, Count);
    uint32_t Waited = 0, Limit = TimeoutMs * 1000u, Total = 0, Moved = 0;
    unsigned Piece;
    int Status;
    uint8_t Command;

    DcG1DmaMoved = 0;
    if (!Disk->Dma)
        return DcG1Fail("no DMA set up");
    if (!Count || Count > 256 || Sector + Count > Disk->Sectors)
        return DcG1Fail("sectors out of range");
    if (!PieceCount)
        return DcG1Fail("no memory for the DMA");
    for (Piece = 0; Piece < PieceCount; Piece++)
    {
        if ((Pieces[Piece].Physical & 31) || (Pieces[Piece].Physical & 0xE0000000) ||
            !Pieces[Piece].Bytes || (Pieces[Piece].Bytes & 31))
        {
            return DcG1Fail("DMA buffer not 32-byte aligned physical memory");
        }
        Total += Pieces[Piece].Bytes;
    }
    if (Total != Count * 512)
        return DcG1Fail("DMA pieces do not add up to the sectors");
    if (!Lba48 && Sector + Count > 0x0FFFFFFF)
        return DcG1Fail("sectors beyond 128 GB on a 28-bit disk");

    if (DcG1Select(DEV_DISK | DEV_LBA, 1000000) != 0)
        return -1;

    DcG1SetSectors(Sector, Count, Lba48);

    OUT32(G1_DMA_PROTECTION, G1_DMA_UNLOCK_ALL);
    OUT32(G1_DMA_ADDRESS, Pieces[0].Physical);
    OUT32(G1_DMA_LENGTH, Pieces[0].Bytes);
    OUT32(G1_DMA_DIRECTION, Write ? G1_DMA_TO_DEVICE : G1_DMA_TO_MEMORY);
    OUT32(G1_DMA_ENABLE, 1);

    Status = DcG1WaitNotBusy(1000000);
    while (Status >= 0 && !(Status & SR_DRDY) && Waited < 1000000)
    {
        DcG1Delay(1);
        Waited++;
        Status = IN8(G1_ALTSTATUS);
    }
    if (Status < 0 || !(Status & SR_DRDY))
    {
        OUT32(G1_DMA_ENABLE, 0);
        DcG1Fail("disk not ready for the DMA command");
        DcG1Release();
        return -1;
    }

    if (Write)
        Command = Lba48 ? ATA_WRITE_DMA_EXT : ATA_WRITE_DMA;
    else
        Command = Lba48 ? ATA_READ_DMA_EXT : ATA_READ_DMA;
    OUT8(G1_COMMAND, Command);

    /* The device keeps asking for the rest of the command's data while the
       engine is set up for the next piece */
    Waited = 0;
    for (Piece = 0; Piece < PieceCount; Piece++)
    {
        if (Piece)
        {
            OUT32(G1_DMA_ADDRESS, Pieces[Piece].Physical);
            OUT32(G1_DMA_LENGTH, Pieces[Piece].Bytes);
        }
        OUT32(G1_DMA_START, 1);

        for (; IN32(G1_DMA_START) != 0; Waited++)
        {
            if (Waited >= Limit)
            {
                DcG1DmaMoved = Moved + IN32(G1_DMA_MOVED);
                OUT32(G1_DMA_ENABLE, 0);
                OUT32(ASIC_ACK_A, ASIC_A_GD_DMA_DONE);
                DcG1Fail("DMA did not end");
                DcG1Release();
                return -1;
            }
            DcG1Delay(1);
        }
        Moved += IN32(G1_DMA_MOVED);
        OUT32(ASIC_ACK_A, ASIC_A_GD_DMA_DONE);
    }

    DcG1DmaMoved = Moved;
    OUT32(G1_DMA_ENABLE, 0);
    OUT32(ASIC_ACK_A, ASIC_A_GD_DMA_DONE);

    /* The device may still finish the command after the last word */
    DcG1Settle();
    Status = DcG1WaitIdle(TimeoutMs * 1000u);
    if (Status < 0)
    {
        DcG1Fail("disk busy after the DMA");
        DcG1Release();
        return -1;
    }
    Status = IN8(G1_STATUS);        /* Also clears the device interrupt */
    if ((Status & (SR_ERR | SR_DF)) || (IN32(ASIC_ACK_C) & ASIC_C_G1_ERRORS))
    {
        DcG1Fail((Status & (SR_ERR | SR_DF)) ? "disk reported an error" : "G1 DMA error");
        OUT32(ASIC_ACK_C, ASIC_C_G1_ERRORS);
        DcG1Release();
        return -1;
    }

    DcG1Release();
    return 0;
}

int DcG1DiskFlush(const DC_G1_DISK *Disk)
{
    int Status;

    if (DcG1Select(DEV_DISK | DEV_LBA, 1000000) != 0)
        return -1;
    OUT8(G1_COMMAND, Disk->Lba48 ? ATA_FLUSH_CACHE_EXT : ATA_FLUSH_CACHE);
    DcG1Delay(1000);

    Status = DcG1WaitNotBusy(30000000);
    if (Status < 0 || (IN8(G1_STATUS) & (SR_ERR | SR_DF)))
    {
        DcG1Fail(Status < 0 ? "disk busy for 30 s flushing" : "disk refused FLUSH CACHE");
        DcG1Release();
        return -1;
    }

    DcG1Release();
    return 0;
}

/* Packet commands of the GD-ROM drive: features 0 (data by programmed
   I/O), the most bytes per data block in the byte count registers, the
   PACKET command, then the 12 command bytes as six words once the drive
   asks for them. Each data block the drive offers is announced by DRQ
   with its size in the byte count registers. */
int DcG1GdPacket(const uint8_t Packet[12], DC_G1_SINK Sink, void *Context,
                 unsigned Length, unsigned *Received, unsigned TimeoutMs)
{
    unsigned Done = 0, Block, Room = 0, i;
    uint8_t *Target = 0;
    uint16_t Word;
    int Status;

    *Received = 0;
    if (DcG1Select(DEV_GDROM, 1000000) != 0)
        return -1;

    Block = (Length > 0xF800 || Length == 0) ? 0xF800 : ((Length + 1) & ~1u);
    OUT8(G1_FEATURES, 0);
    OUT8(G1_LBA_MID, Block & 0xFF);
    OUT8(G1_LBA_HIGH, Block >> 8);
    OUT8(G1_COMMAND, ATA_PACKET);
    DcG1Settle();

    Status = DcG1WaitNotBusy(1000000);
    if (Status < 0 || !(Status & SR_DRQ))
    {
        DcG1Fail(Status < 0 ? "drive busy after PACKET" : "drive did not take the packet");
        (void)IN8(G1_STATUS);
        return -1;
    }

    for (i = 0; i < 12; i += 2)
        OUT16(G1_DATA, Packet[i] | (Packet[i + 1] << 8));

    /* The drive takes the command (busy) or offers data; an emulated
       drive may take a little while to show either */
    DcG1Settle();
    for (i = 0; i < 10000; i++)
    {
        if (IN8(G1_ALTSTATUS) & (SR_BSY | SR_DRQ | SR_ERR))
            break;
        DcG1Delay(1);
    }

    for (;;)
    {
        DcG1Settle();
        Status = DcG1WaitNotBusy(TimeoutMs * 1000u);
        if (Status < 0)
        {
            DcG1Fail("drive busy for too long");
            return -1;
        }
        if (Status & (SR_ERR | SR_DF))
        {
            DcG1Fail("drive reported an error");
            (void)IN8(G1_STATUS);
            return -1;
        }
        if (!(Status & SR_DRQ))
        {
            /* Neither busy nor offering data: the command is over, or the
               drive has not taken up its next block yet (the GD-ROM drive
               shows this between the blocks of a read). The end shows in
               the interrupt reason: command, to the host. */
            if (Done >= Length || (IN8(G1_COUNT) & 3) == 3)
                break;
            for (i = 0; i < TimeoutMs * 1000u; i++)
            {
                Status = IN8(G1_ALTSTATUS);
                if ((Status & (SR_BSY | SR_DRQ | SR_ERR)) || (IN8(G1_COUNT) & 3) == 3)
                    break;
                DcG1Delay(1);
            }
            if (Status & (SR_BSY | SR_DRQ | SR_ERR))
                continue;
            break;
        }

        Block = IN8(G1_LBA_MID) | (IN8(G1_LBA_HIGH) << 8);
        if (!Block)
        {
            DcG1Fail("drive offered an empty data block");
            (void)IN8(G1_STATUS);
            return -1;
        }
        for (i = 0; i < Block; i += 2)
        {
            Word = IN16(G1_DATA);
            if (Done + i < Length)
            {
                if (!Room)
                    Target = Sink(Context, Done + i, &Room);
                *Target++ = (uint8_t)Word;
                Room--;
                if (Done + i + 1 < Length)
                {
                    if (!Room)
                        Target = Sink(Context, Done + i + 1, &Room);
                    *Target++ = (uint8_t)(Word >> 8);
                    Room--;
                }
            }
        }
        Done += Block;
    }

    (void)IN8(G1_STATUS);
    *Received = (Done < Length) ? Done : Length;
    return 0;
}

/* The drive's identify data: 80 bytes, the strings in byte order at 16
   (maker), 32 (model) and 48 (firmware), 16 bytes each */
int DcG1GdIdentify(char *Text, unsigned Size)
{
    uint8_t Id[80];
    uint16_t Word;
    unsigned i, Out = 0, Field, Last;
    int Status;

    if (!Size)
        return -1;
    Text[0] = 0;
    DcG1SelectForProbe(DEV_GDROM);
    DcG1Delay(1000);
    Status = IN8(G1_ALTSTATUS);
    if (Status == 0xFF)
        return DcG1Fail("device 0 does not answer");

    OUT8(G1_COMMAND, ATA_GD_IDENTIFY);
    DcG1Settle();
    Status = DcG1WaitNotBusy(1000000);
    if (Status < 0 || (Status & SR_ERR) || !(Status & SR_DRQ))
    {
        DcG1Fail(Status < 0 ? "drive busy after IDENTIFY" : "drive gave no identify data");
        (void)IN8(G1_STATUS);
        return -1;
    }

    for (i = 0; i < 80; i += 2)
    {
        Word = IN16(G1_DATA);
        Id[i] = (uint8_t)Word;
        Id[i + 1] = (uint8_t)(Word >> 8);
    }
    /* Drain whatever else it offers */
    for (i = 0; i < 256 && (IN8(G1_ALTSTATUS) & SR_DRQ); i++)
        (void)IN16(G1_DATA);
    (void)IN8(G1_STATUS);

    for (Field = 16; Field <= 48; Field += 16)
    {
        Last = 0;
        for (i = 0; i < 16; i++)
        {
            if (Id[Field + i] > ' ' && Id[Field + i] <= '~')
                Last = i + 1;
        }
        if (Last && Out && Out + 1 < Size)
            Text[Out++] = ' ';
        for (i = 0; i < Last && Out + 1 < Size; i++)
            Text[Out++] = (Id[Field + i] >= ' ' && Id[Field + i] <= '~') ? (char)Id[Field + i] : '?';
    }
    Text[Out] = 0;
    return 0;
}
