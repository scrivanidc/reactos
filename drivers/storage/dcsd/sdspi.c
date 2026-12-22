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
 * the SCI maximum) afterwards. Commands go byte by byte (polled); data
 * blocks go by DMA once DcSdEnableDma has been called (the kernel driver
 * and the boot stub both do). CRC checking is turned on (CMD59):
 * commands carry their CRC7, received data blocks are checked against
 * their CRC16 and read again when it does not match. Runs of blocks use
 * one command (CMD18 / CMD25).
 *
 * The fast transfers (DcSdSetFast, on by default) keep the wire busy the
 * way KallistiOS's SCI driver does for DreamShell: a block read lands by
 * DMA where it belongs, and the bytes a cache line behind the transfer are
 * bit-reversed in place and added to the CRC while the CPU clocks the next
 * ones in; a block to write is bit-reversed into a cached buffer while the
 * one before goes out by DMA. Off, the earlier transfers (through an
 * uncached bounce buffer, the work done after each block) stay available
 * for comparison.
 *
 * The other wiring, on the serial port (SCIF), is driven bit by bit
 * through the port register; everything but DMA works the same there.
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
#define SD_CMD12_STOP_TRANSMISSION  12
#define SD_CMD18_READ_MULTIPLE      18
#define SD_CMD24_WRITE_BLOCK        24
#define SD_CMD25_WRITE_MULTIPLE     25
#define SD_CMD59_CRC_ON_OFF         59
#define SD_CMD55_APP_CMD            55
#define SD_CMD58_READ_OCR           58
#define SD_ACMD41_SEND_OP_COND      41

#define SD_R1_IDLE                  0x01
#define SD_R1_ILLEGAL_COMMAND       0x04
#define SD_TOKEN_START_BLOCK        0xFE
#define SD_TOKEN_START_MULTIPLE     0xFC    /* Each block of a CMD25 write */
#define SD_TOKEN_STOP_MULTIPLE      0xFD    /* Ends a CMD25 write */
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

/* Bit-reversed bytes, filled by DcSdInit */
static uint8_t SdReversed[256];

/* CRC16 (CCITT) by table, filled by DcSdInit */
static uint16_t SdCrcTable[256];

/* The fast transfers (see the top of the file) */
static int SdFast = 1;

#define SD_CRC16_BYTE(Crc, Byte) \
    ((uint16_t)(((Crc) << 8) ^ SdCrcTable[(uint8_t)(((Crc) >> 8) ^ (Byte))]))

static uint8_t SdReverseBits(uint8_t Value)
{
    Value = (uint8_t)((Value >> 4) | (Value << 4));
    Value = (uint8_t)(((Value & 0xCC) >> 2) | ((Value & 0x33) << 2));
    Value = (uint8_t)(((Value & 0xAA) >> 1) | ((Value & 0x55) << 1));
    return Value;
}

static void SdBuildReverseTable(void)
{
    unsigned i, Bit;
    uint16_t Crc;

    for (i = 0; i < 256; i++)
    {
        SdReversed[i] = SdReverseBits((uint8_t)i);
        Crc = (uint16_t)(i << 8);
        for (Bit = 0; Bit < 8; Bit++)
            Crc = (uint16_t)((Crc & 0x8000) ? ((Crc << 1) ^ 0x1021) : (Crc << 1));
        SdCrcTable[i] = Crc;
    }
}

void DcSdSetFast(int On)
{
    SdFast = On ? 1 : 0;
}

