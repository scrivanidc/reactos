/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     InfoNES (the NES and the Famicom) on the emulators' front end
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * InfoNES is the system-dependent half of its own port here
 * (InfoNES_System.h). Its emulation loop, InfoNES_Cycle, runs until the
 * pad asks it to quit, which it reads at the start of the vertical
 * blanking: InfoNES_PadState always asks, so that each call is one frame
 * of the machine, and the next one goes on from the scanline after it.
 *
 * The frame is drawn in RGB555 with bit 15 a flag of the renderer (an
 * opaque background, under the sprites behind it): it is made RGB565 for
 * the front end, 224 lines as a television shows them (the first and last
 * 8 lines are under its frame). The five channels of the sound (two
 * pulses, the triangle, the noise, the samples), 8-bit levels at
 * 22050 Hz, are mixed in their NES proportions to 16-bit stereo, the DC
 * taken away. The battery RAM of a game is kept next to it (<game>.sav).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>

#include "InfoNES.h"
#include "InfoNES_System.h"
#include "InfoNES_pAPU.h"
#include "emufront.h"

#define NES_FIRST_LINE          8
#define NES_LINES               224
#define NES_MAX_SAMPLES         1024

/* The 2C02's colors, RGB555 (from the Linux port of InfoNES) */
WORD NesPalette[64] =
{
    0x39ce, 0x1071, 0x0015, 0x2013, 0x440e, 0x5402, 0x5000, 0x3c20,
    0x20a0, 0x0100, 0x0140, 0x00e2, 0x0ceb, 0x0000, 0x0000, 0x0000,
    0x5ef7, 0x01dd, 0x10fd, 0x401e, 0x5c17, 0x700b, 0x6ca0, 0x6521,
    0x45c0, 0x0240, 0x02a0, 0x0247, 0x0211, 0x0000, 0x0000, 0x0000,
    0x7fff, 0x1eff, 0x2e5f, 0x223f, 0x79ff, 0x7dd6, 0x7dcc, 0x7e67,
    0x7ae7, 0x4342, 0x2769, 0x2ff3, 0x03bb, 0x0000, 0x0000, 0x0000,
    0x7fff, 0x579f, 0x635f, 0x6b3f, 0x7f1f, 0x7f1b, 0x7ef6, 0x7f75,
    0x7f94, 0x73f4, 0x57d7, 0x5bf9, 0x4ffe, 0x0000, 0x0000, 0x0000
};

static uint32_t NesScreen[NES_DISP_WIDTH * NES_LINES / 2];
static int16_t NesSamples[NES_MAX_SAMPLES * 2];
static int32_t NesLastIn, NesLastOut;   /* Of the DC blocker */
static DWORD NesPad;
static int NesSkip;
static int NesInitialized;
static char NesSavePath[1024];

/* SYSTEM FUNCTIONS OF INFONES ***********************************************/

int InfoNES_Menu()
{
    return 0;
}

int InfoNES_ReadRom(const char *pszFileName)
{
    FILE *File;

    File = fopen(pszFileName, "rb");
    if (!File)
    {
        EmuSetError("The file cannot be opened.");
        return -1;
    }
    if ((fread(&NesHeader, sizeof(NesHeader), 1, File) != 1) ||
        (memcmp(NesHeader.byID, "NES\x1a", 4) != 0) || !NesHeader.byRomSize)
    {
        EmuSetError("It is not a NES game (an iNES file, .nes).");
        fclose(File);
        return -1;
    }

    memset(SRAM, 0, SRAM_SIZE);
    /* A trainer goes at 7000h */
    if (NesHeader.byInfo1 & 4)
        fread(&SRAM[0x1000], 512, 1, File);

    ROM = (BYTE *)malloc(NesHeader.byRomSize * 0x4000);
    if (NesHeader.byVRomSize)
        VROM = (BYTE *)malloc(NesHeader.byVRomSize * 0x2000);
    if (!ROM || (NesHeader.byVRomSize && !VROM))
    {
        EmuSetError("Not enough memory for the game.");
        fclose(File);
        InfoNES_ReleaseRom();
        return -1;
    }
    if ((fread(ROM, 0x4000, NesHeader.byRomSize, File) != NesHeader.byRomSize) ||
        (NesHeader.byVRomSize &&
         (fread(VROM, 0x2000, NesHeader.byVRomSize, File) != NesHeader.byVRomSize)))
    {
        EmuSetError("The file is shorter than its header says.");
        fclose(File);
        InfoNES_ReleaseRom();
        return -1;
    }
    fclose(File);
    return 0;
}

