/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     SD card access over the SCI port (SPI mode), for the boot stub
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The SD card adapter is wired to the SH-4 SCI (channel 1) used in clocked
 * synchronous mode as an SPI master: TxD = MOSI, RxD = MISO, SCK = clock,
 * and GPIO PA7 = card select (active low). The SCI shifts bytes least
 * significant bit first while SPI is most significant bit first, so every
 * byte is bit-reversed on the way in and out.
 *
 * The card runs at 312.5 kHz during initialization and 12.5 MHz (Pclk/4,
 * the SCI maximum) afterwards. Polled transfers; the kernel driver will
 * add DMA.
 */

#include "dcldr.h"
#include "sd.h"

/* SCI (channel 1) registers */
#define SCI_SCSMR1          0xFFE00000  /* 8 bits: serial mode */
#define SCI_SCBRR1          0xFFE00004  /* 8 bits: bit rate */
#define SCI_SCSCR1          0xFFE00008  /* 8 bits: serial control */
#define SCI_SCTDR1          0xFFE0000C  /* 8 bits: transmit data */
#define SCI_SCSSR1          0xFFE00010  /* 8 bits: serial status */
#define SCI_SCRDR1          0xFFE00014  /* 8 bits: receive data */
#define SCI_SCSPTR1         0xFFE00018  /* 8 bits: port */

#define SCSMR_CA            0x80        /* Clocked synchronous mode */
#define SCSCR_TE            0x20
#define SCSCR_RE            0x10
#define SCSSR_TDRE          0x80
#define SCSSR_RDRF          0x40
#define SCSSR_ORER          0x20
#define SCSSR_FER           0x10
#define SCSSR_PER           0x08

/* Module standby control: bit 0 stops the SCI clock */
#define CPG_STBCR           0xFFC00004
#define STBCR_MSTP0_SCI     0x01

/* Port A: PA7 is the card select */
#define BSC_PCTRA           0xFF80002C  /* 32 bits: 2 bits per pin */
#define BSC_PDTRA           0xFF800030  /* 16 bits: pin data */
#define PA7_CONTROL_MASK    (3u << 14)
#define PA7_CONTROL_OUTPUT  (1u << 14)
#define PA7_DATA            (1u << 7)

/* Bit rate register values for Pclk = 50 MHz, CKS = 0 (Pclk / (4 (N + 1))) */
#define SCI_BRR_312K5       39
#define SCI_BRR_12M5        0

#define SD_WAIT_LOOPS       200000
#define SD_INIT_RETRIES     2000

/* Commands (SPI mode) */
#define SD_CMD0_GO_IDLE             0
#define SD_CMD8_SEND_IF_COND        8
#define SD_CMD9_SEND_CSD            9
#define SD_CMD16_SET_BLOCKLEN       16
#define SD_CMD17_READ_SINGLE_BLOCK  17
#define SD_CMD55_APP_CMD            55
#define SD_CMD58_READ_OCR           58
#define SD_ACMD41_SEND_OP_COND      41

#define SD_R1_IDLE                  0x01
#define SD_R1_ILLEGAL_COMMAND       0x04
#define SD_TOKEN_START_BLOCK        0xFE

static int SdReady;
static int SdBlockAddressing;
static const char *SdError = "not initialized";

static inline uint8_t SciRead8(uintptr_t Address)
{
    return *(volatile uint8_t *)Address;
}

static inline void SciWrite8(uintptr_t Address, uint8_t Value)
{
    *(volatile uint8_t *)Address = Value;
}

static uint8_t SdReverseBits(uint8_t Value)
{
    Value = (uint8_t)((Value >> 4) | (Value << 4));
    Value = (uint8_t)(((Value & 0xCC) >> 2) | ((Value & 0x33) << 2));
    Value = (uint8_t)(((Value & 0xAA) >> 1) | ((Value & 0x55) << 1));
    return Value;
}

static void SdDelay(unsigned Loops)
{
    volatile unsigned i;

    for (i = 0; i < Loops; i++)
        ;
}

static void SdSetSelect(int Selected)
{
    uint16_t Data = *(volatile uint16_t *)BSC_PDTRA;

    if (Selected)
        Data &= ~PA7_DATA;
    else
        Data |= PA7_DATA;
    *(volatile uint16_t *)BSC_PDTRA = Data;
}

