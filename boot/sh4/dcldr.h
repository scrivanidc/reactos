/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Dreamcast boot stub definitions
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include <sh4/dreamcast.h>
#include "dcfat.h"

#define DCLDR_VERSION_STRING "0.2 (phase 1b)"

/* MMIO helpers */
static inline uint32_t DcRead32(uintptr_t Address)
{
    return *(volatile uint32_t *)Address;
}

static inline void DcWrite32(uintptr_t Address, uint32_t Value)
{
    *(volatile uint32_t *)Address = Value;
}

static inline uint16_t DcRead16(uintptr_t Address)
{
    return *(volatile uint16_t *)Address;
}

static inline uint32_t DcPvrRead(uint32_t Offset)
{
    return DcRead32(PVR_REG(Offset));
}

static inline void DcPvrWrite(uint32_t Offset, uint32_t Value)
{
    DcWrite32(PVR_REG(Offset), Value);
}

/* Video */
typedef struct _DC_VIDEO_MODE
{
    uint32_t Width;
    uint32_t Height;
    uint32_t BytesPerPixel;
    uint32_t Pitch;             /* Bytes per scan line */
    uint32_t FrameBufferPhys;   /* Physical address of the visible frame */
    volatile uint32_t *FrameBuffer; /* Uncached (P2) view of the frame */
    int Cable;                  /* DC_CABLE_* */
    int Interlaced;
} DC_VIDEO_MODE;

int DcVideoDetectCable(void);
void DcVideoInit(DC_VIDEO_MODE *Mode);
const char *DcVideoCableName(int Cable);

/* Text console on the framebuffer */
#define DC_RGB(r, g, b) (((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))

void DcConInit(const DC_VIDEO_MODE *Mode, uint32_t Foreground, uint32_t Background);
void DcConSetColors(uint32_t Foreground, uint32_t Background);
void DcConClear(void);
void DcConPutChar(char Character);
void DcConPuts(const char *String);
void DcConSetQuiet(int Quiet);
void DcConDrawBitmap(const uint8_t *File, uint32_t X, uint32_t Y);
void DcConFillLine(uint32_t Row, uint32_t Color);
void DcConSetPosition(uint32_t Column, uint32_t Row);
uint32_t DcConColumns(void);
void DcPrintf(const char *Format, ...);
void DcVPrintf(const char *Format, va_list Args);

/* maple.c: a controller button or a key is held (the diagnostic boot) */
int DcMapleInputHeld(void);

/* The kernel's boot logo (ntoskrnl/inbv/resources/logo.bmp, logo.S) */
extern const uint8_t DcLogoBitmap[];

/* Font from boot/freeldr/freeldr/arch/vgafont.c (extracted at build time) */
#define DC_FONT_WIDTH  8
#define DC_FONT_HEIGHT 16
extern const unsigned char BitmapFont8x16[256 * DC_FONT_HEIGHT];

/* Freestanding C runtime */
void *memset(void *Destination, int Value, size_t Count);
void *memcpy(void *Destination, const void *Source, size_t Count);
void *memmove(void *Destination, const void *Source, size_t Count);
int memcmp(const void *Buffer1, const void *Buffer2, size_t Count);
size_t strlen(const char *String);

/* loader.c: the first sector of the partition the system boots from (the
   first primary one), 0 if the table has none */
uint32_t DcLdrFirstPartition(const uint8_t *MasterBootRecord);

/* loader.c: boot from the disk whose master boot record this is, read with
   Read (its first partition becomes the ARC boot device; Name is for the
   messages); call before DcLdrStartKernel. A later call replaces it. */
void DcLdrSetBootDisk(const uint8_t *MasterBootRecord, DC_FAT_READ Read, const char *Name);

/* The port of the boot SD card (DC_SD_PORT_*, sdspi.h) */
void DcLdrSetSdPort(int Port);

/* The kernel's display: the boot logo (0), or text with every debug
   message (1, the diagnostic boot) */
void DcLdrSetVerbose(int Verbose);

/* loader.c: build the LOADER_PARAMETER_BLOCK and call KiSystemStartup */
void DcLdrStartKernel(const DC_VIDEO_MODE *Mode, uint32_t MemorySize, uint32_t BootRomVbr)
    __attribute__((noreturn));

/* Entry point called by startup.S */
void DcLdrMain(void) __attribute__((noreturn));

/* Linker script and startup.S symbols (sh-elf prefixes C names with "_") */
extern char DcImageStart[] __asm__("_start");
extern char DcImageEnd[] __asm__("__image_end");

/* EOF */
