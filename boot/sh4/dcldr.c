/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Boot stub main: hardware takeover and the boot screen
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Bring the machine to a known state, set up the 640x480x32 framebuffer,
 * find the SD card and the G1 ATA disk, pick the one the system boots from
 * (the G1 disk when it holds \ReactOS, else the card) and hand off to
 * KiSystemStartup (loader.c). A plain
 * boot shows a clean screen (the boot logo, the version, the memory and
 * the card) and the kernel shows its logo and progress bar; with a
 * controller button or a key held at power-on, the stub shows its
 * hardware report and the kernel its text console, as during bring-up.
 */

#include "dcldr.h"
#include "sdspi.h"
#include "g1bus.h"
#include <buildno.h>

#define COLOR_TEXT      DC_RGB(0xC0, 0xC0, 0xC0)
#define COLOR_LABEL     DC_RGB(0x80, 0xC0, 0xFF)
#define COLOR_VALUE     DC_RGB(0xFF, 0xFF, 0xFF)
#define COLOR_OK        DC_RGB(0x60, 0xE0, 0x60)
#define COLOR_BACK      DC_RGB(0x00, 0x00, 0x00)
#define COLOR_BAR       DC_RGB(0x00, 0x30, 0x80)
#define COLOR_DIM       DC_RGB(0x70, 0x70, 0x70)

/* Where the kernel draws its boot logo (bootanim.c: centered, 34 pixels
   up), so that the stub's logo is in the same place */
#define LOGO_X          225
#define LOGO_Y          94

/* What the SD card setup found, for the clean screen */
static int DcSdFound;
static int DcSdOnScif;
static uint32_t DcSdMegabytes;

static void DcLabel(const char *Label);

/* What the G1 bus probe found */
static DC_G1_DISK DcG1Disk;
static int DcG1DiskFound;
static int DcBootFromG1;
static uint32_t DcG1DiskGigabytes;
static uint8_t DcG1CheckBefore, DcG1CheckAfter, DcG1BusStatus;

/* g1bus.c's delay: about a microsecond per 50 loops at 200 MHz (at least
   that much; only timeouts depend on it) */
void DcG1Delay(unsigned Microseconds)
{
    volatile unsigned Count = Microseconds * 50;

    while (Count--)
        ;
}

/*
 * The G1 ATA disk for dcfat.c (the stub reads it by programmed I/O)
 */
static int DcG1StubRead(uint32_t Sector, unsigned Count, void *Buffer)
{
    return DcG1DiskReadPio(&DcG1Disk, Sector, Count, Buffer);
}

/*
 * The disk on the G1 ATA mod, by programmed I/O: its identity, whether it
 * can do multiword DMA mode 2 (the kernel driver uses it only then) and
 * its partition table. When its first partition holds the system
 * (\ReactOS\System32\Config\SYSTEM, or SYSTEM.ALT), it becomes the boot
 * disk, before the SD card: a card then is just another disk.
 */
