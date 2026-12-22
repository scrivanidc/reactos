/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Private interface between dcvideo.sys and its display driver
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

#pragma once

/*
 * The frame buffer through the SH-4 store queues: the address of its first
 * byte in the store queue area (0xE0000000), where the kernel's TLB miss
 * handler maps the video RAM. Fails when the store queues are switched off
 * (DcStoreQueues = 0 in the Device0 key) or failed dcvideo's self-test.
 */
#define IOCTL_DCVIDEO_QUERY_STORE_QUEUES \
    CTL_CODE(FILE_DEVICE_VIDEO, 0x900, METHOD_BUFFERED, FILE_ANY_ACCESS)

typedef struct _DCVIDEO_STORE_QUEUES
{
    ULONG_PTR FrameBuffer;
} DCVIDEO_STORE_QUEUES, *PDCVIDEO_STORE_QUEUES;
