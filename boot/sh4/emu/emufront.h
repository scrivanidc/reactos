/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The Win32 front end shared by the emulators (ROADMAP-SH4.md
 *              stage 8, item 6)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * One window with a menu; the frame drawn in RGB565, the screen's own
 * format, scaled 2x (or not) by the program into a DIB section that GDI
 * copies as it is; the sound on waveOut at EMU_SAMPLE_RATE, 16-bit
 * stereo, whose buffers pace the emulation (a frame is run when one of
 * them is free; when the emulation falls behind, frames are run without
 * being drawn); the keyboard and the first joystick (joyGetPosEx: the
 * Dreamcast controller).
 *
 * A core gives EmuCore; its Frame runs one frame of the machine and calls
 * EmuVideo (unless told to skip the drawing) and EmuAudio. Only C types
 * here, no windows.h: the headers of a core often have their own BYTE,
 * WORD or basetsd.h.
 */

#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EMU_SAMPLE_RATE         22050

/* The buttons of the machines, as the front end reads them */
#define EMU_UP                  0x0001
#define EMU_DOWN                0x0002
#define EMU_LEFT                0x0004
#define EMU_RIGHT               0x0008
#define EMU_A                   0x0010
#define EMU_B                   0x0020
#define EMU_START               0x0040
#define EMU_SELECT              0x0080
#define EMU_X                   0x0100
#define EMU_Y                   0x0200

typedef struct _EMU_CORE
{
    const char *Name;           /* Window title, registry key */
    const char *Filter;         /* Of the Open dialog */
    const char *About;
    const char *Keys;           /* What the buttons do on this machine */
    int (*Load)(const char *Path);      /* Nonzero when loaded */
    void (*Unload)(void);
    void (*Reset)(void);
    void (*Frame)(uint32_t Buttons, int Skip);
    uint32_t (*FrameRate)(void);        /* In millihertz */
} EMU_CORE;

extern const EMU_CORE EmuCore;

/* The frame: RGB565, Pitch in pixels */
void EmuVideo(const uint16_t *Pixels, int Pitch, int Width, int Height);

/* The sound of the frame: 16-bit stereo pairs at EMU_SAMPLE_RATE */
void EmuAudio(const int16_t *Samples, int Frames);

/* Why Load failed (shown under "Could not load"): an unknown mapper... */
void EmuSetError(const char *Text);

#ifdef __cplusplus
}
#endif