static void DcReportG1Disk(void)
{
    static uint8_t Mbr[512] __attribute__((aligned(4)));
    DC_G1_DISK *Disk = &DcG1Disk;
    DC_FAT_FILE File;
    uint32_t Start;
    unsigned i;

    uint8_t Device;

    DcG1DiskFound = 0;
    DcG1Init();
    DcG1BusState(&DcG1CheckBefore, &DcG1CheckAfter, &DcG1BusStatus, &Device);

    DcLabel("G1 bus");
    DcPrintf("boot ROM check %u -> %u (3: passed), status %02x, device %02x\n",
             DcG1CheckBefore, DcG1CheckAfter, DcG1BusStatus, Device);

    DcLabel("G1 ATA disk");
    if (DcG1DiskProbe(Disk) != 0)
    {
        DcPrintf("%s\n", DcG1Status());
        return;
    }
    DcG1DiskFound = 1;
    DcG1DiskGigabytes = (uint32_t)(Disk->Sectors / (2 * 1024 * 1024));
    DcPrintf("%s, %u MB, %s LBA, %s\n", Disk->Model, (unsigned)(Disk->Sectors / 2048),
             Disk->Lba48 ? "48-bit" : "28-bit",
             Disk->DmaCapable ? "multiword DMA 2" : "no multiword DMA 2 (not used)");

    DcLabel("G1 ATA sector 0");
    if (DcG1DiskReadPio(Disk, 0, 1, Mbr) != 0)
    {
        DcPrintf("%s (status %02x, error %02x)\n", DcG1Status(), DcG1LastStatus(), DcG1LastError());
        return;
    }
    DcPrintf("signature %02x%02x%02x%02x, boot mark %02x%02x\n",
             Mbr[443], Mbr[442], Mbr[441], Mbr[440], Mbr[510], Mbr[511]);
    if (Mbr[510] != 0x55 || Mbr[511] != 0xAA)
        return;

    for (i = 0; i < 4; i++)
    {
        const uint8_t *Entry = &Mbr[446 + i * 16];
        uint32_t Start = Entry[8] | (Entry[9] << 8) | (Entry[10] << 16) | ((uint32_t)Entry[11] << 24);
        uint32_t Count = Entry[12] | (Entry[13] << 8) | (Entry[14] << 16) | ((uint32_t)Entry[15] << 24);

        if (!Entry[4])
            continue;
        DcLabel("G1 ATA partition");
        DcPrintf("%u: type %02x, start %u, %u MB\n", i + 1, Entry[4], Start, Count / 2048);
    }

    DcLabel("G1 ATA system");
    if (!Disk->DmaCapable)
    {
        DcPrintf("not looked for (the kernel needs multiword DMA 2)\n");
        return;
    }
    Start = DcLdrFirstPartition(Mbr);
    if (!Start)
    {
        DcPrintf("no partition to boot from\n");
        return;
    }
    if (DcFatMount(DcG1StubRead, Start) != 0)
    {
        DcPrintf("first partition: %s\n", DcFatError());
        return;
    }
    if (DcFatOpen("ReactOS\\System32\\Config\\SYSTEM", &File) != 0 &&
        DcFatOpen("ReactOS\\System32\\Config\\SYSTEM.ALT", &File) != 0)
    {
        DcPrintf("none (ReactOS\\System32\\Config\\SYSTEM: %s)\n", DcFatError());
        return;
    }
    DcPrintf("ReactOS on the first partition: the system boots from this disk\n");
    DcLdrSetBootDisk(Mbr, DcG1StubRead, "G1 ATA disk");
    DcBootFromG1 = 1;
}

static uint32_t DcReadSr(void)
{
    uint32_t Value;
    __asm__ __volatile__("stc sr, %0" : "=r" (Value));
    return Value;
}

static uint32_t DcReadVbr(void)
{
    uint32_t Value;
    __asm__ __volatile__("stc vbr, %0" : "=r" (Value));
    return Value;
}

static uint32_t DcReadFpscr(void)
{
    uint32_t Value;
    __asm__ __volatile__("sts fpscr, %0" : "=r" (Value));
    return Value;
}

static uint32_t DcReadSp(void)
{
    uint32_t Value;
    __asm__ __volatile__("mov r15, %0" : "=r" (Value));
    return Value;
}

/* Mask and acknowledge every Holly ASIC interrupt source */
static void DcAsicQuiesce(void)
{
    static const uintptr_t MaskRegisters[] =
    {
        ASIC_IRQD_A, ASIC_IRQD_B, ASIC_IRQD_C,
        ASIC_IRQB_A, ASIC_IRQB_B, ASIC_IRQB_C,
        ASIC_IRQ9_A, ASIC_IRQ9_B, ASIC_IRQ9_C,
    };
    size_t i;

    for (i = 0; i < sizeof(MaskRegisters) / sizeof(MaskRegisters[0]); i++)
        DcWrite32(MaskRegisters[i], 0);

    DcWrite32(ASIC_ACK_A, 0xFFFFFFFF);
    DcWrite32(ASIC_ACK_B, 0xFFFFFFFF);
    DcWrite32(ASIC_ACK_C, 0xFFFFFFFF);
}

/* Stop the watchdog in case a previous program left it running */
static void DcWatchdogDisable(void)
{
    uint8_t Control = *(volatile uint8_t *)SH4_REG_WDT_WTCSR;

    *(volatile uint16_t *)SH4_REG_WDT_WTCSR =
        SH4_WDT_WTCSR_PASSWORD | (Control & (uint8_t)~SH4_WDT_WTCSR_TME);
    *(volatile uint16_t *)SH4_REG_WDT_WTCNT = SH4_WDT_WTCNT_PASSWORD;
}