void InfoNES_ReleaseRom()
{
    free(ROM);
    ROM = NULL;
    free(VROM);
    VROM = NULL;
}

/* At line 240 of a frame being drawn */
void InfoNES_LoadFrame()
{
    const WORD *First = &WorkFrame[NES_FIRST_LINE * NES_DISP_WIDTH];
    const uint32_t *Src = (const uint32_t *)First;
    uint32_t *Dst = NesScreen;
    int i;

    /* The SH-4 has no unaligned 32-bit loads */
    if ((uintptr_t)First & 3)
    {
        uint16_t *Pixel = (uint16_t *)NesScreen;

        for (i = 0; i < NES_DISP_WIDTH * NES_LINES; i++)
            Pixel[i] = ((First[i] & 0x7FE0) << 1) | (First[i] & 0x001F);
        EmuVideo(Pixel, NES_DISP_WIDTH, NES_DISP_WIDTH, NES_LINES);
        return;
    }

    /* Two pixels at a time: RGB555 (and the flag) to RGB565 */
    for (i = 0; i < NES_DISP_WIDTH * NES_LINES / 2; i += 4)
    {
        uint32_t p0 = Src[i], p1 = Src[i + 1], p2 = Src[i + 2], p3 = Src[i + 3];
        Dst[i] = ((p0 & 0x7FE07FE0) << 1) | (p0 & 0x001F001F);
        Dst[i + 1] = ((p1 & 0x7FE07FE0) << 1) | (p1 & 0x001F001F);
        Dst[i + 2] = ((p2 & 0x7FE07FE0) << 1) | (p2 & 0x001F001F);
        Dst[i + 3] = ((p3 & 0x7FE07FE0) << 1) | (p3 & 0x001F001F);
    }
    EmuVideo((const uint16_t *)NesScreen, NES_DISP_WIDTH, NES_DISP_WIDTH, NES_LINES);
}

void InfoNES_PadState(DWORD *pdwPad1, DWORD *pdwPad2, DWORD *pdwSystem)
{
    *pdwPad1 = NesPad;
    *pdwPad2 = 0;
    /* Back to NesFrame: the frame is over */
    *pdwSystem = PAD_SYS_QUIT;
}

void *InfoNES_MemoryCopy(void *dest, const void *src, int count)
{
    return memcpy(dest, src, count);
}

void *InfoNES_MemorySet(void *dest, int c, int count)
{
    return memset(dest, c, count);
}

void InfoNES_DebugPrint(char *pszMsg)
{
}

void InfoNES_Wait()
{
}

void InfoNES_SoundInit(void)
{
}

int InfoNES_SoundOpen(int samples_per_sync, int sample_rate)
{
    NesLastIn = NesLastOut = 0;
    return 1;
}

void InfoNES_SoundClose(void)
{
}

/* At the vertical blanking: the sound of the frame */
void InfoNES_SoundOutput(int samples, BYTE *wave1, BYTE *wave2, BYTE *wave3,
                         BYTE *wave4, BYTE *wave5)
{
    int i;

    if (samples > NES_MAX_SAMPLES)
        samples = NES_MAX_SAMPLES;
    for (i = 0; i < samples; i++)
    {
        /* Pulses and triangle 0-255 (17 a step), the noise 0-15, the
           DPCM 0-127; the weights of the APU's linear mix (pulse 0.00752,
           triangle 0.00851, noise 0.00494, DPCM 0.00335 a step) */
        int32_t In = (wave1[i] + wave2[i]) * 20 + wave3[i] * 22 +
                     wave4[i] * 220 + wave5[i] * 150;
        int32_t Out = In - NesLastIn + ((NesLastOut * 255) >> 8);

        NesLastIn = In;
        NesLastOut = Out;
        if (Out > 32767)
            Out = 32767;
        else if (Out < -32768)
            Out = -32768;
        NesSamples[2 * i] = NesSamples[2 * i + 1] = (int16_t)Out;
    }
    EmuAudio(NesSamples, samples);
}

