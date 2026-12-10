/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     SD card access over the SCI port (SPI mode)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The SD card adapter is wired to the SH-4 SCI (channel 1) used in clocked
 * synchronous mode as an SPI master: TxD = MOSI, RxD = MISO, SCK = clock,
 * and GPIO PA7 = card select (active low). The SCI shifts bytes least
 * significant bit first while SPI is most significant bit first, so every
 * byte is bit-reversed on the way in and out.
 *
 * The card runs at 312.5 kHz during initialization and 12.5 MHz (Pclk/4,
 * the SCI maximum) afterwards. Polled transfers. CRC checking is turned on
 * (CMD59): commands carry their CRC7, received data blocks are checked
 * against their CRC16 and read again when it does not match.
 *
 * Freestanding code: the boot stub and the kernel SD disk driver (dcsd.c)
 * both build this file.
 */

#include "sdspi.h"

/* SCIF (channel 2) registers. The SCIF has no clocked synchronous mode:
   SPI is driven through its port register, the pin wiring of the usual
   serial port SD adapters (as KallistiOS does): RTS = card select, CTS =
   clock, TxD = data to the card, RxD = data from the card. */
#define SCIF_SCSMR2         0xFFE80000  /* 16 bits: serial mode */
#define SCIF_SCSCR2         0xFFE80008  /* 16 bits: serial control */
#define SCIF_SCFSR2         0xFFE80010  /* 16 bits: serial status */
#define SCIF_SCFCR2         0xFFE80018  /* 16 bits: FIFO control */
#define SCIF_SCSPTR2        0xFFE80020  /* 16 bits: port */
#define SCIF_SCLSR2         0xFFE80024  /* 16 bits: line status */

#define SCSPTR2_RTSIO       0x0080      /* RTS is an output... */
#define SCSPTR2_RTSDT       0x0040      /* ...driven high: card deselected */
#define SCSPTR2_CTSIO       0x0020      /* CTS is an output... */
#define SCSPTR2_CTSDT       0x0010      /* ...the clock */
#define SCSPTR2_SPB2IO      0x0002      /* TxD is an output... */
#define SCSPTR2_SPB2DT      0x0001      /* ...its level; reads give RxD */

/* Half clock period while the card initializes (at most 400 kHz) */
#define SCIF_SLOW_DELAY     16          /* port register reads, ~1.5 us */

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
#define SD_CMD13_SEND_STATUS        13
#define SD_CMD17_READ_SINGLE_BLOCK  17
#define SD_CMD24_WRITE_BLOCK        24
#define SD_CMD59_CRC_ON_OFF         59
#define SD_CMD55_APP_CMD            55
#define SD_CMD58_READ_OCR           58
#define SD_ACMD41_SEND_OP_COND      41

#define SD_R1_IDLE                  0x01
#define SD_R1_ILLEGAL_COMMAND       0x04
#define SD_TOKEN_START_BLOCK        0xFE
#define SD_DATA_RESPONSE_MASK       0x1F
#define SD_DATA_ACCEPTED            0x05
#define SD_DATA_CRC_ERROR           0x0B
#define SD_DATA_WRITE_ERROR         0x0D

/* A block write keeps the card busy up to 250 ms (SDSC); allow seconds */
#define SD_BUSY_LOOPS               (SD_WAIT_LOOPS * 10)

#define SD_READ_ATTEMPTS            5

static int SdPort = DC_SD_PORT_SCI;
static int SdScifSlow;
static uint16_t SdScifPort;     /* SCSPTR2 outputs, clock and data low */
static int SdReady;
static int SdBlockAddressing;
static int SdCrcEnabled;
static unsigned SdRetries;
static const char *SdError = "not initialized";
static char SdStatusText[] = "write status error (CMD13 R1 xx R2 xx)";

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

static inline uint16_t ScifRead16(uintptr_t Address)
{
    return *(volatile uint16_t *)Address;
}

static inline void ScifWrite16(uintptr_t Address, uint16_t Value)
{
    *(volatile uint16_t *)Address = Value;
}