/*
 * Retail units have 16 MB, mirrored at 0x0D000000; some development units
 * have 32 MB. Probe through the uncached P2 alias, far away from the stub
 * image and from the stack, and restore what was there.
 */
static uint32_t DcDetectMemorySize(void)
{
    volatile uint32_t *Low = (volatile uint32_t *)SH4_P2(DC_RAM_PHYS_BASE + 0x00400000);
    volatile uint32_t *High = (volatile uint32_t *)SH4_P2(DC_RAM_PHYS_BASE + DC_RAM_SIZE_RETAIL + 0x00400000);
    uint32_t SavedLow = *Low;
    uint32_t SavedHigh = *High;
    uint32_t Size;

    *Low = 0x5A5AA5A5;
    *High = 0x12345678;
    Size = (*Low == 0x12345678) ? DC_RAM_SIZE_RETAIL : DC_RAM_SIZE_DEVKIT;

    *High = SavedHigh;
    *Low = SavedLow;
    return Size;
}

static void DcLabel(const char *Label)
{
    DcConSetColors(COLOR_LABEL, COLOR_BACK);
    DcPrintf("  %18s : ", Label);
    DcConSetColors(COLOR_VALUE, COLOR_BACK);
}

/*
 * How fast the card reads on its port with the stub's transfers (no DMA):
 * 64 KB from sector 0, 8 sectors per command, timed with TMU2 at Pphi/4
 * (12.5 MHz; the HAL owns TMU0 and TMU1, TMU2 is stopped again after).
 * On screen, since a card on the SCIF leaves no serial output.
 */
static void DcReportSdSpeed(void)
{
    static uint8_t Buffer[8 * 512] __attribute__((aligned(4)));
    volatile uint8_t *Tstr = (volatile uint8_t *)SH4_REG_TMU_TSTR;
    uint32_t Ticks, Microseconds;
    unsigned Sector, Failures = 0;

    *Tstr &= (uint8_t)~0x04;
    *(volatile uint16_t *)SH4_REG_TMU_TCR2 = 0;     /* Pphi/4, no interrupt */
    *(volatile uint32_t *)SH4_REG_TMU_TCOR2 = 0xFFFFFFFF;
    *(volatile uint32_t *)SH4_REG_TMU_TCNT2 = 0xFFFFFFFF;
    *Tstr |= 0x04;

    for (Sector = 0; Sector < 128; Sector += 8)
    {
        if (DcSdReadBlocks(Sector, 8, Buffer) != 0)
            Failures++;
    }

    Ticks = 0xFFFFFFFF - DcRead32(SH4_REG_TMU_TCNT2);
    *Tstr &= (uint8_t)~0x04;

    Microseconds = Ticks / 12 - Ticks / 300;        /* Ticks / 12.5 */
    if (Microseconds == 0)
        Microseconds = 1;

    DcLabel("SD read speed");
    DcPrintf("%u KB/s (64 KB in %u ms, 8 sectors per command",
             (unsigned)((64u * 1000000u) / Microseconds), Microseconds / 1000);
    if (Failures)
        DcPrintf(", %u failed", Failures);
    DcPrintf(")\n");
}

/* The SD card: on the serial port (SCIF) if a card answers there, else on
   the SCI (the order DOSBox DC uses). Report it and, if it holds an MBR
   partition table, make it the boot disk. A card on the SCIF takes the
   serial port: the kernel then sends no debug output there. */
