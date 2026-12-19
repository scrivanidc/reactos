/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     G1 bus ATA access: a disk on the G1 ATA mod and the GD-ROM drive
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Freestanding: shared by the boot stub and the kernel G1 driver (dcg1.c).
 * Not reentrant; callers serialize (one bus, two devices).
 */

#pragma once

#include <stdint.h>

/* Wait at least this long; each user of this file provides it */
void DcG1Delay(unsigned Microseconds);

/* The disk on the G1 ATA mod (ATA device 1) */
typedef struct _DC_G1_DISK
{
    uint64_t Sectors;           /* Addressable 512-byte sectors */
    int Lba48;                  /* Takes 48-bit sector numbers */
    int DmaCapable;             /* Supports multiword DMA mode 2 */
    int Dma;                    /* Multiword DMA mode 2 set up */
    char Model[41];
    char Firmware[9];
} DC_G1_DISK;

/* Open the G1 ATA bus if the Holly's boot ROM check has not passed (it
   reads the ROM through, about 2 MB), and remember the device the boot ROM
   left selected; call first. 0 if the bus is open. */
int DcG1Init(void);

/* What DcG1Init found: the ROM check state before and after it (3: passed),
   the alternate status and the device select register */
void DcG1BusState(uint8_t *CheckBefore, uint8_t *CheckAfter, uint8_t *Status, uint8_t *Device);

/* Look for the disk (IDENTIFY DEVICE); 0 if one answered */
int DcG1DiskProbe(DC_G1_DISK *Disk);

/* Set the disk to multiword DMA mode 2 and the G1 bus to its timing; 0 on
   success (Disk->Dma set) */
int DcG1DiskSetDma(DC_G1_DISK *Disk);

/* Read sectors by programmed I/O (the boot stub); 1 to 256 sectors, 48-bit
   commands past the first 2^28 sectors on a disk that has them */
int DcG1DiskReadPio(const DC_G1_DISK *Disk, uint64_t Sector, unsigned Count, void *Buffer);

/* Move 1 to 256 sectors by DMA between the disk and physical memory
   (32-byte aligned). The caller keeps the caches coherent. */
int DcG1DiskDma(const DC_G1_DISK *Disk, uint64_t Sector, unsigned Count,
                uint32_t Physical, int Write, unsigned TimeoutMs);

/* A piece of physical memory of one DMA command: 32-byte aligned, a
   multiple of 32 bytes */
typedef struct _DC_G1_PIECE
{
    uint32_t Physical;
    uint32_t Bytes;
} DC_G1_PIECE;

/* The same with the sectors in separate pieces of memory, in order: one
   ATA command, the G1 DMA engine started again for each piece (as
   DreamShell's partial DMA reads do). The pieces add up to Count sectors. */
int DcG1DiskDmaPieces(const DC_G1_DISK *Disk, uint64_t Sector, unsigned Count,
                      const DC_G1_PIECE *Pieces, unsigned PieceCount, int Write,
                      unsigned TimeoutMs);

/* Have the disk store its write cache; 0 on success */
int DcG1DiskFlush(const DC_G1_DISK *Disk);

/* Select the device the boot ROM had selected (the GD-ROM drive) */
void DcG1Release(void);

/* The GD-ROM drive (ATA device 0, Sega packet interface). Its identity:
   maker, model and firmware strings; 0 on success */
int DcG1GdIdentify(char *Text, unsigned Size);

/* Where the data of a packet command goes: a contiguous piece of at least
   one byte at byte Offset of the transfer, its size in *Room */
typedef uint8_t *(*DC_G1_SINK)(void *Context, unsigned Offset, unsigned *Room);

/* Send a 12-byte packet command and take up to Length bytes of data by
   programmed I/O (more is read and dropped); 0 on success */
int DcG1GdPacket(const uint8_t Packet[12], DC_G1_SINK Sink, void *Context,
                 unsigned Length, unsigned *Received, unsigned TimeoutMs);

/* After a failure: what went wrong, the status and error registers */
const char *DcG1Status(void);
uint8_t DcG1LastStatus(void);
uint8_t DcG1LastError(void);
/* Bytes the G1 DMA engine had moved when the last DMA ended */
uint32_t DcG1LastDmaCount(void);