int DcSdFast(void)
{
    return SdFast;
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

/*
 * Runs of bytes at full speed on the SCIF, as KallistiOS does them: sending
 * never reads the pin, receiving holds the data line high (0xFF), and every
 * byte is unrolled. Two port register writes per bit sent, two writes and a
 * read per bit received.
 */
#define SD_SCIF_SEND_BIT(Port, Low, Byte, Bit)                              \
    do {                                                                    \
        uint16_t Level_ = (uint16_t)((Low) | (((Byte) >> (Bit)) & 1));      \
        *(Port) = Level_;                                                   \
        *(Port) = (uint16_t)(Level_ | SCSPTR2_CTSDT);                       \
    } while (0)

#define SD_SCIF_RECEIVE_BIT(Port, High, Value)                              \
    do {                                                                    \
        *(Port) = (High);                                                   \
        *(Port) = (uint16_t)((High) | SCSPTR2_CTSDT);                       \
        (Value) = (uint8_t)(((Value) << 1) | (*(Port) & SCSPTR2_SPB2DT));   \
    } while (0)

static void SdScifSend(const uint8_t *Data, unsigned Length)
{
    volatile uint16_t *Port = (volatile uint16_t *)SCIF_SCSPTR2;
    uint16_t Low = SdScifPort;
    uint8_t Byte;

    while (Length--)
    {
        Byte = *Data++;
        SD_SCIF_SEND_BIT(Port, Low, Byte, 7);
        SD_SCIF_SEND_BIT(Port, Low, Byte, 6);
        SD_SCIF_SEND_BIT(Port, Low, Byte, 5);
        SD_SCIF_SEND_BIT(Port, Low, Byte, 4);
        SD_SCIF_SEND_BIT(Port, Low, Byte, 3);
        SD_SCIF_SEND_BIT(Port, Low, Byte, 2);
        SD_SCIF_SEND_BIT(Port, Low, Byte, 1);
        SD_SCIF_SEND_BIT(Port, Low, Byte, 0);
    }
    *Port = Low;
}

static void SdScifReceive(uint8_t *Data, unsigned Length)
{
    volatile uint16_t *Port = (volatile uint16_t *)SCIF_SCSPTR2;
    uint16_t High = (uint16_t)(SdScifPort | SCSPTR2_SPB2DT);
    uint8_t Value = 0;

    while (Length--)
    {
        SD_SCIF_RECEIVE_BIT(Port, High, Value);
        SD_SCIF_RECEIVE_BIT(Port, High, Value);
        SD_SCIF_RECEIVE_BIT(Port, High, Value);
        SD_SCIF_RECEIVE_BIT(Port, High, Value);
        SD_SCIF_RECEIVE_BIT(Port, High, Value);
        SD_SCIF_RECEIVE_BIT(Port, High, Value);
        SD_SCIF_RECEIVE_BIT(Port, High, Value);
        SD_SCIF_RECEIVE_BIT(Port, High, Value);
        if (Data)
            *Data++ = Value;
    }
    *Port = SdScifPort;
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

    SciWrite8(SCI_SCTDR1, SdReversed[Value]);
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
    return SdReversed[Value];
}

/*
 * DMA transfers, as KallistiOS does them (one DMAC channel, 1: channel 0
 * serves the ASIC, 2 the PVR, 3 takes memory to memory requests only):
 *
 *   writes  the transmitter alone is on; the channel feeds the transmit
 *           data register on each TDRE request. Nothing is received, so
 *           nothing can overrun.
 *   reads   the channel empties the receive data register on each RDRF
 *           request, within a bus cycle or two; the CPU only queues the
 *           0xFF bytes that clock the data in, which has no deadline.
 *
 * The DMAC uses physical addresses and bypasses the cache: the bounce
 * buffer is only ever touched through its uncached P2 alias.
 */
#define DMAC_BASE           0xFFA00000
#define DMAC_SAR(n)         (DMAC_BASE + (n) * 0x10 + 0x00)
#define DMAC_DAR(n)         (DMAC_BASE + (n) * 0x10 + 0x04)
#define DMAC_DMATCR(n)      (DMAC_BASE + (n) * 0x10 + 0x08)
#define DMAC_CHCR(n)        (DMAC_BASE + (n) * 0x10 + 0x0C)
#define DMAC_DMAOR          (DMAC_BASE + 0x40)

#define DMAOR_DME           0x0001      /* DMA master enable */
#define DMAOR_NMIF          0x0002
#define DMAOR_AE            0x0004      /* Address error */

#define CHCR_DM_INC         0x4000      /* Destination increments */
#define CHCR_SM_INC         0x1000      /* Source increments */
#define CHCR_RS_SCI_TXI     0x0800
#define CHCR_RS_SCI_RXI     0x0900
#define CHCR_TS_8BIT        0x0010
#define CHCR_TE             0x0002      /* Transfer end */
#define CHCR_DE             0x0001      /* Channel enable */

#define SD_DMA_CHANNEL      1

#define SCSSR_TEND          0x04

/* The SCI data registers as DMA (physical) addresses */
#define SCI_SCTDR1_PHYSICAL 0x1FE0000C
#define SCI_SCRDR1_PHYSICAL 0x1FE00014

#define SD_DMA_BLOCK        512

static uint8_t SdDmaArea[SD_DMA_BLOCK] __attribute__((aligned(32)));
static volatile uint8_t *SdDmaBuffer;      /* P2 alias */
static uint32_t SdDmaPhysical;
static int SdDmaEnabled;
static char SdDmaText[] = "DMA timeout (CHCR xxxxxxxx, DMAOR xxxxxxxx, SCSSR xx)";

static inline uint32_t DmacRead32(uintptr_t Address)
{
    return *(volatile uint32_t *)Address;
}

static inline void DmacWrite32(uintptr_t Address, uint32_t Value)
{
    *(volatile uint32_t *)Address = Value;
}

static void SdHex(char *Text, uint32_t Value, int Digits)
{
    static const char Hex[] = "0123456789abcdef";
    int i;

    for (i = Digits - 1; i >= 0; i--, Value >>= 4)
        Text[i] = Hex[Value & 15];
}

int DcSdEnableDma(void)
{
    uintptr_t Address = (uintptr_t)SdDmaArea;
    uint32_t Dmaor;
    unsigned i;

    /* The kernel and the boot stub both live in P1 */
    if (SdPort != DC_SD_PORT_SCI || Address < 0x80000000 || Address >= 0xA0000000)
        return -1;

    /* No cached copy of the buffer may be written back over DMA data */
    for (i = 0; i < sizeof(SdDmaArea); i += 32)
        __asm__ __volatile__ ("ocbp @%0" : : "r" (Address + i) : "memory");

    SdDmaPhysical = (uint32_t)(Address & 0x1FFFFFFF);
    SdDmaBuffer = (volatile uint8_t *)(SdDmaPhysical | 0xA0000000);

    DmacWrite32(DMAC_CHCR(SD_DMA_CHANNEL), 0);

    /* Master enable, keeping the mode the boot ROM chose; clear errors */
    Dmaor = DmacRead32(DMAC_DMAOR);
    DmacWrite32(DMAC_DMAOR, (Dmaor & ~(DMAOR_NMIF | DMAOR_AE)) | DMAOR_DME);

    SdDmaEnabled = 1;
    return 0;
}

int DcSdDmaEnabled(void)
{
    return SdDmaEnabled;
}

/* Switch the transmitter and receiver: both off, a pause, then on */
static void SdSciSetMode(uint8_t Mode)
{
    SciWrite8(SCI_SCSCR1, 0);
    SdDelay(SdFast ? 50 : 200);         /* About 1.5 us (KallistiOS) or 7 us */
    SciWrite8(SCI_SCSCR1, Mode);
}

static void SdSciClearErrors(void)
{
    uint8_t Status = SciRead8(SCI_SCSSR1);

    if (Status & SCSSR_RDRF)
        (void)SciRead8(SCI_SCRDR1);
    SciWrite8(SCI_SCSSR1, Status & ~(SCSSR_RDRF | SCSSR_ORER | SCSSR_FER | SCSSR_PER));
}

static void SdDmaStart(uint32_t Source, uint32_t Destination, unsigned Length, uint32_t Control)
{
    DmacWrite32(DMAC_CHCR(SD_DMA_CHANNEL), 0);
    DmacWrite32(DMAC_SAR(SD_DMA_CHANNEL), Source);
    DmacWrite32(DMAC_DAR(SD_DMA_CHANNEL), Destination);
    DmacWrite32(DMAC_DMATCR(SD_DMA_CHANNEL), Length);
    DmacWrite32(DMAC_CHCR(SD_DMA_CHANNEL), Control | CHCR_TS_8BIT | CHCR_DE);
}

/* Wait for the end of the channel's run and for the last bit on the wire
   (TEND); 0 on success, the channel stopped either way */
static int SdDmaFinish(int Reading)
{
    uint32_t Control;
    unsigned Wait;

    for (Wait = 0; !((Control = DmacRead32(DMAC_CHCR(SD_DMA_CHANNEL))) & CHCR_TE); Wait++)
    {
        if (Wait > SD_WAIT_LOOPS)
            break;
    }
    if (Control & CHCR_TE)
    {
        for (Wait = 0; !(SciRead8(SCI_SCSSR1) & SCSSR_TEND); Wait++)
        {
            if (Wait > SD_WAIT_LOOPS)
                break;
        }
    }
    DmacWrite32(DMAC_CHCR(SD_DMA_CHANNEL), 0);

    if ((Control & CHCR_TE) && (SciRead8(SCI_SCSSR1) & SCSSR_TEND) &&
        !(SciRead8(SCI_SCSSR1) & SCSSR_ORER))
    {
        return 0;
    }

    /* Report it, clean up and stay with programmed I/O from now on */
    SdHex(&SdDmaText[18], Control, 8);
    SdHex(&SdDmaText[34], DmacRead32(DMAC_DMAOR), 8);
    SdHex(&SdDmaText[50], SciRead8(SCI_SCSSR1), 2);
    SdError = SdDmaText;
    SdDmaEnabled = 0;
    SdDelay(1000);
    SdSciClearErrors();
    if (!Reading)
        SdSciSetMode(SCSCR_TE | SCSCR_RE);
    return -1;
}

/* Send Length bytes by DMA, the receiver off */
static int SdDmaSend(const uint8_t *Out, unsigned Length)
{
    unsigned i;

    for (i = 0; i < Length; i++)
        SdDmaBuffer[i] = Out ? SdReversed[Out[i]] : 0xFF;
    (void)SdDmaBuffer[Length - 1];      /* The writes have reached memory */

    SdSciSetMode(SCSCR_TE);
    SdDmaStart(SdDmaPhysical, SCI_SCTDR1_PHYSICAL, Length, CHCR_SM_INC | CHCR_RS_SCI_TXI);
    if (SdDmaFinish(0) != 0)
        return -1;
    SdSciSetMode(SCSCR_TE | SCSCR_RE);
    return 0;
}

/* Receive Length bytes by DMA while the CPU sends 0xFF */
static int SdDmaReceive(uint8_t *In, unsigned Length)
{
    unsigned i, Wait;
    uint8_t Status;

    SdSciClearErrors();
    SdDmaStart(SCI_SCRDR1_PHYSICAL, SdDmaPhysical, Length, CHCR_DM_INC | CHCR_RS_SCI_RXI);

    for (i = 0; i < Length; i++)
    {
        for (Wait = 0; !((Status = SciRead8(SCI_SCSSR1)) & SCSSR_TDRE); Wait++)
        {
            if (Wait > SD_WAIT_LOOPS)
                return SdDmaFinish(1);
        }
        SciWrite8(SCI_SCTDR1, 0xFF);
        SciWrite8(SCI_SCSSR1, Status & ~SCSSR_TDRE);
    }

    if (SdDmaFinish(1) != 0)
        return -1;

    if (In)
    {
        for (i = 0; i < Length; i++)
            In[i] = SdReversed[SdDmaBuffer[i]];
    }
    return 0;
}

/*
 * Fast reads: Length bytes (a multiple of 32) by DMA straight into In, a
 * 32-byte aligned P1 buffer. Its lines are dropped first (all of them are
 * overwritten), then while the CPU clocks byte i in, byte i - SD_DMA_LAG
 * is bit-reversed in place and added to the CRC: the first read of a line
 * fetches it from memory, and with a lag over 32 bytes the DMA has stored
 * the whole line by then (the byte before the one sent is still on the
 * wire, the ones before it are in memory). The data ends up in the cache.
 */
#define SD_DMA_LAG          64

static uint8_t SdFastArea[SD_DMA_BLOCK] __attribute__((aligned(32)));

static int SdIsDmaTarget(const void *Buffer)
{
    uintptr_t Address = (uintptr_t)Buffer;

    return !(Address & 31) && Address >= 0x80000000 && Address < 0xA0000000;
}

static int SdDmaReceiveDirect(uint8_t *In, unsigned Length, uint16_t *CrcOut)
{
    volatile uint8_t *Data = In;
    uintptr_t Address = (uintptr_t)In;
    unsigned i, j, Wait;
    uint16_t Crc = 0;
    uint8_t Status, Value;

    for (i = 0; i < Length; i += 32)
        __asm__ __volatile__ ("ocbi @%0" : : "r" (Address + i) : "memory");

    SdSciClearErrors();
    SdDmaStart(SCI_SCRDR1_PHYSICAL, (uint32_t)(Address & 0x1FFFFFFF), Length,
               CHCR_DM_INC | CHCR_RS_SCI_RXI);

    for (i = 0; i < Length; i++)
    {
        for (Wait = 0; !((Status = SciRead8(SCI_SCSSR1)) & SCSSR_TDRE); Wait++)
        {
            if (Wait > SD_WAIT_LOOPS)
            {
                (void)SdDmaFinish(1);
                return -1;
            }
        }
        SciWrite8(SCI_SCTDR1, 0xFF);
        SciWrite8(SCI_SCSSR1, Status & ~SCSSR_TDRE);

        if (i >= SD_DMA_LAG)
        {
            j = i - SD_DMA_LAG;
            Value = SdReversed[Data[j]];
            Data[j] = Value;
            Crc = SD_CRC16_BYTE(Crc, Value);
        }
    }

    if (SdDmaFinish(1) != 0)
        return -1;

    for (j = (Length > SD_DMA_LAG) ? Length - SD_DMA_LAG : 0; j < Length; j++)
    {
        Value = SdReversed[Data[j]];
        Data[j] = Value;
        Crc = SD_CRC16_BYTE(Crc, Value);
    }
    *CrcOut = Crc;
    return 0;
}

/* Fast writes: two cached send buffers, one filled while the other goes out */
static uint8_t SdSendArea[2][SD_DMA_BLOCK] __attribute__((aligned(32)));

/* A block bit-reversed into a send buffer, written back to memory for the
   DMA; returns the block's CRC16 */
static uint16_t SdPrepareBlock(uint8_t *Area, const uint8_t *Data, unsigned Length)
{
    uintptr_t Address = (uintptr_t)Area;
    uint16_t Crc = 0;
    unsigned i;
    uint8_t Value;

    for (i = 0; i < Length; i++)
    {
        Value = Data[i];
        Crc = SD_CRC16_BYTE(Crc, Value);
        Area[i] = SdReversed[Value];
    }
    for (i = 0; i < Length; i += 32)
        __asm__ __volatile__ ("ocbwb @%0" : : "r" (Address + i) : "memory");
    return Crc;
}

/* Send a prepared block by DMA, the receiver off: start, then end */
static void SdDmaSendStart(const uint8_t *Area, unsigned Length)
{
    SdSciSetMode(SCSCR_TE);
    SdDmaStart((uint32_t)((uintptr_t)Area & 0x1FFFFFFF), SCI_SCTDR1_PHYSICAL, Length,
               CHCR_SM_INC | CHCR_RS_SCI_TXI);
}

static int SdDmaSendEnd(void)
{
    if (SdDmaFinish(0) != 0)
        return -1;
    SdSciSetMode(SCSCR_TE | SCSCR_RE);
    return 0;
}

/* Exchange a run of bytes: Out NULL sends 0xFF, In NULL drops what comes
   back. 0 on success. */
static int SdTransfer(const uint8_t *Out, uint8_t *In, unsigned Length)
{
    unsigned i, Chunk;
    uint8_t Value;

    while (SdDmaEnabled && Length >= 16)
    {
        Chunk = (Length > SD_DMA_BLOCK) ? SD_DMA_BLOCK : Length;
        if ((Out ? SdDmaSend(Out, Chunk) : SdDmaReceive(In, Chunk)) != 0)
            return -1;
        if (Out)
            Out += Chunk;
        if (In)
            In += Chunk;
        Length -= Chunk;
    }

    if (SdPort == DC_SD_PORT_SCIF && !SdScifSlow && !(Out && In))
    {
        if (Out)
            SdScifSend(Out, Length);
        else
            SdScifReceive(In, Length);
        return 0;
    }

    for (i = 0; i < Length; i++)
    {
        Value = SdExchange(Out ? Out[i] : 0xFF);
        if (In)
            In[i] = Value;
    }
    return 0;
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

    if (SdFast)
    {
        for (i = 0; i < Length; i++)
            Crc = SD_CRC16_BYTE(Crc, Data[i]);
        return Crc;
    }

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

/* After a failed transfer the card may be in the middle of a block: clock
   it to the end (a write ends with a CRC error), then wait until it is
   idle. The card is selected. */
static void SdDrain(void)
{
    unsigned i;

    for (i = 0; i < 520; i++)
        SdExchange(0xFF);
    SdWaitReady();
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
    SdBuildReverseTable();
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
    uint8_t Token = 0xFF, CrcBytes[2];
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

    if (SdFast && SdDmaEnabled && Length >= 32 && !(Length & 31) && Length <= SD_DMA_BLOCK)
    {
        uint8_t *Target = SdIsDmaTarget(Data) ? Data : SdFastArea;
        uint16_t Computed;

        if (SdDmaReceiveDirect(Target, Length, &Computed) != 0 ||
            SdTransfer(NULL, CrcBytes, 2) != 0)
        {
            return -1;
        }
        if (Target != Data)
        {
            for (i = 0; i < Length; i++)
                Data[i] = Target[i];
        }
        Crc = (uint16_t)((CrcBytes[0] << 8) | CrcBytes[1]);
        if (SdCrcEnabled && Crc != Computed)
        {
            SdDmaEnabled = 0;
            SdError = "data CRC error by DMA, DMA turned off";
            return -1;
        }
        return 0;
    }

    if (SdTransfer(NULL, Data, Length) != 0 || SdTransfer(NULL, CrcBytes, 2) != 0)
        return -1;

    Crc = (uint16_t)((CrcBytes[0] << 8) | CrcBytes[1]);
    if (SdCrcEnabled && (Crc != SdCrc16(Data, Length)))
    {
        /* Should DMA ever bring data in damaged, stay with programmed I/O */
        if (SdDmaEnabled && Length >= 16)
        {
            SdDmaEnabled = 0;
            SdError = "data CRC error by DMA, DMA turned off";
        }
        else
        {
            SdError = "data CRC error";
        }
        return -1;
    }
    return 0;
}

static uint8_t SdCsd[16];

int DcSdCsdWriteProtection(void)
{
    return (SdCsd[14] >> 4) & 3;
}

int DcSdReadCapacity(uint32_t *SectorCount)
{
    uint8_t *Csd = SdCsd;
    uint32_t Size, Multiplier, BlockLength;
    unsigned Attempt;

    if (!SdReady)
        return -1;

    for (Attempt = 0; ; Attempt++)
    {
        SdSetSelect(1);
        if (SdCommand(SD_CMD9_SEND_CSD, 0) != 0)
            SdError = "CSD command failed (CMD9)";
        else if (SdReceiveData(Csd, sizeof(SdCsd)) == 0)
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
        SdDrain();
        SdDeselect();
    }
    return -1;
}

/* After the data of a block: its CRC, then the card's data response and
   its busy time */
static int SdBlockResponse(const uint8_t *CrcBytes, unsigned Length)
{
    uint8_t Response = 0xFF;
    unsigned i;

    if (SdTransfer(CrcBytes, NULL, 2) != 0)
        return -1;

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
            if (SdDmaEnabled && Length >= 16)
            {
                SdDmaEnabled = 0;
                SdError = "write data CRC error by DMA, DMA turned off";
            }
            else
            {
                SdError = "write data CRC error";
            }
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

/* Send a data block after a write command: start token, data, CRC, then
   the card's data response and its busy time */
static int SdSendData(uint8_t Token, const uint8_t *Data, unsigned Length)
{
    uint16_t Crc;
    uint8_t CrcBytes[2];

    if (SdFast && SdDmaEnabled && Length == SD_DMA_BLOCK)
    {
        Crc = SdPrepareBlock(SdSendArea[0], Data, Length);
        CrcBytes[0] = (uint8_t)(Crc >> 8);
        CrcBytes[1] = (uint8_t)Crc;
        SdExchange(0xFF);   /* At least one byte between response and token */
        SdExchange(Token);
        SdDmaSendStart(SdSendArea[0], Length);
        if (SdDmaSendEnd() != 0)
            return -1;
        return SdBlockResponse(CrcBytes, Length);
    }

    Crc = SdCrc16(Data, Length);
    CrcBytes[0] = (uint8_t)(Crc >> 8);
    CrcBytes[1] = (uint8_t)Crc;

    SdExchange(0xFF);   /* At least one byte between response and token */
    SdExchange(Token);
    if (SdTransfer(Data, NULL, Length) != 0)
        return -1;
    return SdBlockResponse(CrcBytes, Length);
}

static int SdCheckWriteStatus(void);

int DcSdWriteBlock(uint32_t Block, const void *Buffer)
{
    unsigned Attempt;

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
        else if (SdSendData(SD_TOKEN_START_BLOCK, Buffer, 512) == 0 && SdCheckWriteStatus() == 0)
        {
            SdDeselect();
            return 0;
        }
        SdDrain();
        SdDeselect();
    }
    return -1;
}

/* The end of a CMD18 read: CMD12, a stuff byte, R1, then the busy time */
static void SdStopTransmission(void)
{
    uint8_t Frame[6];
    unsigned i;

    Frame[0] = 0x40 | SD_CMD12_STOP_TRANSMISSION;
    Frame[1] = Frame[2] = Frame[3] = Frame[4] = 0;
    Frame[5] = SdCrc7(Frame, 5);
    for (i = 0; i < sizeof(Frame); i++)
        SdExchange(Frame[i]);

    SdExchange(0xFF);
    for (i = 0; i < 10; i++)
    {
        if (!(SdExchange(0xFF) & 0x80))
            break;
    }
    SdWaitReady();
}

/* Blocks a CMD18 read delivered intact before an error (Count: all of them) */
static unsigned SdReadMultiple(uint32_t Block, unsigned Count, DC_SD_BLOCK_TARGET Target,
                               void *Context)
{
    unsigned Done;

    SdSetSelect(1);
    if (SdCommand(SD_CMD18_READ_MULTIPLE, SdBlockAddressing ? Block : Block * 512) != 0)
    {
        SdError = "read command failed (CMD18)";
        SdDeselect();
        return 0;
    }

    for (Done = 0; Done < Count; Done++)
    {
        if (SdReceiveData(Target(Context, Done), 512) != 0)
            break;
    }

    SdStopTransmission();
    SdDeselect();
    return Done;
}

int DcSdReadBlocksTo(uint32_t Block, unsigned Count, DC_SD_BLOCK_TARGET Target, void *Context)
{
    unsigned Done;

    if (!SdReady)
        return -1;
    if (Count == 1)
        return DcSdReadBlock(Block, Target(Context, 0));

    /* After an error the rest goes one block at a time, with retries */
    Done = SdReadMultiple(Block, Count, Target, Context);
    if (Done != Count)
        SdRetries++;
    for (; Done < Count; Done++)
    {
        if (DcSdReadBlock(Block + Done, Target(Context, Done)) != 0)
            return -1;
    }
    return 0;
}

static uint8_t *SdContiguousTarget(void *Context, unsigned Index)
{
    return (uint8_t *)Context + Index * 512;
}

int DcSdReadBlocks(uint32_t Block, unsigned Count, void *Buffer)
{
    return DcSdReadBlocksTo(Block, Count, SdContiguousTarget, Buffer);
}

/* 0 if the card has stored everything written (CMD13); the card is
   selected */
static int SdCheckWriteStatus(void)
{
    static const char Hex[] = "0123456789abcdef";
    uint8_t Status, R2;

    Status = SdCommand(SD_CMD13_SEND_STATUS, 0);
    R2 = SdExchange(0xFF);
    if ((Status | R2) == 0)
        return 0;

    SdStatusText[29] = Hex[Status >> 4];
    SdStatusText[30] = Hex[Status & 15];
    SdStatusText[35] = Hex[R2 >> 4];
    SdStatusText[36] = Hex[R2 & 15];
    SdError = SdStatusText;
    return -1;
}

/* Write Count blocks with CMD25; 0 when the card took and stored them all */
static int SdWriteMultiple(uint32_t Block, unsigned Count, DC_SD_BLOCK_SOURCE Source,
                           void *Context)
{
    unsigned Done, i;
    int Result = 0;

    SdSetSelect(1);
    if (SdCommand(SD_CMD25_WRITE_MULTIPLE, SdBlockAddressing ? Block : Block * 512) != 0)
    {
        SdError = "write command failed (CMD25)";
        SdDeselect();
        return -1;
    }

    if (SdFast && SdDmaEnabled)
    {
        /* Block Done + 1 is prepared while block Done goes out */
        uint16_t Crc[2];
        uint8_t CrcBytes[2];
        unsigned Current;

        Crc[0] = SdPrepareBlock(SdSendArea[0], Source(Context, 0), 512);
        for (Done = 0; Done < Count; Done++)
        {
            Current = Done & 1;
            SdExchange(0xFF);
            SdExchange(SD_TOKEN_START_MULTIPLE);
            SdDmaSendStart(SdSendArea[Current], 512);
            if (Done + 1 < Count)
                Crc[Current ^ 1] = SdPrepareBlock(SdSendArea[Current ^ 1],
                                                  Source(Context, Done + 1), 512);
            CrcBytes[0] = (uint8_t)(Crc[Current] >> 8);
            CrcBytes[1] = (uint8_t)Crc[Current];
            if (SdDmaSendEnd() != 0 || SdBlockResponse(CrcBytes, 512) != 0)
            {
                Result = -1;
                SdDrain();
                break;
            }
        }
    }
    else
    {
        for (Done = 0; Done < Count; Done++)
        {
            if (SdSendData(SD_TOKEN_START_MULTIPLE, Source(Context, Done), 512) != 0)
            {
                Result = -1;
                SdDrain();
                break;
            }
        }
    }

    /* The stop token, a byte, then the card is busy until it is done */
    SdExchange(SD_TOKEN_STOP_MULTIPLE);
    SdExchange(0xFF);
    for (i = 0; i < SD_BUSY_LOOPS; i++)
    {
        if (SdExchange(0xFF) == 0xFF)
            break;
    }
    if (i == SD_BUSY_LOOPS && Result == 0)
    {
        SdError = "card busy after write";
        Result = -1;
    }

    if (SdCheckWriteStatus() != 0)
        Result = -1;
    SdDeselect();
    return Result;
}

static const uint8_t *SdContiguousSource(void *Context, unsigned Index)
{
    return (const uint8_t *)Context + Index * 512;
}

int DcSdWriteBlocksFrom(uint32_t Block, unsigned Count, DC_SD_BLOCK_SOURCE Source, void *Context)
{
    unsigned i;

    if (!SdReady)
        return -1;
    if (Count == 1)
        return DcSdWriteBlock(Block, Source(Context, 0));

    if (SdWriteMultiple(Block, Count, Source, Context) == 0)
        return 0;

    /* Rewriting blocks is harmless: all of them again, one at a time */
    SdRetries++;
    for (i = 0; i < Count; i++)
    {
        if (DcSdWriteBlock(Block + i, Source(Context, i)) != 0)
            return -1;
    }
    return 0;
}

int DcSdWriteBlocks(uint32_t Block, unsigned Count, const void *Buffer)
{
    return DcSdWriteBlocksFrom(Block, Count, SdContiguousSource, (void *)Buffer);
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