static void DcReportSdCard(int SpeedTest)
{
    static uint8_t Mbr[512] __attribute__((aligned(4)));
    uint32_t Sectors;
    unsigned i;

    DcSdFound = 0;
    DcSdMegabytes = 0;

    DcSdSelectPort(DC_SD_PORT_SCIF);
    if (DcSdInit() == 0)
    {
        DcLabel("SD card (SCIF)");
    }
    else
    {
        DcSdSelectPort(DC_SD_PORT_SCI);
        DcLabel("SD card (SCI)");
        if (DcSdInit() != 0)
        {
            DcPrintf("%s (none on SCIF either)\n", DcSdStatus());
            return;
        }
    }
    DcLdrSetSdPort(DcSdGetPort());
    DcSdFound = 1;
    DcSdOnScif = (DcSdGetPort() == DC_SD_PORT_SCIF);
    DcPrintf("%s", DcSdStatus());
    if (DcSdReadCapacity(&Sectors) == 0)
    {
        DcSdMegabytes = Sectors / 2048;
        DcPrintf(", %u MB", DcSdMegabytes);
    }
    DcPrintf("\n");

    DcLabel("SD sector 0");
    if (DcSdReadBlock(0, Mbr) != 0)
    {
        DcPrintf("%s\n", DcSdStatus());
        return;
    }
    DcPrintf("signature %02x%02x%02x%02x, boot mark %02x%02x\n",
             Mbr[443], Mbr[442], Mbr[441], Mbr[440], Mbr[510], Mbr[511]);

    for (i = 0; i < 4; i++)
    {
        const uint8_t *Entry = &Mbr[446 + i * 16];
        uint32_t Start = Entry[8] | (Entry[9] << 8) | (Entry[10] << 16) | ((uint32_t)Entry[11] << 24);
        uint32_t Count = Entry[12] | (Entry[13] << 8) | (Entry[14] << 16) | ((uint32_t)Entry[15] << 24);

        if (!Entry[4])
            continue;
        DcLabel("SD partition");
        DcPrintf("%u: type %02x, start %u, %u MB\n", i + 1, Entry[4], Start, Count / 2048);
    }

    if (SpeedTest)
        DcReportSdSpeed();

    if (Mbr[510] == 0x55 && Mbr[511] == 0xAA)
        DcLdrSetBootDisk(Mbr, DcSdReadBlocks, "SD card");
}

/*
 * Keep the report on screen for a while: the kernel's boot video takes the
 * framebuffer over right away. TMU2 counts down at Pphi/1024 (50 MHz / 1024);
 * the HAL owns TMU0 and TMU1, and TMU2 is stopped again before returning.
 */
#define DC_TMU2_HZ          48828
#define DC_REPORT_HOLD_SEC  10
#define DC_CLEAN_HOLD_SEC   5

static void DcSlowTimerStart(void)
{
    volatile uint8_t *Tstr = (volatile uint8_t *)SH4_REG_TMU_TSTR;

    *Tstr &= (uint8_t)~0x04;
    *(volatile uint16_t *)SH4_REG_TMU_TCR2 = 4; /* Pphi/1024, no interrupt */
    *(volatile uint32_t *)SH4_REG_TMU_TCOR2 = 0xFFFFFFFF;
    *(volatile uint32_t *)SH4_REG_TMU_TCNT2 = 0xFFFFFFFF;
    *Tstr |= 0x04;
}

/* Ticks of DC_TMU2_HZ since DcSlowTimerStart */
static uint32_t DcSlowTimerTicks(void)
{
    return 0xFFFFFFFF - DcRead32(SH4_REG_TMU_TCNT2);
}

static void DcSlowTimerStop(void)
{
    *(volatile uint8_t *)SH4_REG_TMU_TSTR &= (uint8_t)~0x04;
}

static void DcHoldScreen(unsigned Seconds)
{
    unsigned Left;

    DcSlowTimerStart();
    DcConPuts("\n  Holding this screen:");
    for (Left = Seconds; Left > 0; Left--)
    {
        DcPrintf(" %u", Left);
        while (DcSlowTimerTicks() < (Seconds - Left + 1) * DC_TMU2_HZ)
            ;
    }
    DcConPuts("\n");
    DcSlowTimerStop();
}

static void DcHeader(void)
{
    DcConFillLine(0, COLOR_BAR);
    DcConSetPosition(1, 0);
    DcConSetColors(COLOR_VALUE, COLOR_BAR);
    DcConPuts("ReactOS for Sega Dreamcast (SH-4) - boot stub " DCLDR_VERSION_STRING);
    DcConSetPosition(0, 2);
    DcConSetColors(COLOR_TEXT, COLOR_BACK);
}

/* Text building for the clean screen */
static char *DcAppend(char *End, const char *Text)
{
    while (*Text)
        *End++ = *Text++;
    *End = 0;
    return End;
}

static char *DcAppendNumber(char *End, uint32_t Value)
{
    char Digits[10];
    unsigned Count = 0;

    do
    {
        Digits[Count++] = (char)('0' + Value % 10);
        Value /= 10;
    } while (Value);
    while (Count)
        *End++ = Digits[--Count];
    *End = 0;
    return End;
}

