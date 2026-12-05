/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     PowerVR2 (Holly) display setup: 640x480, 32 bits per pixel
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Timing values and register sequence follow KallistiOS
 * (kernel/arch/dreamcast/hardware/video.c, BSD licensed):
 * modes DM_640x480_VGA and DM_640x480_NTSC_IL.
 */

#include "dcldr.h"

#define DC_VIDEO_WIDTH  640
#define DC_VIDEO_HEIGHT 480
#define DC_VIDEO_BPP    4

typedef struct _DC_VIDEO_TIMING
{
    uint16_t Scanlines;
    uint16_t Clocks;
    uint16_t BitmapX;
    uint16_t BitmapY;
    uint16_t ScanInt1;
    uint16_t ScanInt2;
    uint16_t BorderX1;
    uint16_t BorderX2;
    uint16_t BorderY1;
    uint16_t BorderY2;
} DC_VIDEO_TIMING;

/* 640x480 progressive, 31 kHz (VGA box) */
static const DC_VIDEO_TIMING DcTimingVga =
{
    524, 857, 172, 40, 21, 260, 126, 837, 36, 516
};

/* 640x480 interlaced, 60 Hz (RGB/SCART, composite, S-Video) */
static const DC_VIDEO_TIMING DcTimingNtscInterlaced =
{
    524, 857, 164, 18, 21, 260, 126, 837, 36, 516
};

int DcVideoDetectCable(void)
{
    uint32_t Control;

    /* Port A bits 8 and 9 are inputs carrying the cable type */
    Control = DcRead32(SH4_REG_BSC_PCTRA);
    DcWrite32(SH4_REG_BSC_PCTRA, (Control & 0xFFF0FFFF) | 0x000A0000);

    return (DcRead16(SH4_REG_BSC_PDTRA) >> 8) & 3;
}

const char *DcVideoCableName(int Cable)
{
    switch (Cable)
    {
        case DC_CABLE_VGA:       return "VGA";
        case DC_CABLE_RGB:       return "RGB";
        case DC_CABLE_COMPOSITE: return "Composite/S-Video";
        default:                 return "none";
    }
}

static void DcVideoEnable(int Enable)
{
    if (Enable)
    {
        DcPvrWrite(PVR_VIDEO_CFG, DcPvrRead(PVR_VIDEO_CFG) & ~PVR_VIDEO_CFG_BLANK);
        DcPvrWrite(PVR_FB_CFG_1, DcPvrRead(PVR_FB_CFG_1) | PVR_FB_CFG_1_ENABLE);
    }
    else
    {
        DcPvrWrite(PVR_VIDEO_CFG, DcPvrRead(PVR_VIDEO_CFG) | PVR_VIDEO_CFG_BLANK);
        DcPvrWrite(PVR_FB_CFG_1, DcPvrRead(PVR_FB_CFG_1) & ~PVR_FB_CFG_1_ENABLE);
    }
}

void DcVideoInit(DC_VIDEO_MODE *Mode)
{
    const DC_VIDEO_TIMING *Timing;
    uint32_t Pitch = DC_VIDEO_WIDTH * DC_VIDEO_BPP;
    uint32_t Value;
    uint32_t i;
    int Cable;
    int Interlaced;

    Cable = DcVideoDetectCable();
    Interlaced = (Cable != DC_CABLE_VGA);
    Timing = Interlaced ? &DcTimingNtscInterlaced : &DcTimingVga;

    /* Blank the display while it is reprogrammed */
    DcVideoEnable(0);
    DcPvrWrite(PVR_BORDER_COLOR, 0);

    /* Pixel format; the VGA box needs the 27 MHz pixel clock */
    Value = PVR_FB_DEPTH_RGB0888 << PVR_FB_CFG_1_DEPTH_SHIFT;
    if (!Interlaced)
        Value |= PVR_FB_CFG_1_VCLK_DIV1;
    DcPvrWrite(PVR_FB_CFG_1, Value);
    DcPvrWrite(PVR_FB_CFG_2, PVR_RENDER_XRGB8888);

    /* Line stride, in units of 8 bytes */
    DcPvrWrite(PVR_RENDER_MODULO, Pitch / 8);

    /* Displayed size: line length in 32-bit words, line count and the
       modulo between lines. In interlaced mode each field skips one line. */
    Value = (Pitch / 4) - 1;
    if (Interlaced)
        Value |= (((Pitch / 4) + 1) << 20) | (((DC_VIDEO_HEIGHT / 2) - 1) << 10);
    else
        Value |= (1 << 20) | ((DC_VIDEO_HEIGHT - 1) << 10);
    DcPvrWrite(PVR_FB_SIZE, Value);

    /* Vertical position interrupts (unused for now, but keep them sane) */
    if (Interlaced)
        DcPvrWrite(PVR_VPOS_IRQ, ((uint32_t)Timing->ScanInt1 << 16) | Timing->ScanInt2);
    else
        DcPvrWrite(PVR_VPOS_IRQ, ((uint32_t)Timing->ScanInt1 << 16) | ((uint32_t)Timing->ScanInt2 << 1));

    Value = PVR_IL_CFG_BASE;
    if (Interlaced)
        Value |= PVR_IL_CFG_INTERLACE | PVR_IL_CFG_NTSC;
    DcPvrWrite(PVR_IL_CFG, Value);

    DcPvrWrite(PVR_BORDER_X, ((uint32_t)Timing->BorderX1 << 16) | Timing->BorderX2);
    DcPvrWrite(PVR_BORDER_Y, ((uint32_t)Timing->BorderY1 << 16) | Timing->BorderY2);
    DcPvrWrite(PVR_SCAN_CLK, ((uint32_t)Timing->Scanlines << 16) | Timing->Clocks);
    DcPvrWrite(PVR_VIDEO_CFG, DcPvrRead(PVR_VIDEO_CFG) & ~PVR_VIDEO_CFG_PIXELDOUBLE);
    DcPvrWrite(PVR_BITMAP_X, Timing->BitmapX);
    DcPvrWrite(PVR_BITMAP_Y, ((uint32_t)Timing->BitmapY << 16) | Timing->BitmapY);

    /* The frame starts at offset 0 of video RAM; the odd field starts one
       line later */
    DcPvrWrite(PVR_FB_ADDR, 0);
    if (Interlaced)
        DcPvrWrite(PVR_FB_IL_ADDR, Pitch);

    /* Tell the video output which cable is connected */
    Value = DcRead32(DC_REG_VIDEO_OUTPUT);
    DcWrite32(DC_REG_VIDEO_OUTPUT, (Value & ~0x00000300UL) | (((uint32_t)Cable & 3) << 8));

    Mode->Width = DC_VIDEO_WIDTH;
    Mode->Height = DC_VIDEO_HEIGHT;
    Mode->BytesPerPixel = DC_VIDEO_BPP;
    Mode->Pitch = Pitch;
    Mode->FrameBufferPhys = PVR_VRAM_PHYS_BASE;
    Mode->FrameBuffer = (volatile uint32_t *)SH4_P2(PVR_VRAM_PHYS_BASE);
    Mode->Cable = Cable;
    Mode->Interlaced = Interlaced;

    /* Clear the frame before showing it */
    for (i = 0; i < (DC_VIDEO_WIDTH * DC_VIDEO_HEIGHT); i++)
        Mode->FrameBuffer[i] = 0;

    DcVideoEnable(1);
}

/* EOF */