/* Take the SCIF pins over: no UART, all four lines driven by software */
static void SdScifSetup(int Fast)
{
    ScifWrite16(SCIF_SCSCR2, 0);
    ScifWrite16(SCIF_SCFCR2, 0x06);     /* Empty the FIFOs */
    ScifWrite16(SCIF_SCFCR2, 0);
    ScifWrite16(SCIF_SCSMR2, 0);
    ScifWrite16(SCIF_SCFSR2, 0);
    ScifWrite16(SCIF_SCLSR2, 0);
    SdScifPort = SCSPTR2_RTSIO | SCSPTR2_CTSIO | SCSPTR2_SPB2IO |
                 (SdScifPort & SCSPTR2_RTSDT);
    ScifWrite16(SCIF_SCSPTR2, SdScifPort);
    SdScifSlow = !Fast;
}

static void SdScifDelay(void)
{
    unsigned i;

    for (i = 0; i < SCIF_SLOW_DELAY; i++)
        (void)ScifRead16(SCIF_SCSPTR2);
}

/* SPI mode 0, most significant bit first: the data is set while the clock
   is low, both sides sample on the rising edge */
static uint8_t SdScifExchange(uint8_t Value)
{
    uint16_t Low = SdScifPort, Bit;
    uint8_t Received = 0;
    int i;

    for (i = 7; i >= 0; i--)
    {
        Bit = (Value >> i) & 1;
        ScifWrite16(SCIF_SCSPTR2, Low | Bit);
        if (SdScifSlow)
            SdScifDelay();
        ScifWrite16(SCIF_SCSPTR2, Low | Bit | SCSPTR2_CTSDT);
        if (SdScifSlow)
            SdScifDelay();
        Received = (uint8_t)((Received << 1) | (ScifRead16(SCIF_SCSPTR2) & SCSPTR2_SPB2DT));
    }
    ScifWrite16(SCIF_SCSPTR2, Low);
    return Received;
}