static void DcCenter(uint32_t Row, uint32_t Color, const char *Text)
{
    uint32_t Length = (uint32_t)strlen(Text);
    uint32_t Columns = DcConColumns();

    DcConSetColors(Color, COLOR_BACK);
    DcConSetPosition((Length < Columns) ? (Columns - Length) / 2 : 0, Row);
    DcConPuts(Text);
}

/* The clean screen: the logo where the kernel will draw it, then what
   is booting, on what */
static void DcCleanScreen(uint32_t MemorySize)
{
    DcConSetColors(COLOR_TEXT, COLOR_BACK);
    DcConClear();
    DcConDrawBitmap(DcLogoBitmap, LOGO_X, LOGO_Y);
    DcCenter(21, COLOR_VALUE, "ReactOS for Sega Dreamcast");
    DcCenter(22, COLOR_DIM, "Version " KERNEL_VERSION_STR ", build " KERNEL_VERSION_BUILD_STR);
    (void)MemorySize;
    DcCenter(28, COLOR_DIM, "Diagnostic boot: press a controller button or a key now");
}

/* The clean screen stays up for DC_CLEAN_HOLD_SEC from when it was drawn,
   counting down; a button or a key pressed meanwhile asks for the
   diagnostic boot */
static int DcCleanScreenHold(void)
{
    char Line[32];
    unsigned Shown = 0;
    uint32_t Elapsed;

    for (;;)
    {
        Elapsed = DcSlowTimerTicks();
        if (Elapsed >= DC_CLEAN_HOLD_SEC * DC_TMU2_HZ)
            break;
        if (DC_CLEAN_HOLD_SEC - Elapsed / DC_TMU2_HZ != Shown)
        {
            Shown = DC_CLEAN_HOLD_SEC - Elapsed / DC_TMU2_HZ;
            DcAppendNumber(DcAppend(Line, "Starting in "), Shown);
            DcCenter(26, COLOR_OK, Line);
        }
        if (DcMapleInputHeld())
            return 1;
    }
    return 0;
}

static void DcCleanScreenSdLine(uint32_t MemorySize)
{
    char Line[96];
    char *End = Line;

    End = DcAppendNumber(End, MemorySize >> 20);
    End = DcAppend(End, " MB of RAM, ");
    if (!DcSdFound)
    {
        End = DcAppend(End, "no SD card");
    }
    else
    {
        End = DcAppend(End, DcSdOnScif ? "SD card on the SCIF, " : "SD card on the SCI, ");
        End = DcAppendNumber(End, DcSdMegabytes);
        End = DcAppend(End, " MB");
    }
    if (DcG1DiskFound)
    {
        End = DcAppend(End, ", G1 ATA disk, ");
        End = DcAppendNumber(End, DcG1DiskGigabytes);
        DcAppend(End, " GB");
    }
    else
    {
        /* Why not, in short: the bus check states and the status */
        static const char Hex[] = "0123456789abcdef";
        char Status[3] = { Hex[DcG1BusStatus >> 4], Hex[DcG1BusStatus & 15], 0 };

        End = DcAppend(End, ", no G1 disk (bus ");
        End = DcAppendNumber(End, DcG1CheckBefore);
        End = DcAppend(End, ">");
        End = DcAppendNumber(End, DcG1CheckAfter);
        End = DcAppend(End, ", st ");
        End = DcAppend(End, Status);
        DcAppend(End, ")");
    }
    DcCenter(24, COLOR_LABEL, Line);

    if (DcBootFromG1)
        DcCenter(25, COLOR_LABEL, "System on the G1 ATA disk");
    else if (DcSdFound)
        DcCenter(25, COLOR_LABEL, "System on the SD card");
}

/* The bring-up screen: the hardware report, the card and its speed, held
   for a while (the kernel's text console takes the screen over next) */
