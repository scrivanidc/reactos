/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Read-only FAT16/FAT32 file reading for the boot stub
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

#pragma once

#include <stdint.h>

typedef struct _DC_FAT_FILE
{
    uint32_t FirstCluster;
    uint32_t Size;
} DC_FAT_FILE;

/* Mount the FAT volume that starts at this sector of the SD card; 0 on
   success. DcFatError() tells what failed. */
int DcFatMount(uint32_t FirstSector);

/* Find a file by its path from the root, "\" separated, each component a
   short (8.3) name, compared without case; 0 on success */
int DcFatOpen(const char *Path, DC_FAT_FILE *File);

/* Read the first Size bytes of the file (at most its size); 0 on success */
int DcFatRead(const DC_FAT_FILE *File, void *Buffer, uint32_t Size);

const char *DcFatError(void);
