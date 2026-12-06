/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     SD card access over the SCI port, for the boot stub
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

#pragma once

#include <stdint.h>

/* Initialize the card; 0 on success. DcSdStatus() describes the result. */
int DcSdInit(void);

/* Read one 512-byte block; 0 on success */
int DcSdReadBlock(uint32_t Block, void *Buffer);

/* Card type after a successful DcSdInit, or the reason it failed */
const char *DcSdStatus(void);