static void DcDiagnosticScreen(const DC_VIDEO_MODE *Mode, uint32_t Sr, uint32_t MemorySize)
{
    DcConSetQuiet(0);
    DcConSetColors(COLOR_TEXT, COLOR_BACK);
    DcConClear();
    DcHeader();

    DcConPuts("Hardware report\n\n");

    DcLabel("Build");
    DcPrintf("%s %s\n", __DATE__, __TIME__);

    DcLabel("Video");
    DcPrintf("%ux%u, %u bpp, %s, %s\n", Mode->Width, Mode->Height, Mode->BytesPerPixel * 8,
             Mode->Interlaced ? "interlaced" : "progressive", DcVideoCableName(Mode->Cable));

    DcLabel("Framebuffer");
    DcPrintf("phys %08x, pitch %u bytes\n", Mode->FrameBufferPhys, Mode->Pitch);

    DcLabel("Holly ID / rev");
    DcPrintf("%08x / %08x\n", DcPvrRead(PVR_ID), DcPvrRead(PVR_REVISION));

    DcLabel("Main memory");
    DcPrintf("%u MB at phys %08x\n", MemorySize >> 20, DC_RAM_PHYS_BASE);

    DcLabel("Stub image");
    DcPrintf("%p - %p\n", (void *)DcImageStart, (void *)DcImageEnd);

    DcLabel("Stack pointer");
    DcPrintf("%08x\n", DcReadSp());

    DcLabel("SR");
    DcPrintf("%08x (MD=%u RB=%u BL=%u FD=%u IMASK=%u)\n", Sr,
             (Sr & SH4_SR_MD) ? 1 : 0, (Sr & SH4_SR_RB) ? 1 : 0,
             (Sr & SH4_SR_BL) ? 1 : 0, (Sr & SH4_SR_FD) ? 1 : 0,
             (Sr & SH4_SR_IMASK) >> SH4_SR_IMASK_SHIFT);

    DcLabel("VBR (boot ROM)");
    DcPrintf("%08x\n", DcReadVbr());

    DcLabel("FPSCR");
    DcPrintf("%08x\n", DcReadFpscr());

    DcLabel("CCR (caches)");
    {
        uint32_t Ccr = DcRead32(SH4_REG_CCR);
        DcPrintf("%08x (I-cache %s, O-cache %s, P1 %s)\n", Ccr,
                 (Ccr & SH4_CCR_ICE) ? "on" : "off",
                 (Ccr & SH4_CCR_OCE) ? "on" : "off",
                 (Ccr & SH4_CCR_CB) ? "copy-back" : "write-through");
    }

    DcLabel("MMUCR");
    DcPrintf("%08x\n", DcRead32(SH4_REG_MMUCR));

    DcReportSdCard(1);
    DcReportG1Disk();
    DcHoldScreen(DC_REPORT_HOLD_SEC);

    DcConPuts("\n");
    DcConSetColors(COLOR_OK, COLOR_BACK);
    DcConPuts("  Starting ntoskrnl (KiSystemStartup)...\n");
    DcConSetColors(COLOR_TEXT, COLOR_BACK);
}

void DcLdrMain(void)
{
    DC_VIDEO_MODE Mode;
    uint32_t Sr, MemorySize;
    int Verbose;

    DcWatchdogDisable();
    DcAsicQuiesce();
    DcVideoInit(&Mode);
    DcConInit(&Mode, COLOR_TEXT, COLOR_BACK);

    Sr = DcReadSr();
    MemorySize = DcDetectMemorySize();

    /* A button or a key held at power-on, or pressed while the clean
       screen is up */
    Verbose = DcMapleInputHeld();
    if (!Verbose)
    {
        DcCleanScreen(MemorySize);
        DcSlowTimerStart();
        DcConSetQuiet(1);
        DcReportSdCard(0);
        DcReportG1Disk();
        DcConSetQuiet(0);
        DcCleanScreenSdLine(MemorySize);
        Verbose = DcCleanScreenHold();
        DcSlowTimerStop();
    }

    if (Verbose)
    {
        DcDiagnosticScreen(&Mode, Sr, MemorySize);
    }
    else
    {
        DcCenter(26, COLOR_OK, "  Loading...  ");
        DcConSetQuiet(1);
    }

    /* Describe the machine to the kernel and jump to it; never returns */
    DcLdrSetVerbose(Verbose);
    DcLdrStartKernel(&Mode, MemorySize, DcReadVbr());

    /* Interrupts stay masked: sleep until reset */
    for (;;)
        __asm__ __volatile__("sleep");
}

/* EOF */
