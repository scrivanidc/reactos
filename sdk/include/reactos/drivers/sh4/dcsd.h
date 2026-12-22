/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     SD card disk driver (dcsd) private control code
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

#pragma once

/*
 * IOCTL_DCSD_CONTROL, on the card's disk (\Device\Harddisk0\Partition0
 * when there is a card): input a ULONG command, output DCSD_STATISTICS as
 * they are after it. Used by "dcwin32 sdtest".
 */
#define IOCTL_DCSD_CONTROL \
    CTL_CODE(FILE_DEVICE_DISK, 0xD50, METHOD_BUFFERED, FILE_ANY_ACCESS)

#define DCSD_CONTROL_QUERY      0   /* Nothing changes */
#define DCSD_CONTROL_FAST_ON    1   /* The fast transfers (the default) */
#define DCSD_CONTROL_FAST_OFF   2   /* The earlier transfers, to compare */
#define DCSD_CONTROL_RESET      3   /* The counters start again */

typedef struct _DCSD_STATISTICS
{
    ULONG Fast;             /* Fast transfers on */
    ULONG Port;             /* 0 SCI, 1 SCIF */
    ULONG Dma;              /* Data blocks by DMA */
    ULONG Crc;              /* Data CRCs checked */
    ULONG Reads;            /* Read requests */
    ULONG ReadSectors;
    ULONG ReadUs;           /* Time in the driver, card locked */
    ULONG Writes;
    ULONG WriteSectors;
    ULONG WriteUs;
    ULONG Retries;          /* Commands or blocks repeated after an error */
    ULONG Commands;         /* Read and write commands sent (runs) */
} DCSD_STATISTICS, *PDCSD_STATISTICS;