static void SdSetSelect(int Selected)
{
    uint16_t Data;

    if (SdPort == DC_SD_PORT_SCIF)
    {
        if (Selected)
            SdScifPort &= ~SCSPTR2_RTSDT;
        else
            SdScifPort |= SCSPTR2_RTSDT;
        ScifWrite16(SCIF_SCSPTR2, SdScifPort);
        return;
    }

    Data = *(volatile uint16_t *)BSC_PDTRA;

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

    if (SdPort == DC_SD_PORT_SCIF)
        return SdScifExchange(Value);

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

/* CRC7 of a command (x^7 + x^3 + 1), returned with the end bit */
static uint8_t SdCrc7(const uint8_t *Data, unsigned Length)
{
    uint8_t Crc = 0, Byte;
    unsigned i, Bit;

    for (i = 0; i < Length; i++)
    {
        Byte = Data[i];
        for (Bit = 0; Bit < 8; Bit++)
        {
            Crc <<= 1;
            if ((Byte ^ Crc) & 0x80)
                Crc ^= 0x09;
            Byte <<= 1;
        }
    }
    return (uint8_t)(((Crc & 0x7F) << 1) | 1);
}

/* CRC16 of a data block (CCITT, x^16 + x^12 + x^5 + 1, initial 0) */
static uint16_t SdCrc16(const uint8_t *Data, unsigned Length)
{
    uint16_t Crc = 0;
    unsigned i;

    for (i = 0; i < Length; i++)
    {
        Crc = (uint16_t)((Crc >> 8) | (Crc << 8));
        Crc ^= Data[i];
        Crc ^= (Crc & 0xFF) >> 4;
        Crc ^= (uint16_t)(Crc << 12);
        Crc ^= (uint16_t)((Crc & 0xFF) << 5);
    }
    return Crc;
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
    uint8_t Frame[6], Response;
    unsigned i;

    if (Command != SD_CMD0_GO_IDLE)
        SdWaitReady();

    Frame[0] = (uint8_t)(0x40 | Command);
    Frame[1] = (uint8_t)(Argument >> 24);
    Frame[2] = (uint8_t)(Argument >> 16);
    Frame[3] = (uint8_t)(Argument >> 8);
    Frame[4] = (uint8_t)Argument;
    Frame[5] = SdCrc7(Frame, 5);
    for (i = 0; i < sizeof(Frame); i++)
        SdExchange(Frame[i]);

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

void DcSdSelectPort(int Port)
{
    SdPort = (Port == DC_SD_PORT_SCIF) ? DC_SD_PORT_SCIF : DC_SD_PORT_SCI;
    SdReady = 0;
    SdError = "not initialized";
}

int DcSdGetPort(void)
{
    return SdPort;
}

/* Initialization (slow) or full clock rate on the selected port */
static void SdPortSetup(int Fast)
{
    if (SdPort == DC_SD_PORT_SCIF)
    {
        SdScifPort |= SCSPTR2_RTSDT;    /* Deselected */
        SdScifSetup(Fast);
    }
    else
    {
        SdSciSetup(Fast ? SCI_BRR_12M5 : SCI_BRR_312K5);
    }
}

int DcSdInit(void)
{
    uint8_t Response, Ocr[4];
    unsigned i;
    int Version2 = 0;

    SdReady = 0;
    SdRetries = 0;
    SdPortSetup(0);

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

    /* Have the card check the commands and send valid data CRCs */
    SdCrcEnabled = (SdCommand(SD_CMD59_CRC_ON_OFF, 1) == SD_R1_IDLE);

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
    if (SdPort == DC_SD_PORT_SCIF)
        SdScifSlow = 0;
    else
        SdSciSetup(SCI_BRR_12M5);

    SdReady = 1;
    SdError = SdBlockAddressing ? "SDHC/SDXC (block addressing)" : "SDSC (byte addressing)";
    return 0;
}

/* Receive a data block that follows a command: start token, data, CRC */
static int SdReceiveData(uint8_t *Data, unsigned Length)
{
    uint8_t Token = 0xFF;
    uint16_t Crc;
    unsigned i;

    for (i = 0; i < SD_WAIT_LOOPS; i++)
    {
        Token = SdExchange(0xFF);
        if (Token != 0xFF)
            break;
    }
    if (Token != SD_TOKEN_START_BLOCK)
    {
        SdError = "no data token";
        return -1;
    }

    for (i = 0; i < Length; i++)
        Data[i] = SdExchange(0xFF);

    Crc = (uint16_t)(SdExchange(0xFF) << 8);
    Crc |= SdExchange(0xFF);
    if (SdCrcEnabled && (Crc != SdCrc16(Data, Length)))
    {
        SdError = "data CRC error";
        return -1;
    }
    return 0;
}

int DcSdReadCapacity(uint32_t *SectorCount)
{
    uint8_t Csd[16];
    uint32_t Size, Multiplier, BlockLength;
    unsigned Attempt;

    if (!SdReady)
        return -1;

    for (Attempt = 0; ; Attempt++)
    {
        SdSetSelect(1);
        if (SdCommand(SD_CMD9_SEND_CSD, 0) != 0)
            SdError = "CSD command failed (CMD9)";
        else if (SdReceiveData(Csd, sizeof(Csd)) == 0)
            break;

        SdDeselect();
        if (Attempt + 1 >= SD_READ_ATTEMPTS)
            return SdFail(SdError);
        SdRetries++;
    }
    SdDeselect();

    switch (Csd[0] >> 6)
    {
        case 0:
            /* CSD version 1.0 (SDSC): (C_SIZE + 1) << (C_SIZE_MULT + 2) blocks
               of 2^READ_BL_LEN bytes */
            BlockLength = Csd[5] & 0x0F;
            Size = ((uint32_t)(Csd[6] & 0x03) << 10) | ((uint32_t)Csd[7] << 2) | (Csd[8] >> 6);
            Multiplier = ((Csd[9] & 0x03) << 1) | (Csd[10] >> 7);
            *SectorCount = ((Size + 1) << (Multiplier + 2)) << BlockLength >> 9;
            return 0;

        case 1:
            /* CSD version 2.0 (SDHC/SDXC): (C_SIZE + 1) * 512 KB */
            Size = ((uint32_t)(Csd[7] & 0x3F) << 16) | ((uint32_t)Csd[8] << 8) | Csd[9];
            *SectorCount = (Size + 1) * 1024;
            return 0;

        default:
            SdError = "unknown CSD version";
            return -1;
    }
}

int DcSdReadBlock(uint32_t Block, void *Buffer)
{
    unsigned Attempt;

    if (!SdReady)
        return -1;

    /* A failed read leaves the card usable: try again, then give up on
       this block only */
    for (Attempt = 0; Attempt < SD_READ_ATTEMPTS; Attempt++)
    {
        if (Attempt != 0)
            SdRetries++;

        SdSetSelect(1);
        if (SdCommand(SD_CMD17_READ_SINGLE_BLOCK, SdBlockAddressing ? Block : Block * 512) != 0)
            SdError = "read command failed (CMD17)";
        else if (SdReceiveData(Buffer, 512) == 0)
        {
            SdDeselect();
            return 0;
        }
        SdDeselect();
    }
    return -1;
}

/* Send a data block after a write command: start token, data, CRC, then
   the card's data response and its busy time */
static int SdSendData(const uint8_t *Data, unsigned Length)
{
    uint16_t Crc = SdCrc16(Data, Length);
    uint8_t Response = 0xFF;
    unsigned i;

    SdExchange(0xFF);   /* At least one byte between response and token */
    SdExchange(SD_TOKEN_START_BLOCK);
    for (i = 0; i < Length; i++)
        SdExchange(Data[i]);
    SdExchange((uint8_t)(Crc >> 8));
    SdExchange((uint8_t)Crc);

    /* The data response follows the CRC (xxx0sss1) */
    for (i = 0; i < 8; i++)
    {
        Response = SdExchange(0xFF);
        if ((Response & 0x11) == 0x01)
            break;
    }
    switch (Response & SD_DATA_RESPONSE_MASK)
    {
        case SD_DATA_ACCEPTED:
            break;
        case SD_DATA_CRC_ERROR:
            SdError = "write data CRC error";
            return -1;
        case SD_DATA_WRITE_ERROR:
            SdError = "write error";
            return -1;
        default:
            SdError = "no data response";
            return -1;
    }

    /* The card holds the data line low while it programs the block */
    for (i = 0; i < SD_BUSY_LOOPS; i++)
    {
        if (SdExchange(0xFF) == 0xFF)
            return 0;
    }
    SdError = "card busy after write";
    return -1;
}

int DcSdWriteBlock(uint32_t Block, const void *Buffer)
{
    unsigned Attempt;
    uint8_t Status;

    if (!SdReady)
        return -1;

    /* Rewriting a block is harmless: try again after an error */
    for (Attempt = 0; Attempt < SD_READ_ATTEMPTS; Attempt++)
    {
        if (Attempt != 0)
            SdRetries++;

        SdSetSelect(1);
        if (SdCommand(SD_CMD24_WRITE_BLOCK, SdBlockAddressing ? Block : Block * 512) != 0)
        {
            SdError = "write command failed (CMD24)";
        }
        else if (SdSendData(Buffer, 512) == 0)
        {
            /* The programming status: R2 = R1 and a second status byte */
            static const char Hex[] = "0123456789abcdef";
            uint8_t R2;

            Status = SdCommand(SD_CMD13_SEND_STATUS, 0);
            R2 = SdExchange(0xFF);
            if ((Status | R2) == 0)
            {
                SdDeselect();
                return 0;
            }
            SdStatusText[29] = Hex[Status >> 4];
            SdStatusText[30] = Hex[Status & 15];
            SdStatusText[35] = Hex[R2 >> 4];
            SdStatusText[36] = Hex[R2 & 15];
            SdError = SdStatusText;
        }
        SdDeselect();
    }
    return -1;
}

unsigned DcSdRetryCount(void)
{
    return SdRetries;
}

int DcSdCrcEnabled(void)
{
    return SdCrcEnabled;
}

const char *DcSdStatus(void)
{
    return SdError;
}

/* EOF */