void InfoNES_MessageBox(char *pszMsg, ...)
{
    char Text[256];
    va_list Args;

    va_start(Args, pszMsg);
    vsnprintf(Text, sizeof(Text), pszMsg, Args);
    va_end(Args);
    Text[sizeof(Text) - 1] = 0;
    EmuSetError(Text);
}

/* THE CORE ******************************************************************/

static void NesSaveSram(void)
{
    FILE *File;

    if (!ROM_SRAM || !NesSavePath[0])
        return;
    File = fopen(NesSavePath, "wb");
    if (File)
    {
        fwrite(SRAM, SRAM_SIZE, 1, File);
        fclose(File);
    }
}

static int NesLoad(const char *Path)
{
    FILE *File;
    char *Dot;

    if (!NesInitialized)
    {
        InfoNES_Init();
        NesInitialized = 1;
    }
    if (InfoNES_Load(Path) < 0)
    {
        InfoNES_ReleaseRom();
        return 0;
    }

    /* <game>.sav: the battery RAM */
    snprintf(NesSavePath, sizeof(NesSavePath) - 4, "%s", Path);
    Dot = strrchr(NesSavePath, '.');
    if (Dot && !strchr(Dot, '\\'))
        *Dot = 0;
    strcat(NesSavePath, ".sav");
    if (ROM_SRAM)
    {
        File = fopen(NesSavePath, "rb");
        if (File)
        {
            fread(SRAM, SRAM_SIZE, 1, File);
            fclose(File);
        }
    }
    return 1;
}

static void NesUnload(void)
{
    NesSaveSram();
    InfoNES_Fin();
}

static void NesReset(void)
{
    NesSaveSram();
    InfoNES_Reset();
}

static void NesFrame(uint32_t Buttons, int Skip)
{
    /* The pad's shift register: A, B, Select, Start, up, down, left, right */
    NesPad = ((Buttons & EMU_A) ? 0x01 : 0) | ((Buttons & EMU_B) ? 0x02 : 0) |
             ((Buttons & EMU_SELECT) ? 0x04 : 0) | ((Buttons & EMU_START) ? 0x08 : 0) |
             ((Buttons & EMU_UP) ? 0x10 : 0) | ((Buttons & EMU_DOWN) ? 0x20 : 0) |
             ((Buttons & EMU_LEFT) ? 0x40 : 0) | ((Buttons & EMU_RIGHT) ? 0x80 : 0);
    /* The lines of this frame are drawn when FrameCnt is 0 (InfoNES_HSync
       moves it on at the vertical blanking, where the frame ends) */
    FrameSkip = 1;
    FrameCnt = Skip ? 1 : 0;
    InfoNES_Cycle();
}

static uint32_t NesFrameRate(void)
{
    return 60099;
}

extern "C" const EMU_CORE EmuCore =
{
    "InfoNES",
    "NES games (*.nes)\0*.nes\0All files (*.*)\0*.*\0",
    "InfoNES (snapshot 372e343): the Nintendo Entertainment System and the Famicom.\n"
    "By Jay's Factory and the InfoNES Project, based on pNesX "
    "(github.com/jay-kumogata/InfoNES), under the Apache License 2.0.\n\n"
    "On the Dreamcast through the ReactOS emulators' front end.",
    "NES: A is A, B is B, Start is Start, Select is Select.",
    NesLoad,
    NesUnload,
    NesReset,
    NesFrame,
    NesFrameRate,
};