/* Program the SCI as an SPI master at the given bit rate */
static void SdSciSetup(uint8_t BitRate)
{
    uint32_t Control;

    /* Run the SCI module clock */
    SciWrite8(CPG_STBCR, SciRead8(CPG_STBCR) & ~STBCR_MSTP0_SCI);
    SdDelay(10000);

    /* Card select on PA7, inactive (high) */
    Control = *(volatile uint32_t *)BSC_PCTRA;
    *(volatile uint32_t *)BSC_PCTRA = (Control & ~PA7_CONTROL_MASK) | PA7_CONTROL_OUTPUT;
    SdSetSelect(0);

    /* Clocked synchronous mode, internal clock output on SCK */
    SciWrite8(SCI_SCSCR1, 0);
    SciWrite8(SCI_SCSPTR1, 0);
    SciWrite8(SCI_SCSMR1, SCSMR_CA);
    SciWrite8(SCI_SCBRR1, BitRate);
    SdDelay(10000);

    /* Clear any error and stale data, then enable both directions */
    SciWrite8(SCI_SCSSR1, SciRead8(SCI_SCSSR1) & ~(SCSSR_ORER | SCSSR_FER | SCSSR_PER));
    if (SciRead8(SCI_SCSSR1) & SCSSR_RDRF)
        (void)SciRead8(SCI_SCRDR1);
    SciWrite8(SCI_SCSCR1, SCSCR_TE | SCSCR_RE);
}

/* Exchange one byte; 0xFF if the SCI does not respond */
static uint8_t SdExchange(uint8_t Value)
{
    unsigned Wait;
    uint8_t Status;

    for (Wait = 0; !(SciRead8(SCI_SCSSR1) & SCSSR_TDRE); Wait++)
    {
        if (Wait > SD_WAIT_LOOPS)
            return 0xFF;
    }

    SciWrite8(SCI_SCTDR1, SdReverseBits(Value));
    SciWrite8(SCI_SCSSR1, SciRead8(SCI_SCSSR1) & ~SCSSR_TDRE);

    for (Wait = 0; ; Wait++)
    {
        Status = SciRead8(SCI_SCSSR1);
        if (Status & SCSSR_ORER)
        {
            SciWrite8(SCI_SCSSR1, Status & ~SCSSR_ORER);
            return 0xFF;
        }
        if (Status & SCSSR_RDRF)
            break;
        if (Wait > SD_WAIT_LOOPS)
            return 0xFF;
    }

    Value = SciRead8(SCI_SCRDR1);
    SciWrite8(SCI_SCSSR1, SciRead8(SCI_SCSSR1) & ~SCSSR_RDRF);
    return SdReverseBits(Value);
}

/* Wait until the card releases the data line (busy cards hold it low) */
static int SdWaitReady(void)
{
    unsigned i;

    for (i = 0; i < SD_WAIT_LOOPS / 10; i++)
    {
        if (SdExchange(0xFF) == 0xFF)
            return 1;
    }
    return 0;
}

/* Send a command and return its R1 response (0xFF: no response) */
static uint8_t SdCommand(uint8_t Command, uint32_t Argument)
{
    uint8_t Crc = 0x01, Response;
    unsigned i;

    /* The only commands sent while CRC checking is on in SPI mode */
    if (Command == SD_CMD0_GO_IDLE)
        Crc = 0x95;
    else if (Command == SD_CMD8_SEND_IF_COND)
        Crc = 0x87;

    if (Command != SD_CMD0_GO_IDLE)
        SdWaitReady();

    SdExchange(0x40 | Command);
    SdExchange((uint8_t)(Argument >> 24));
    SdExchange((uint8_t)(Argument >> 16));
    SdExchange((uint8_t)(Argument >> 8));
    SdExchange((uint8_t)Argument);
    SdExchange(Crc);

    /* The response comes within 8 bytes, with bit 7 clear */
    for (i = 0; i < 10; i++)
    {
        Response = SdExchange(0xFF);
        if (!(Response & 0x80))
            return Response;
    }
    return 0xFF;
}

