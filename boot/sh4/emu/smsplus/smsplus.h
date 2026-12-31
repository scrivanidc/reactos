/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The port header of SMS Plus GX (shared.h includes it): the
 *              sound rate of the front end, no surface to lock
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

#ifndef SMSPLUS_H
#define SMSPLUS_H

#define SOUND_FREQUENCY     22050   /* EMU_SAMPLE_RATE */

#define VIDEO_WIDTH_SMS     256
#define VIDEO_HEIGHT_SMS    192
#define VIDEO_WIDTH_GG      160
#define VIDEO_HEIGHT_GG     144

#define LOCK_VIDEO
#define UNLOCK_VIDEO

#endif
