/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     SD card access over the SCI port (SPI mode)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Freestanding: shared by the boot stub and the kernel SD disk driver.
 * Not reentrant; callers serialize.
 */

#pragma once

#include <stdint.h>

/* The port of the SD adapter: SCI (synchronous serial) or SCIF (the serial
   port, its pins driven by software). Selecting one forgets the card. */
#define DC_SD_PORT_SCI      0
#define DC_SD_PORT_SCIF     1
void DcSdSelectPort(int Port);
int DcSdGetPort(void);

/* Initialize the card on the selected port (SCI by default); 0 on success.
   DcSdStatus() describes the result. */
int DcSdInit(void);

/* Card capacity in 512-byte sectors, from the CSD register; 0 on success */
int DcSdReadCapacity(uint32_t *SectorCount);

/* Read one 512-byte block; 0 on success */
int DcSdReadBlock(uint32_t Block, void *Buffer);

/* Write one 512-byte block, waiting until the card has stored it; 0 on
   success */
int DcSdWriteBlock(uint32_t Block, const void *Buffer);

/* Move data blocks by DMA (SCI only, after DcSdInit); 0 on success. A DMA
   failure turns it off again, see DcSdDmaEnabled and DcSdStatus. */
int DcSdEnableDma(void);
int DcSdDmaEnabled(void);

/* Count consecutive 512-byte blocks with one command (CMD18 / CMD25),
   falling back to single blocks after an error; 0 on success */
int DcSdReadBlocks(uint32_t Block, unsigned Count, void *Buffer);
int DcSdWriteBlocks(uint32_t Block, unsigned Count, const void *Buffer);

/* The same read, block Index into Target(Context, Index) (best: P1 and
   32-byte aligned, which DMA fills directly) */
typedef uint8_t *(*DC_SD_BLOCK_TARGET)(void *Context, unsigned Index);
int DcSdReadBlocksTo(uint32_t Block, unsigned Count, DC_SD_BLOCK_TARGET Target, void *Context);

/* The fast transfers (on by default; off: the earlier ones, to compare) */
void DcSdSetFast(int On);
int DcSdFast(void);

/* The same, each block from Source(Context, Index), which may return the
   same scratch buffer every time (a block is sent before the next call) */
typedef const uint8_t *(*DC_SD_BLOCK_SOURCE)(void *Context, unsigned Index);
int DcSdWriteBlocksFrom(uint32_t Block, unsigned Count, DC_SD_BLOCK_SOURCE Source, void *Context);

/* Card type after a successful DcSdInit, or the reason it failed */
const char *DcSdStatus(void);

/* Reads and writes (commands or blocks) repeated after an error */
unsigned DcSdRetryCount(void);

/* Write protection bits of the CSD last read by DcSdReadCapacity: 1
   temporary, 2 permanent */
int DcSdCsdWriteProtection(void);

/* Nonzero if the card accepted CRC checking (CMD59) */
int DcSdCrcEnabled(void);