static uint8_t SdAppCommand(uint8_t Command, uint32_t Argument)
{
    uint8_t Response = SdCommand(SD_CMD55_APP_CMD, 0);

    if (Response > SD_R1_IDLE)
        return Response;
    return SdCommand(Command, Argument);
}

static void SdDeselect(void)
{
    SdSetSelect(0);
    SdExchange(0xFF);   /* The card releases MISO on the next clock */
}

static int SdFail(const char *Message)
{
    SdDeselect();
    SdError = Message;
    SdReady = 0;
    return -1;
}

int DcSdInit(void)
{
    uint8_t Response, Ocr[4];
    unsigned i;
    int Version2 = 0;

    SdReady = 0;
    SdSciSetup(SCI_BRR_312K5);

    /* At least 74 clocks with the card deselected */
    for (i = 0; i < 10; i++)
        SdExchange(0xFF);

    SdSetSelect(1);

    /* Reset into SPI mode */
    for (i = 0; ; i++)
    {
        Response = SdCommand(SD_CMD0_GO_IDLE, 0);
        if (Response == SD_R1_IDLE)
            break;
        if (i >= 10)
            return SdFail("no card (no answer to CMD0)");
    }

    /* SD version 2 cards answer CMD8 with the echoed check pattern */
    Response = SdCommand(SD_CMD8_SEND_IF_COND, 0x000001AA);
    if (Response == SD_R1_IDLE)
    {
        for (i = 0; i < 4; i++)
            Ocr[i] = SdExchange(0xFF);
        if (((Ocr[2] & 0x0F) != 0x01) || (Ocr[3] != 0xAA))
            return SdFail("card rejects 3.3 V (CMD8)");
        Version2 = 1;
    }
    else if (!(Response & SD_R1_ILLEGAL_COMMAND))
    {
        return SdFail("bad answer to CMD8");
    }

    /* Leave the idle state (HCS: we support high capacity cards) */
    for (i = 0; ; i++)
    {
        Response = SdAppCommand(SD_ACMD41_SEND_OP_COND, Version2 ? 0x40000000 : 0);
        if (Response == 0)
            break;
        if ((Response > SD_R1_IDLE) || (i >= SD_INIT_RETRIES))
            return SdFail("card does not leave idle (ACMD41)");
        SdDelay(2000);
    }

    /* Block (SDHC/SDXC) or byte (SDSC) addressing */
    SdBlockAddressing = 0;
    if (Version2)
    {
        if (SdCommand(SD_CMD58_READ_OCR, 0) != 0)
            return SdFail("CMD58 failed");
        for (i = 0; i < 4; i++)
            Ocr[i] = SdExchange(0xFF);
        SdBlockAddressing = (Ocr[0] & 0x40) ? 1 : 0;
    }
    if (!SdBlockAddressing && (SdCommand(SD_CMD16_SET_BLOCKLEN, 512) != 0))
        return SdFail("CMD16 failed");

    SdDeselect();

    /* Full speed from now on */
    SdSciSetup(SCI_BRR_12M5);

    SdReady = 1;
    SdError = SdBlockAddressing ? "SDHC/SDXC (block addressing)" : "SDSC (byte addressing)";
    return 0;
}

int DcSdReadBlock(uint32_t Block, void *Buffer)
{
    uint8_t *Data = Buffer, Token = 0xFF;
    unsigned i;

    if (!SdReady)
        return -1;

    SdSetSelect(1);

    if (SdCommand(SD_CMD17_READ_SINGLE_BLOCK, SdBlockAddressing ? Block : Block * 512) != 0)
        return SdFail("read command failed (CMD17)");

    for (i = 0; i < SD_WAIT_LOOPS; i++)
    {
        Token = SdExchange(0xFF);
        if (Token != 0xFF)
            break;
    }
    if (Token != SD_TOKEN_START_BLOCK)
        return SdFail("no data token");

    for (i = 0; i < 512; i++)
        Data[i] = SdExchange(0xFF);

    /* CRC (unchecked) */
    SdExchange(0xFF);
    SdExchange(0xFF);

    SdDeselect();
    return 0;
}

const char *DcSdStatus(void)
{
    return SdError;
}

/* EOF */
