/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     What Chocolate Doom 2.2.1's music files take from its own
 *              headers and doomgeneric's lack
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Force-included into i_oplmusic.c and midifile.c only (CMakeLists.txt).
 */

#ifndef OPLCOMPAT_H
#define OPLCOMPAT_H

/* Chocolate Doom's i_sound.h */
typedef enum
{
    opl_v_old,   /* Hexen, Heretic */
    opl_v_new    /* Doom, Strife */
} opl_driver_ver_t;

void I_SetOPLDriverVer(opl_driver_ver_t ver);

/* Its i_swap.h, on SDL: MIDI files are big-endian, the SH-4 runs little */
#define SDL_SwapBE16(x) ((unsigned short)__builtin_bswap16(x))
#define SDL_SwapBE32(x) ((unsigned int)__builtin_bswap32(x))

#endif /* OPLCOMPAT_H */
