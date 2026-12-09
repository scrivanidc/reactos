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

/* Card type after a successful DcSdInit, or the reason it failed */
const char *DcSdStatus(void);

/* Reads and writes (commands or blocks) repeated after an error since
   DcSdInit */
unsigned DcSdRetryCount(void);

/* Nonzero if the card accepted CRC checking (CMD59) */
int DcSdCrcEnabled(void);
