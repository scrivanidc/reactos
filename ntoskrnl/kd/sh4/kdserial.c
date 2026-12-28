/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Kernel debugger serial transport on the SH-4 SCIF
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The Dreamcast has one usable serial port, the SCIF (the SCI pins drive
 * the SD card adapter). The port number is ignored; the address stored in
 * the port information is the SCIF register base.
 */

#include <ntoskrnl.h>
#include <sh4/dreamcast.h>
#define NDEBUG
#include <debug.h>

/* The SCIF divides Pphi (50 MHz) by 32 * (SCBRR2 + 1): 115200 baud comes
   out 4.3% off (120192), which USB serial adapters (FT232R) do not
   receive; 57600 is 0.5% off (57870). The log goes at 223214 (SCBRR2 = 6,
   exact): 781250 (SCBRR2 = 1, the rate dcload-serial loads the kernel at)
   garbled the log on the way to the PC; every byte of it keeps the
   processor waiting (polled output), 3.9 times shorter than at 57600. */
#define SCIF_DEFAULT_BAUD_RATE  223214

/* SCFSR2 bits */
#define SCFSR2_ER               0x0080
#define SCFSR2_TDFE             0x0020
#define SCFSR2_BRK              0x0010
#define SCFSR2_FER              0x0008
#define SCFSR2_PER              0x0004
#define SCFSR2_RDF              0x0002
#define SCFSR2_DR               0x0001

/* SCLSR2 bits */
#define SCLSR2_ORER             0x0001

/* SCFDR2: number of bytes in the receive FIFO */
#define SCFDR2_RX_COUNT_MASK    0x001F

static
VOID
KdpScifDelay(VOID)
{
    volatile ULONG i;

    /* At least one bit time after a bit rate change */
    for (i = 0; i < 100000; i++)
        ;
}

BOOLEAN
NTAPI
KdPortInitializeEx(
    IN PCPPORT PortInformation,
    IN ULONG ComPortNumber)
{
    ULONG BaudRate, i;

    UNREFERENCED_PARAMETER(ComPortNumber);

    BaudRate = PortInformation->BaudRate;
    if (BaudRate == 0)
        BaudRate = SCIF_DEFAULT_BAUD_RATE;

    /* Let earlier output (the kernel's early messages) leave the transmit
       FIFO before it gets reset */
    for (i = 0; i < 1000000; i++)
    {
        if (READ_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCFSR2) & SH4_SCIF_SCFSR2_TEND)
            break;
    }

    /* 8N1, no flow control, FIFOs reset then enabled (as in the boot stub) */
    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCSCR2, 0);
    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCFCR2, 0x06);
    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCSMR2, 0);
    /* Nearest divisor */
    WRITE_REGISTER_UCHAR((PUCHAR)SH4_REG_SCIF_SCBRR2,
                         (UCHAR)(((SH4_PERIPHERAL_CLOCK + 16 * BaudRate) / (32 * BaudRate)) - 1));
    KdpScifDelay();

    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCFCR2, 0x40);
    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCSPTR2, 0);
    (VOID)READ_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCFSR2);
    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCFSR2, 0x60);
    (VOID)READ_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCLSR2);
    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCLSR2, 0);
    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCSCR2,
                          SH4_SCIF_SCSCR2_TE | SH4_SCIF_SCSCR2_RE);
    KdpScifDelay();

    PortInformation->Address = (PUCHAR)SH4_REG_SCIF_SCSMR2;
    PortInformation->BaudRate = BaudRate;
    return TRUE;
}

BOOLEAN
NTAPI
KdPortGetByteEx(
    IN PCPPORT PortInformation,
    OUT PUCHAR ByteReceived)
{
    USHORT Status;

    UNREFERENCED_PARAMETER(PortInformation);

    /* Drop an overrun and any framing/parity error */
    if (READ_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCLSR2) & SCLSR2_ORER)
        WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCLSR2, 0);

    Status = READ_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCFSR2);
    if (Status & (SCFSR2_ER | SCFSR2_BRK | SCFSR2_FER | SCFSR2_PER))
    {
        WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCFSR2,
                              Status & ~(SCFSR2_ER | SCFSR2_BRK | SCFSR2_FER | SCFSR2_PER));
    }

    if (!(READ_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCFDR2) & SCFDR2_RX_COUNT_MASK))
        return FALSE;

    *ByteReceived = READ_REGISTER_UCHAR((PUCHAR)SH4_REG_SCIF_SCFRDR2);

    /* Acknowledge the receive flags (read then write zero) */
    Status = READ_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCFSR2);
    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCFSR2,
                          Status & ~(SCFSR2_RDF | SCFSR2_DR));
    return TRUE;
}

/*
 * During executive phase 0, show the serial output on the screen as well,
 * through the boot stub's console: early messages and early bug checks are
 * visible without a serial cable. Phase 1 starts the boot video driver,
 * which takes the display over; echoing a line feed there (the stub
 * console scrolling the frame buffer) hung the console boot.
 */
static
VOID
KdpSh4EchoToScreen(
    IN UCHAR Character)
{
    VOID (*EarlyConsolePutChar)(CHAR);

    if (!KeLoaderBlock || (ExpInitializationPhase != 0) || InbvIsBootDriverInstalled())
        return;

    EarlyConsolePutChar = (PVOID)KeLoaderBlock->u.Sh4.EarlyConsolePutChar;
    if (EarlyConsolePutChar)
        EarlyConsolePutChar((CHAR)Character);
}

VOID
NTAPI
KdPortPutByteEx(
    IN PCPPORT PortInformation,
    IN UCHAR ByteToSend)
{
    UNREFERENCED_PARAMETER(PortInformation);

    while (!(READ_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCFSR2) & SCFSR2_TDFE))
        ;

    WRITE_REGISTER_UCHAR((PUCHAR)SH4_REG_SCIF_SCFTDR2, ByteToSend);
    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCFSR2,
                          READ_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCFSR2) & 0xFF9F);

    /* The serial port first: whatever happens on the screen, the byte is out */
    KdpSh4EchoToScreen(ByteToSend);
}

/* EOF */
