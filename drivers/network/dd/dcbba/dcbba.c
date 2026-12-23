/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     NDIS miniport for the Dreamcast Broadband Adapter
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *              NDIS structure and OID handling after the ReactOS Realtek
 *              8139 driver (drivers/network/dd/rtl8139),
 *              Copyright (C) 2013 Cameron Gutman
 *              GAPS PCI bridge and RTL8139C set-up sequences after
 *              KallistiOS (kernel/arch/dreamcast/hardware/network/
 *              broadband_adapter.c), Copyright (C) 2001, 2003, 2005 Megan
 *              Potter, (C) 2004 Vincent Penne, (C) 2007, 2008, 2010
 *              Lawrence Sebald
 *
 * The Broadband Adapter is a Realtek RTL8139C behind Sega's "GAPS PCI"
 * bridge on the G2 bus. The chip's registers appear at 0xA1001700, and its
 * bus master transfers reach only the bridge's 32 KB of memory
 * (0x01840000), not the system's RAM: the receive ring and the four
 * transmit buffers live there, and the processor copies every frame
 * between them and RAM, with 32-bit accesses (G2 takes no smaller ones of
 * that memory). The bridge raises the external PCI event of the system
 * ASIC (event register B, bit 3), routed to IRL 9 (INTEVT 0x320, priority
 * 6).
 */

#include <ndis.h>

#define NDEBUG
#include <debug.h>

/* G2 bus and system ASIC */
#define G2_FIFO_STATUS          ((volatile ULONG *)0xA05F688CUL)
#define G2_FIFO_BUSY            0x30        /* SH-4 and G2 FIFOs */
#define ASIC_ACK_B              ((volatile ULONG *)0xA05F6904UL)
#define ASIC_IRQ9_B             ((volatile ULONG *)0xA05F6934UL)
#define ASIC_B_EXP_PCI          0x00000008  /* The Broadband Adapter */

/* The interrupt: IRL 9 is INTEVT 0x320, SH-4 vector (0x320 - 0x200) / 32,
   at interrupt priority (IRQL) 6 */
#define DCBBA_VECTOR            9
#define DCBBA_IRQL              6

/* GAPS PCI bridge */
#define GAPS_BASE               0xA1000000UL
#define GAPS_REG(Offset)        (GAPS_BASE + (Offset))

/* The bridge's memory: physical (as the chip sees it) and through P2 */
#define RTL_MEM                 0x01840000UL
#define RTL_MEM_SIZE            (32 * 1024)
#define RTL_MEM_P2              (0xA0000000UL | RTL_MEM)

/* Receive ring: 16 KB + 16 bytes, no wrap (a frame at the end runs past
   it, into the 8 KB after); four 2 KB transmit buffers after that */
#define RX_BUFFER_SHIFT         1
#define RX_BUFFER_LENGTH        (0x2000 << RX_BUFFER_SHIFT)
#define TX_BUFFER_OFFSET        (RX_BUFFER_LENGTH + 0x2000)
#define TX_BUFFER_LENGTH        0x800
#define TX_DESC_COUNT           4

/* RTL8139C registers (KallistiOS dc/net/broadband_adapter.h names) */
#define NIC(Register)           (GAPS_BASE + 0x1700 + (Register))
#define RT_IDR0                 0x00
#define RT_MAR0                 0x08
#define RT_MAR4                 0x0C
#define RT_TXSTATUS0            0x10
#define RT_TXADDR0              0x20
#define RT_RXBUF                0x30
#define RT_CHIPCMD              0x37
#define RT_RXBUFTAIL            0x38
#define RT_RXBUFHEAD            0x3A
#define RT_INTRMASK             0x3C
#define RT_INTRSTATUS           0x3E
#define RT_TXCONFIG             0x40
#define RT_RXCONFIG             0x44
#define RT_RXMISSED             0x4C
#define RT_CFG9346              0x50
#define RT_CONFIG1              0x52
#define RT_MEDIASTATUS          0x58
#define RT_CONFIG4              0x5A
#define RT_MULTIINTR            0x5C
#define RT_MII_BMCR             0x62
#define RT_MII_BMSR             0x64
#define RT_CONFIG5              0xD8

#define RT_CMD_RESET            0x10
#define RT_CMD_RX_ENABLE        0x08
#define RT_CMD_TX_ENABLE        0x04
#define RT_CMD_RX_BUF_EMPTY     0x01

#define RT_MII_RESET            0x8000
#define RT_MII_AN_ENABLE        0x1000
#define RT_MII_AN_START         0x0200
#define RT_MII_LINK             0x0004

#define RT_MEDIA_SPEED_10       0x08

#define RT_INT_PCIERR           0x8000
#define RT_INT_TIMEOUT          0x4000
#define RT_INT_RXFIFO_OVERFLOW  0x0040
#define RT_INT_LINK_CHANGE      0x0020
#define RT_INT_RXBUF_OVERFLOW   0x0010
#define RT_INT_TX_ERR           0x0008
#define RT_INT_TX_OK            0x0004
#define RT_INT_RX_ERR           0x0002
#define RT_INT_RX_OK            0x0001
#define RT_INT_OVERFLOWS        (RT_INT_RXFIFO_OVERFLOW | RT_INT_RXBUF_OVERFLOW)
#define DCBBA_INTERRUPT_MASK    (RT_INT_PCIERR | RT_INT_TIMEOUT | RT_INT_RXFIFO_OVERFLOW | \
                                 RT_INT_LINK_CHANGE | RT_INT_RXBUF_OVERFLOW | RT_INT_TX_ERR | \
                                 RT_INT_TX_OK | RT_INT_RX_ERR | RT_INT_RX_OK)

#define RT_TX_ABORTED           0x40000000
#define RT_TX_STATUS_OK         0x00008000
#define RT_TX_UNDERRUN          0x00004000
#define RT_TX_HOST_OWNS         0x00002000

#define RT_RX_CRC_ERR           0x0004
#define RT_RX_FRAME_ALIGN       0x0002
#define RT_RX_STATUS_OK         0x0001

#define RT_RXC_WRAP             0x00000080
#define RT_RXC_AB               0x00000008
#define RT_RXC_AM               0x00000004
#define RT_RXC_APM              0x00000002
#define RT_RXC_AAP              0x00000001
/* 16-byte FIFO threshold, the ring length, 1 KB bursts, no wrap */
#define RX_CONFIG_DEFAULT       ((RX_BUFFER_SHIFT << 11) | (6 << 8) | RT_RXC_WRAP)
/* 1 KB bursts */
#define TX_CONFIG               (6 << 8)

#define RT_CONFIG1_LED1         0x80
#define RT_CONFIG1_LED0         0x40
#define RT_CONFIG1_DVRLOAD      0x20
#define RT_CONFIG1_LWACT        0x10
#define RT_CONFIG4_RXFIFOAC     0x80
#define RT_CONFIG5_LDPS         0x04

#define ETH_HEADER_LENGTH       14
#define MAXIMUM_FRAME_SIZE      1514
#define MINIMUM_FRAME_SIZE      60
#define MAXIMUM_MULTICAST_ADDRESSES 16
#define RECV_CRC_LENGTH         4
#define DCBBA_TAG               'abBD'
#define DRIVER_VERSION          1

typedef struct _DCBBA_ADAPTER
{
    NDIS_HANDLE MiniportAdapterHandle;
    NDIS_SPIN_LOCK Lock;
    NDIS_MINIPORT_INTERRUPT Interrupt;
    BOOLEAN InterruptRegistered;
    BOOLEAN HardwareReady;

    UCHAR PermanentMacAddress[ETH_LENGTH_OF_ADDRESS];
    UCHAR CurrentMacAddress[ETH_LENGTH_OF_ADDRESS];
    UCHAR MulticastList[MAXIMUM_MULTICAST_ADDRESSES][ETH_LENGTH_OF_ADDRESS];

    USHORT CurrentRx;           /* Read position in the ring (wraps at 64 KB) */
    UCHAR CurrentTxDesc;
    UCHAR DirtyTxDesc;
    BOOLEAN TxFull;

    ULONG PacketFilter;
    ULONG MediaState;
    ULONG LinkSpeedMbps;
    BOOLEAN LinkChange;
    USHORT InterruptPending;

    ULONG ReceiveOk;
    ULONG TransmitOk;
    ULONG ReceiveError;
    ULONG TransmitError;
    ULONG ReceiveNoBufferSpace;
    ULONG ReceiveCrcError;
    ULONG ReceiveAlignmentError;
    ULONG RingResets;

    /* Frames between RAM and the bridge's memory, 32-bit aligned */
    ULONG Frame[(MAXIMUM_FRAME_SIZE + RECV_CRC_LENGTH + 3) / 4 + 1];
} DCBBA_ADAPTER, *PDCBBA_ADAPTER;

/* G2 ACCESS ******************************************************************/

/* KallistiOS g2_lock: no access while the SH-4 or G2 FIFO holds writes */
FORCEINLINE
VOID
DcBbaG2Wait(VOID)
{
    while (*G2_FIFO_STATUS & G2_FIFO_BUSY)
        ;
}

FORCEINLINE UCHAR DcBbaRead8(ULONG_PTR Address)
{
    DcBbaG2Wait();
    return *(volatile UCHAR *)Address;
}

FORCEINLINE USHORT DcBbaRead16(ULONG_PTR Address)
{
    DcBbaG2Wait();
    return *(volatile USHORT *)Address;
}

FORCEINLINE ULONG DcBbaRead32(ULONG_PTR Address)
{
    DcBbaG2Wait();
    return *(volatile ULONG *)Address;
}

FORCEINLINE VOID DcBbaWrite8(ULONG_PTR Address, UCHAR Value)
{
    DcBbaG2Wait();
    *(volatile UCHAR *)Address = Value;
}

FORCEINLINE VOID DcBbaWrite16(ULONG_PTR Address, USHORT Value)
{
    DcBbaG2Wait();
    *(volatile USHORT *)Address = Value;
}

FORCEINLINE VOID DcBbaWrite32(ULONG_PTR Address, ULONG Value)
{
    DcBbaG2Wait();
    *(volatile ULONG *)Address = Value;
}

/* Bridge memory to RAM, Count 32-bit words */
static
VOID
DcBbaReadBlock(
    _Out_writes_(Count) PULONG Output,
    _In_ ULONG_PTR Address,
    _In_ ULONG Count)
{
    volatile ULONG *Input = (volatile ULONG *)Address;

    DcBbaG2Wait();
    while (Count--)
        *Output++ = *Input++;
}

/* RAM to bridge memory: the FIFO emptied every 8 words */
static
VOID
DcBbaWriteBlock(
    _In_reads_(Count) const ULONG *Input,
    _In_ ULONG_PTR Address,
    _In_ ULONG Count)
{
    volatile ULONG *Output = (volatile ULONG *)Address;
    ULONG i;

    for (i = 0; i < Count; i++)
    {
        if (!(i % 8))
            DcBbaG2Wait();
        *Output++ = *Input++;
    }
}

/* HARDWARE *******************************************************************/

/* The bridge identifies itself with "GAPSPCI_BRIDGE_2" */
static
BOOLEAN
DcBbaDetect(VOID)
{
    static const CHAR Signature[] = "GAPSPCI_BRIDGE_2";
    ULONG i;

    for (i = 0; i < 16; i++)
    {
        if (DcBbaRead8(GAPS_REG(0x1400 + i)) != (UCHAR)Signature[i])
            return FALSE;
    }
    return TRUE;
}

static
NDIS_STATUS
DcBbaInitializeBridge(VOID)
{
    ULONG Wait;

    /* Off first, then on, and wait for it to answer */
    DcBbaWrite32(GAPS_REG(0x1414), 0x00000000);
    DcBbaWrite32(GAPS_REG(0x1418), 0x5A14A501);
    DcBbaWrite32(GAPS_REG(0x1418), 0x5A14A501);
    for (Wait = 0; Wait < 10000 && !(DcBbaRead32(GAPS_REG(0x1418)) & 1); Wait++)
        NdisStallExecution(1);
    if (!(DcBbaRead32(GAPS_REG(0x1418)) & 1))
    {
        DPRINT1("DcBba: the GAPS PCI bridge does not answer\n");
        return NDIS_STATUS_ADAPTER_NOT_FOUND;
    }

    /* The window of the chip's bus master transfers: the bridge's memory */
    DcBbaWrite32(GAPS_REG(0x1420), 0x01000000);
    DcBbaWrite32(GAPS_REG(0x1424), 0x01000000);
    DcBbaWrite32(GAPS_REG(0x1428), RTL_MEM);
    DcBbaWrite32(GAPS_REG(0x142C), RTL_MEM + RTL_MEM_SIZE);
    DcBbaWrite32(GAPS_REG(0x1414), 0x00000001);     /* Interrupt enable */
    DcBbaWrite32(GAPS_REG(0x1434), 0x00000001);

    /* The RTL8139C's PCI configuration space: status, bus master address,
       interrupt line, latency, command (I/O, memory and bus master), the
       memory BAR */
    DcBbaWrite16(GAPS_REG(0x1606), 0xF900);
    DcBbaWrite32(GAPS_REG(0x1630), 0x00000000);
    DcBbaWrite8(GAPS_REG(0x163C), 0x00);
    DcBbaWrite8(GAPS_REG(0x160D), 0xF0);
    DcBbaWrite16(GAPS_REG(0x1604), DcBbaRead16(GAPS_REG(0x1604)) | 0x6);
    DcBbaWrite32(GAPS_REG(0x1614), 0x01000000);
    if (DcBbaRead8(GAPS_REG(0x1650)) & 0x1)
        DcBbaWrite16(GAPS_REG(0x1654), (DcBbaRead16(GAPS_REG(0x1654)) & 0xFFFC) | 0x8000);
    DcBbaWrite32(GAPS_REG(0x1414), 0x00000001);

    /* Clear the bridge's memory */
    {
        static const ULONG Zero[8];
        ULONG Offset;

        for (Offset = 0; Offset < RTL_MEM_SIZE; Offset += sizeof(Zero))
            DcBbaWriteBlock(Zero, RTL_MEM_P2 + Offset, ARRAYSIZE(Zero));
    }

    /* The bridge's check of its set-up ("SEGA" and two patterns) */
    if (DcBbaRead32(GAPS_REG(0x141C)) == 0x41474553)
    {
        DcBbaWrite32(GAPS_REG(0x141C), 0x55AAFF00);
        if (DcBbaRead32(GAPS_REG(0x141C)) == 0x55AAFF00)
        {
            DcBbaWrite32(GAPS_REG(0x141C), 0xAA5500FF);
            if (DcBbaRead32(GAPS_REG(0x141C)) == 0xAA5500FF)
            {
                DcBbaWrite32(GAPS_REG(0x141C), 0x41474553);
                return NDIS_STATUS_SUCCESS;
            }
        }
    }
    DPRINT1("DcBba: the GAPS PCI bridge set-up failed\n");
    return NDIS_STATUS_HARD_ERRORS;
}

static
NDIS_STATUS
DcBbaResetChip(VOID)
{
    ULONG Wait;

    DcBbaWrite8(NIC(RT_CHIPCMD), RT_CMD_RESET);
    for (Wait = 0; Wait < 1000; Wait++)
    {
        if (!(DcBbaRead8(NIC(RT_CHIPCMD)) & RT_CMD_RESET))
            return NDIS_STATUS_SUCCESS;
        NdisStallExecution(1000);
    }
    DPRINT1("DcBba: the RTL8139C does not come out of reset\n");
    return NDIS_STATUS_HARD_ERRORS;
}

static
ULONG
DcBbaReceiveConfig(
    _In_ PDCBBA_ADAPTER Adapter)
{
    ULONG Config = RX_CONFIG_DEFAULT;

    if (Adapter->PacketFilter & NDIS_PACKET_TYPE_DIRECTED)
        Config |= RT_RXC_APM;
    if (Adapter->PacketFilter & (NDIS_PACKET_TYPE_MULTICAST | NDIS_PACKET_TYPE_ALL_MULTICAST))
        Config |= RT_RXC_AM;
    if (Adapter->PacketFilter & NDIS_PACKET_TYPE_BROADCAST)
        Config |= RT_RXC_AB;
    if (Adapter->PacketFilter & NDIS_PACKET_TYPE_PROMISCUOUS)
        Config |= RT_RXC_AAP | RT_RXC_AM | RT_RXC_AB | RT_RXC_APM;
    return Config;
}

static
VOID
DcBbaApplyPacketFilter(
    _In_ PDCBBA_ADAPTER Adapter)
{
    ULONG Multicast;

    /* No hash filter: all multicast frames, or none */
    Multicast = (Adapter->PacketFilter & (NDIS_PACKET_TYPE_MULTICAST |
                                          NDIS_PACKET_TYPE_ALL_MULTICAST |
                                          NDIS_PACKET_TYPE_PROMISCUOUS)) ? 0xFFFFFFFF : 0;
    DcBbaWrite32(NIC(RT_MAR0), Multicast);
    DcBbaWrite32(NIC(RT_MAR4), Multicast);
    DcBbaWrite32(NIC(RT_RXCONFIG), DcBbaReceiveConfig(Adapter));
}

static
VOID
DcBbaUpdateLinkStatus(
    _In_ PDCBBA_ADAPTER Adapter)
{
    ULONG MediaState;

    MediaState = (DcBbaRead16(NIC(RT_MII_BMSR)) & RT_MII_LINK) ?
                 NdisMediaStateConnected : NdisMediaStateDisconnected;
    Adapter->LinkSpeedMbps = (DcBbaRead8(NIC(RT_MEDIASTATUS)) & RT_MEDIA_SPEED_10) ? 10 : 100;
    if (MediaState != Adapter->MediaState)
    {
        Adapter->MediaState = MediaState;
        Adapter->LinkChange = TRUE;
    }
}

/* KallistiOS bba_hw_init, without the interrupt (enabled once connected) */
static
NDIS_STATUS
DcBbaInitializeChip(
    _In_ PDCBBA_ADAPTER Adapter)
{
    NDIS_STATUS Status;
    ULONG Value, i;

    Status = DcBbaInitializeBridge();
    if (Status != NDIS_STATUS_SUCCESS)
        return Status;

    /* The MAC address, from the EEPROM at reset */
    Value = DcBbaRead32(NIC(RT_IDR0));
    Adapter->PermanentMacAddress[0] = (UCHAR)Value;
    Adapter->PermanentMacAddress[1] = (UCHAR)(Value >> 8);
    Adapter->PermanentMacAddress[2] = (UCHAR)(Value >> 16);
    Adapter->PermanentMacAddress[3] = (UCHAR)(Value >> 24);
    Value = DcBbaRead32(NIC(RT_IDR0 + 4));
    Adapter->PermanentMacAddress[4] = (UCHAR)Value;
    Adapter->PermanentMacAddress[5] = (UCHAR)(Value >> 8);
    NdisMoveMemory(Adapter->CurrentMacAddress, Adapter->PermanentMacAddress,
                   ETH_LENGTH_OF_ADDRESS);

    Status = DcBbaResetChip();
    if (Status != NDIS_STATUS_SUCCESS)
        return Status;

    /* The receive ring and the transmit buffers, in the bridge's memory */
    DcBbaWrite32(NIC(RT_RXBUF), RTL_MEM);
    for (i = 0; i < TX_DESC_COUNT; i++)
        DcBbaWrite32(NIC(RT_TXADDR0 + i * 4), RTL_MEM + TX_BUFFER_OFFSET + i * TX_BUFFER_LENGTH);

    Status = DcBbaResetChip();
    if (Status != NDIS_STATUS_SUCCESS)
        return Status;

    /* The enable and multicast register checks of KallistiOS */
    DcBbaWrite8(NIC(RT_CHIPCMD), RT_CMD_RX_ENABLE);
    if (DcBbaRead8(NIC(RT_CHIPCMD)) == RT_CMD_RX_ENABLE)
    {
        DcBbaWrite8(NIC(RT_CHIPCMD), RT_CMD_TX_ENABLE);
        if (DcBbaRead8(NIC(RT_CHIPCMD)) == RT_CMD_TX_ENABLE)
            DcBbaWrite8(NIC(RT_CHIPCMD), 0);
    }
    DcBbaWrite32(NIC(RT_MAR0), 0x55AAFF00);
    DcBbaWrite32(NIC(RT_MAR4), 0xAA5500FF);
    if (DcBbaRead32(NIC(RT_MAR0)) == 0x55AAFF00 && DcBbaRead32(NIC(RT_MAR4)) == 0xAA5500FF)
    {
        DcBbaWrite8(NIC(RT_CHIPCMD), RT_CMD_RX_ENABLE | RT_CMD_TX_ENABLE);
        DcBbaWrite32(NIC(RT_MAR0), 0xFFFFFFFF);
        DcBbaWrite32(NIC(RT_MAR4), 0xFFFFFFFF);
    }

    DcBbaWrite16(NIC(RT_INTRMASK), 0);
    DcBbaWrite8(NIC(RT_CHIPCMD), RT_CMD_RX_ENABLE | RT_CMD_TX_ENABLE);
    DcBbaWrite32(NIC(RT_RXCONFIG), RX_CONFIG_DEFAULT);
    DcBbaWrite32(NIC(RT_TXCONFIG), TX_CONFIG);

    /* Configuration registers: driver loaded, receive FIFO overflow
       auto-clear, no link-down power saving */
    DcBbaWrite8(NIC(RT_CFG9346), 0xC0);
    DcBbaWrite8(NIC(RT_CONFIG1), (DcBbaRead8(NIC(RT_CONFIG1)) &
                                  ~(RT_CONFIG1_LWACT | RT_CONFIG1_LED0)) |
                                 RT_CONFIG1_DVRLOAD | RT_CONFIG1_LED1);
    DcBbaWrite8(NIC(RT_CONFIG4), DcBbaRead8(NIC(RT_CONFIG4)) | RT_CONFIG4_RXFIFOAC);
    DcBbaWrite8(NIC(RT_CONFIG5), DcBbaRead8(NIC(RT_CONFIG5)) | RT_CONFIG5_LDPS);
    DcBbaWrite8(NIC(RT_CFG9346), 0);

    DcBbaWrite32(NIC(RT_MAR0), 0);
    DcBbaWrite32(NIC(RT_MAR4), 0);
    DcBbaWrite16(NIC(RT_MULTIINTR), 0);
    DcBbaWrite16(NIC(RT_INTRSTATUS), 0xFFFF);
    DcBbaWrite32(NIC(RT_RXMISSED), 0);
    DcBbaWrite8(NIC(RT_CHIPCMD), RT_CMD_RX_ENABLE | RT_CMD_TX_ENABLE);

    /* Auto-negotiation: the link comes up later (a link change interrupt) */
    DcBbaWrite16(NIC(RT_MII_BMCR), RT_MII_RESET | RT_MII_AN_ENABLE | RT_MII_AN_START);

    Adapter->CurrentRx = 0;
    Adapter->CurrentTxDesc = 0;
    Adapter->DirtyTxDesc = 0;
    Adapter->TxFull = FALSE;

    /* Directed and broadcast frames until NDIS sets the filter */
    Adapter->PacketFilter = NDIS_PACKET_TYPE_DIRECTED | NDIS_PACKET_TYPE_BROADCAST;
    DcBbaApplyPacketFilter(Adapter);
    return NDIS_STATUS_SUCCESS;
}

/* KallistiOS rx_reset: after a bad frame or a ring overflow, start the
   ring again at the chip's write position */
static
VOID
DcBbaResetReceive(
    _In_ PDCBBA_ADAPTER Adapter)
{
    ULONG Config = DcBbaReceiveConfig(Adapter);
    ULONG Wait;

    Adapter->RingResets++;
    Adapter->CurrentRx = DcBbaRead16(NIC(RT_RXBUFHEAD));
    DcBbaWrite16(NIC(RT_RXBUFTAIL), (USHORT)(Adapter->CurrentRx - 16));
    Adapter->CurrentRx = 0;
    DcBbaWrite8(NIC(RT_CHIPCMD), RT_CMD_TX_ENABLE);
    DcBbaWrite32(NIC(RT_RXCONFIG), Config);
    for (Wait = 0; Wait < 1000 && !(DcBbaRead8(NIC(RT_CHIPCMD)) & RT_CMD_RX_ENABLE); Wait++)
        DcBbaWrite8(NIC(RT_CHIPCMD), RT_CMD_TX_ENABLE | RT_CMD_RX_ENABLE);
    DcBbaWrite32(NIC(RT_RXCONFIG), Config);
    DcBbaWrite16(NIC(RT_INTRSTATUS), 0xFFFF);
}

/* RECEIVE AND SEND ***********************************************************/

static
VOID
DcBbaReceive(
    _In_ PDCBBA_ADAPTER Adapter)
{
    ULONG Header, Size, Status, Offset, Length;
    BOOLEAN Indicated = FALSE;

    while (!(DcBbaRead8(NIC(RT_CHIPCMD)) & RT_CMD_RX_BUF_EMPTY))
    {
        Offset = Adapter->CurrentRx % RX_BUFFER_LENGTH;
        Header = DcBbaRead32(RTL_MEM_P2 + Offset);
        Status = Header & 0xFFFF;
        Size = Header >> 16;                /* With the CRC */

        /* The chip is still writing this frame (early receive) */
        if (Size == 0xFFF0)
            break;

        if (!(Status & RT_RX_STATUS_OK) || Size < MINIMUM_FRAME_SIZE ||
            Size > MAXIMUM_FRAME_SIZE + RECV_CRC_LENGTH)
        {
            if (Status & RT_RX_FRAME_ALIGN)
                Adapter->ReceiveAlignmentError++;
            else if (Status & RT_RX_CRC_ERR)
                Adapter->ReceiveCrcError++;
            Adapter->ReceiveError++;
            if (Adapter->ReceiveError <= 8)
                DPRINT1("DcBba: bad frame at %lx (status %04lx, size %lu): ring reset\n",
                        Offset, Status, Size);
            DcBbaResetReceive(Adapter);
            break;
        }

        /* The frame follows its header, 32-bit aligned; no wrap mode: a
           frame at the end of the ring runs on past it */
        Length = Size - RECV_CRC_LENGTH;
        DcBbaReadBlock(Adapter->Frame, RTL_MEM_P2 + Offset + 4, (Length + 3) / 4);

        NdisMEthIndicateReceive(Adapter->MiniportAdapterHandle,
                                NULL,
                                (PCHAR)Adapter->Frame,
                                ETH_HEADER_LENGTH,
                                (PUCHAR)Adapter->Frame + ETH_HEADER_LENGTH,
                                Length - ETH_HEADER_LENGTH,
                                Length - ETH_HEADER_LENGTH);
        Indicated = TRUE;
        Adapter->ReceiveOk++;

        /* Tell the chip how far the ring is read */
        Adapter->CurrentRx = (USHORT)((Adapter->CurrentRx + Size + 4 + 3) & ~3);
        DcBbaWrite16(NIC(RT_RXBUFTAIL),
                     (USHORT)((Adapter->CurrentRx - 16) & (RX_BUFFER_LENGTH - 1)));
    }

    if (Indicated)
        NdisMEthIndicateReceiveComplete(Adapter->MiniportAdapterHandle);
}

static
VOID
DcBbaTransmitDone(
    _In_ PDCBBA_ADAPTER Adapter)
{
    ULONG TxStatus;

    while (Adapter->TxFull || Adapter->DirtyTxDesc != Adapter->CurrentTxDesc)
    {
        TxStatus = DcBbaRead32(NIC(RT_TXSTATUS0 + Adapter->DirtyTxDesc * 4));
        if (!(TxStatus & (RT_TX_STATUS_OK | RT_TX_UNDERRUN | RT_TX_ABORTED)))
            break;
        if (TxStatus & RT_TX_STATUS_OK)
            Adapter->TransmitOk++;
        else
            Adapter->TransmitError++;
        Adapter->DirtyTxDesc = (Adapter->DirtyTxDesc + 1) % TX_DESC_COUNT;
        Adapter->TxFull = FALSE;
    }
}

static
NDIS_STATUS
NTAPI
MiniportSend(
    _In_ NDIS_HANDLE MiniportAdapterContext,
    _In_ PNDIS_PACKET Packet,
    _In_ UINT Flags)
{
    PDCBBA_ADAPTER Adapter = (PDCBBA_ADAPTER)MiniportAdapterContext;
    PNDIS_BUFFER Buffer;
    PVOID Address;
    UINT Length, Total, Copied = 0;
    PUCHAR Frame = (PUCHAR)Adapter->Frame;
    UCHAR Desc;

    UNREFERENCED_PARAMETER(Flags);

    NdisAcquireSpinLock(&Adapter->Lock);

    /* The descriptors complete in order: reclaim what is done */
    DcBbaTransmitDone(Adapter);
    if (Adapter->TxFull)
    {
        NdisReleaseSpinLock(&Adapter->Lock);
        return NDIS_STATUS_RESOURCES;
    }

    NdisQueryPacket(Packet, NULL, NULL, &Buffer, &Total);
    if (Total > MAXIMUM_FRAME_SIZE)
    {
        NdisReleaseSpinLock(&Adapter->Lock);
        return NDIS_STATUS_INVALID_PACKET;
    }
    while (Buffer)
    {
        NdisQueryBufferSafe(Buffer, &Address, &Length, NormalPagePriority);
        if (!Address)
        {
            NdisReleaseSpinLock(&Adapter->Lock);
            return NDIS_STATUS_RESOURCES;
        }
        if (Copied + Length > MAXIMUM_FRAME_SIZE)
            Length = MAXIMUM_FRAME_SIZE - Copied;
        NdisMoveMemory(Frame + Copied, Address, Length);
        Copied += Length;
        NdisGetNextBuffer(Buffer, &Buffer);
    }

    /* Runts are padded with zeros */
    if (Copied < MINIMUM_FRAME_SIZE)
    {
        NdisZeroMemory(Frame + Copied, MINIMUM_FRAME_SIZE - Copied);
        Copied = MINIMUM_FRAME_SIZE;
    }

    Desc = Adapter->CurrentTxDesc;
    DcBbaWriteBlock(Adapter->Frame, RTL_MEM_P2 + TX_BUFFER_OFFSET + Desc * TX_BUFFER_LENGTH,
                    (Copied + 3) / 4);
    DcBbaWrite32(NIC(RT_TXSTATUS0 + Desc * 4), Copied);

    Adapter->CurrentTxDesc = (Desc + 1) % TX_DESC_COUNT;
    if (Adapter->CurrentTxDesc == Adapter->DirtyTxDesc)
        Adapter->TxFull = TRUE;

    NdisReleaseSpinLock(&Adapter->Lock);
    return NDIS_STATUS_SUCCESS;
}

/* INTERRUPT ******************************************************************/

static
VOID
NTAPI
MiniportISR(
    _Out_ PBOOLEAN InterruptRecognized,
    _Out_ PBOOLEAN QueueMiniportHandleInterrupt,
    _In_ NDIS_HANDLE MiniportAdapterContext)
{
    PDCBBA_ADAPTER Adapter = (PDCBBA_ADAPTER)MiniportAdapterContext;
    USHORT Status;

    Status = DcBbaRead16(NIC(RT_INTRSTATUS));
    if (!Status || Status == 0xFFFF || !Adapter->HardwareReady)
    {
        /* The event register still needs clearing */
        *ASIC_ACK_B = ASIC_B_EXP_PCI;
        *InterruptRecognized = FALSE;
        *QueueMiniportHandleInterrupt = FALSE;
        return;
    }

    /* Acknowledge all but the overflows, which clear once the ring has
       been read (the DPC); then the system ASIC's event */
    Adapter->InterruptPending |= Status;
    DcBbaWrite16(NIC(RT_INTRSTATUS), Status & ~RT_INT_OVERFLOWS);
    if (Status & RT_INT_OVERFLOWS)
        DcBbaWrite16(NIC(RT_INTRMASK), DCBBA_INTERRUPT_MASK & ~RT_INT_OVERFLOWS);
    *ASIC_ACK_B = ASIC_B_EXP_PCI;

    *InterruptRecognized = TRUE;
    *QueueMiniportHandleInterrupt = TRUE;
}

static
VOID
NTAPI
MiniportHandleInterrupt(
    _In_ NDIS_HANDLE MiniportAdapterContext)
{
    PDCBBA_ADAPTER Adapter = (PDCBBA_ADAPTER)MiniportAdapterContext;
    USHORT Pending;

    NdisDprAcquireSpinLock(&Adapter->Lock);
    Pending = Adapter->InterruptPending;
    Adapter->InterruptPending = 0;

    if (Pending & RT_INT_LINK_CHANGE)
        DcBbaUpdateLinkStatus(Adapter);
    if (Adapter->LinkChange)
    {
        Adapter->LinkChange = FALSE;
        DPRINT1("DcBba: link %s, %lu Mbps\n",
                Adapter->MediaState == NdisMediaStateConnected ? "up" : "down",
                Adapter->LinkSpeedMbps);
        if (Adapter->MediaState == NdisMediaStateDisconnected)
        {
            /* KallistiOS: negotiate again */
            DcBbaWrite16(NIC(RT_MII_BMCR), RT_MII_RESET | RT_MII_AN_ENABLE | RT_MII_AN_START);
        }
        NdisDprReleaseSpinLock(&Adapter->Lock);
        NdisMIndicateStatus(Adapter->MiniportAdapterHandle,
                            Adapter->MediaState == NdisMediaStateConnected ?
                                NDIS_STATUS_MEDIA_CONNECT : NDIS_STATUS_MEDIA_DISCONNECT,
                            NULL,
                            0);
        NdisMIndicateStatusComplete(Adapter->MiniportAdapterHandle);
        NdisDprAcquireSpinLock(&Adapter->Lock);
    }

    if (Pending & (RT_INT_TX_OK | RT_INT_TX_ERR))
        DcBbaTransmitDone(Adapter);

    if (Pending & (RT_INT_RX_OK | RT_INT_RX_ERR | RT_INT_OVERFLOWS))
    {
        if ((Pending & RT_INT_RXBUF_OVERFLOW) && Adapter->ReceiveNoBufferSpace++ < 8)
            DPRINT1("DcBba: receive ring overflow\n");
        NdisDprReleaseSpinLock(&Adapter->Lock);
        DcBbaReceive(Adapter);
        NdisDprAcquireSpinLock(&Adapter->Lock);
        if (Pending & RT_INT_OVERFLOWS)
        {
            DcBbaWrite16(NIC(RT_INTRSTATUS), RT_INT_OVERFLOWS);
            DcBbaWrite16(NIC(RT_INTRMASK), DCBBA_INTERRUPT_MASK);
        }
    }

    if ((Pending & RT_INT_PCIERR) && Adapter->TransmitError++ < 8)
        DPRINT1("DcBba: PCI bus error\n");

    NdisDprReleaseSpinLock(&Adapter->Lock);
}

/* INFORMATION ****************************************************************/

static const NDIS_OID SupportedOidList[] =
{
    OID_GEN_SUPPORTED_LIST,
    OID_GEN_HARDWARE_STATUS,
    OID_GEN_MEDIA_SUPPORTED,
    OID_GEN_MEDIA_IN_USE,
    OID_GEN_MAXIMUM_LOOKAHEAD,
    OID_GEN_MAXIMUM_FRAME_SIZE,
    OID_GEN_LINK_SPEED,
    OID_GEN_TRANSMIT_BUFFER_SPACE,
    OID_GEN_RECEIVE_BUFFER_SPACE,
    OID_GEN_RECEIVE_BLOCK_SIZE,
    OID_GEN_TRANSMIT_BLOCK_SIZE,
    OID_GEN_VENDOR_ID,
    OID_GEN_VENDOR_DESCRIPTION,
    OID_GEN_VENDOR_DRIVER_VERSION,
    OID_GEN_CURRENT_PACKET_FILTER,
    OID_GEN_CURRENT_LOOKAHEAD,
    OID_GEN_DRIVER_VERSION,
    OID_GEN_MAXIMUM_TOTAL_SIZE,
    OID_GEN_MAC_OPTIONS,
    OID_GEN_MEDIA_CONNECT_STATUS,
    OID_GEN_MAXIMUM_SEND_PACKETS,
    OID_GEN_XMIT_OK,
    OID_GEN_RCV_OK,
    OID_GEN_XMIT_ERROR,
    OID_GEN_RCV_ERROR,
    OID_GEN_RCV_NO_BUFFER,
    OID_GEN_RCV_CRC_ERROR,
    OID_802_3_PERMANENT_ADDRESS,
    OID_802_3_CURRENT_ADDRESS,
    OID_802_3_MULTICAST_LIST,
    OID_802_3_MAXIMUM_LIST_SIZE,
    OID_802_3_RCV_ERROR_ALIGNMENT,
    OID_802_3_XMIT_ONE_COLLISION,
    OID_802_3_XMIT_MORE_COLLISIONS,
    OID_GEN_PHYSICAL_MEDIUM
};

static
NDIS_STATUS
NTAPI
MiniportQueryInformation(
    _In_ NDIS_HANDLE MiniportAdapterContext,
    _In_ NDIS_OID Oid,
    _In_ PVOID InformationBuffer,
    _In_ ULONG InformationBufferLength,
    _Out_ PULONG BytesWritten,
    _Out_ PULONG BytesNeeded)
{
    PDCBBA_ADAPTER Adapter = (PDCBBA_ADAPTER)MiniportAdapterContext;
    static const NDIS_MEDIUM Medium = NdisMedium802_3;
    static const CHAR VendorDescription[] = "Dreamcast Broadband Adapter (RTL8139C)";
    static const USHORT DriverVersion = (NDIS_MINIPORT_MAJOR_VERSION << 8) +
                                        NDIS_MINIPORT_MINOR_VERSION;
    const VOID *Source;
    ULONG Value = 0, Length = sizeof(ULONG);
    NDIS_STATUS Status = NDIS_STATUS_SUCCESS;

    Source = &Value;
    NdisAcquireSpinLock(&Adapter->Lock);
    switch (Oid)
    {
        case OID_GEN_SUPPORTED_LIST:
            Source = SupportedOidList;
            Length = sizeof(SupportedOidList);
            break;
        case OID_GEN_CURRENT_PACKET_FILTER:
            Value = Adapter->PacketFilter;
            break;
        case OID_GEN_HARDWARE_STATUS:
            Value = NdisHardwareStatusReady;
            break;
        case OID_GEN_MEDIA_SUPPORTED:
        case OID_GEN_MEDIA_IN_USE:
            Source = &Medium;
            Length = sizeof(Medium);
            break;
        case OID_GEN_RECEIVE_BLOCK_SIZE:
        case OID_GEN_TRANSMIT_BLOCK_SIZE:
        case OID_GEN_CURRENT_LOOKAHEAD:
        case OID_GEN_MAXIMUM_LOOKAHEAD:
        case OID_GEN_MAXIMUM_FRAME_SIZE:
            Value = MAXIMUM_FRAME_SIZE - ETH_HEADER_LENGTH;
            break;
        case OID_GEN_LINK_SPEED:
            Value = Adapter->LinkSpeedMbps * 10000;     /* 100 bps units */
            break;
        case OID_GEN_TRANSMIT_BUFFER_SPACE:
            Value = TX_BUFFER_LENGTH * TX_DESC_COUNT;
            break;
        case OID_GEN_RECEIVE_BUFFER_SPACE:
            Value = RX_BUFFER_LENGTH;
            break;
        case OID_GEN_VENDOR_ID:
            Value = (Adapter->PermanentMacAddress[0] << 16) |
                    (Adapter->PermanentMacAddress[1] << 8) |
                    Adapter->PermanentMacAddress[2];
            break;
        case OID_GEN_VENDOR_DESCRIPTION:
            Source = VendorDescription;
            Length = sizeof(VendorDescription);
            break;
        case OID_GEN_VENDOR_DRIVER_VERSION:
            Value = DRIVER_VERSION;
            break;
        case OID_GEN_DRIVER_VERSION:
            Source = &DriverVersion;
            Length = sizeof(DriverVersion);
            break;
        case OID_GEN_MAXIMUM_TOTAL_SIZE:
            Value = MAXIMUM_FRAME_SIZE;
            break;
        case OID_GEN_MAC_OPTIONS:
            Value = NDIS_MAC_OPTION_RECEIVE_SERIALIZED |
                    NDIS_MAC_OPTION_COPY_LOOKAHEAD_DATA |
                    NDIS_MAC_OPTION_TRANSFERS_NOT_PEND |
                    NDIS_MAC_OPTION_NO_LOOPBACK;
            break;
        case OID_GEN_MEDIA_CONNECT_STATUS:
            Value = Adapter->MediaState;
            break;
        case OID_GEN_MAXIMUM_SEND_PACKETS:
            Value = 1;
            break;
        case OID_802_3_CURRENT_ADDRESS:
            Source = Adapter->CurrentMacAddress;
            Length = ETH_LENGTH_OF_ADDRESS;
            break;
        case OID_802_3_PERMANENT_ADDRESS:
            Source = Adapter->PermanentMacAddress;
            Length = ETH_LENGTH_OF_ADDRESS;
            break;
        case OID_802_3_MAXIMUM_LIST_SIZE:
            Value = MAXIMUM_MULTICAST_ADDRESSES;
            break;
        case OID_GEN_PHYSICAL_MEDIUM:
            Value = NdisPhysicalMedium802_3;
            break;
        case OID_GEN_XMIT_OK:
            Value = Adapter->TransmitOk;
            break;
        case OID_GEN_RCV_OK:
            Value = Adapter->ReceiveOk;
            break;
        case OID_GEN_XMIT_ERROR:
            Value = Adapter->TransmitError;
            break;
        case OID_GEN_RCV_ERROR:
            Value = Adapter->ReceiveError;
            break;
        case OID_GEN_RCV_NO_BUFFER:
            Value = Adapter->ReceiveNoBufferSpace;
            break;
        case OID_GEN_RCV_CRC_ERROR:
            Value = Adapter->ReceiveCrcError;
            break;
        case OID_802_3_RCV_ERROR_ALIGNMENT:
            Value = Adapter->ReceiveAlignmentError;
            break;
        case OID_802_3_XMIT_ONE_COLLISION:
        case OID_802_3_XMIT_MORE_COLLISIONS:
            Value = 0;
            break;
        default:
            Status = NDIS_STATUS_NOT_SUPPORTED;
            break;
    }

    if (Status == NDIS_STATUS_SUCCESS)
    {
        if (Length > InformationBufferLength)
        {
            *BytesNeeded = Length;
            *BytesWritten = 0;
            Status = NDIS_STATUS_INVALID_LENGTH;
        }
        else
        {
            NdisMoveMemory(InformationBuffer, Source, Length);
            *BytesWritten = Length;
            *BytesNeeded = Length;
        }
    }
    else
    {
        *BytesWritten = 0;
        *BytesNeeded = 0;
    }
    NdisReleaseSpinLock(&Adapter->Lock);
    return Status;
}

static
NDIS_STATUS
NTAPI
MiniportSetInformation(
    _In_ NDIS_HANDLE MiniportAdapterContext,
    _In_ NDIS_OID Oid,
    _In_ PVOID InformationBuffer,
    _In_ ULONG InformationBufferLength,
    _Out_ PULONG BytesRead,
    _Out_ PULONG BytesNeeded)
{
    PDCBBA_ADAPTER Adapter = (PDCBBA_ADAPTER)MiniportAdapterContext;
    NDIS_STATUS Status = NDIS_STATUS_SUCCESS;
    ULONG Value;

    *BytesRead = 0;
    *BytesNeeded = 0;
    NdisAcquireSpinLock(&Adapter->Lock);
    switch (Oid)
    {
        case OID_GEN_CURRENT_PACKET_FILTER:
            if (InformationBufferLength < sizeof(ULONG))
            {
                *BytesNeeded = sizeof(ULONG);
                Status = NDIS_STATUS_INVALID_LENGTH;
                break;
            }
            NdisMoveMemory(&Value, InformationBuffer, sizeof(ULONG));
            if (Value & (NDIS_PACKET_TYPE_ALL_FUNCTIONAL | NDIS_PACKET_TYPE_FUNCTIONAL |
                         NDIS_PACKET_TYPE_GROUP | NDIS_PACKET_TYPE_MAC_FRAME |
                         NDIS_PACKET_TYPE_SMT | NDIS_PACKET_TYPE_SOURCE_ROUTING))
            {
                *BytesRead = sizeof(ULONG);
                *BytesNeeded = sizeof(ULONG);
                Status = NDIS_STATUS_NOT_SUPPORTED;
                break;
            }
            Adapter->PacketFilter = Value;
            DcBbaApplyPacketFilter(Adapter);
            break;
        case OID_GEN_CURRENT_LOOKAHEAD:
            if (InformationBufferLength < sizeof(ULONG))
            {
                *BytesNeeded = sizeof(ULONG);
                Status = NDIS_STATUS_INVALID_LENGTH;
                break;
            }
            NdisMoveMemory(&Value, InformationBuffer, sizeof(ULONG));
            if (Value > MAXIMUM_FRAME_SIZE - ETH_HEADER_LENGTH)
                Status = NDIS_STATUS_INVALID_DATA;
            break;
        case OID_802_3_MULTICAST_LIST:
            if (InformationBufferLength % ETH_LENGTH_OF_ADDRESS ||
                InformationBufferLength / ETH_LENGTH_OF_ADDRESS > MAXIMUM_MULTICAST_ADDRESSES)
            {
                *BytesNeeded = MAXIMUM_MULTICAST_ADDRESSES * ETH_LENGTH_OF_ADDRESS;
                Status = NDIS_STATUS_INVALID_LENGTH;
                break;
            }
            /* Kept for the query; the chip takes all multicast frames when
               the filter asks for them (no hash) */
            NdisMoveMemory(Adapter->MulticastList, InformationBuffer, InformationBufferLength);
            break;
        default:
            Status = NDIS_STATUS_NOT_SUPPORTED;
            break;
    }
    if (Status == NDIS_STATUS_SUCCESS)
        *BytesRead = InformationBufferLength;
    NdisReleaseSpinLock(&Adapter->Lock);
    return Status;
}

/* INITIALIZATION *************************************************************/

static
NDIS_STATUS
NTAPI
MiniportReset(
    _Out_ PBOOLEAN AddressingReset,
    _In_ NDIS_HANDLE MiniportAdapterContext)
{
    UNREFERENCED_PARAMETER(MiniportAdapterContext);

    *AddressingReset = FALSE;
    return NDIS_STATUS_FAILURE;
}

static
VOID
DcBbaStopHardware(
    _In_ PDCBBA_ADAPTER Adapter)
{
    if (!Adapter->HardwareReady)
        return;
    Adapter->HardwareReady = FALSE;
    *ASIC_IRQ9_B &= ~ASIC_B_EXP_PCI;
    DcBbaWrite16(NIC(RT_INTRMASK), 0);
    DcBbaWrite32(NIC(RT_RXCONFIG), 0);
    DcBbaWrite8(NIC(RT_CHIPCMD), 0);
    DcBbaWrite16(NIC(RT_INTRSTATUS), 0xFFFF);
    *ASIC_ACK_B = ASIC_B_EXP_PCI;
}

static
VOID
NTAPI
MiniportHalt(
    _In_ NDIS_HANDLE MiniportAdapterContext)
{
    PDCBBA_ADAPTER Adapter = (PDCBBA_ADAPTER)MiniportAdapterContext;

    DcBbaStopHardware(Adapter);
    if (Adapter->InterruptRegistered)
        NdisMDeregisterInterrupt(&Adapter->Interrupt);
    NdisFreeSpinLock(&Adapter->Lock);
    NdisFreeMemory(Adapter, sizeof(*Adapter), 0);
}

static
NDIS_STATUS
NTAPI
MiniportInitialize(
    _Out_ PNDIS_STATUS OpenErrorStatus,
    _Out_ PUINT SelectedMediumIndex,
    _In_ PNDIS_MEDIUM MediumArray,
    _In_ UINT MediumArraySize,
    _In_ NDIS_HANDLE MiniportAdapterHandle,
    _In_ NDIS_HANDLE WrapperConfigurationContext)
{
    PDCBBA_ADAPTER Adapter;
    NDIS_STATUS Status;
    UINT i;

    UNREFERENCED_PARAMETER(OpenErrorStatus);
    UNREFERENCED_PARAMETER(WrapperConfigurationContext);

    for (i = 0; i < MediumArraySize; i++)
    {
        if (MediumArray[i] == NdisMedium802_3)
            break;
    }
    if (i == MediumArraySize)
        return NDIS_STATUS_UNSUPPORTED_MEDIA;
    *SelectedMediumIndex = i;

    if (!DcBbaDetect())
    {
        DPRINT1("DcBba: no Broadband Adapter (GAPS PCI bridge) on the G2 bus\n");
        return NDIS_STATUS_ADAPTER_NOT_FOUND;
    }

    Status = NdisAllocateMemoryWithTag((PVOID *)&Adapter, sizeof(*Adapter), DCBBA_TAG);
    if (Status != NDIS_STATUS_SUCCESS)
        return NDIS_STATUS_RESOURCES;
    NdisZeroMemory(Adapter, sizeof(*Adapter));
    Adapter->MiniportAdapterHandle = MiniportAdapterHandle;
    Adapter->MediaState = NdisMediaStateDisconnected;
    Adapter->LinkSpeedMbps = 100;
    NdisAllocateSpinLock(&Adapter->Lock);

    /* Not a bus master of system memory: frames are copied */
    NdisMSetAttributesEx(MiniportAdapterHandle, Adapter, 0, 0, NdisInterfaceInternal);

    Status = DcBbaInitializeChip(Adapter);
    if (Status != NDIS_STATUS_SUCCESS)
        goto Failed;

    Status = NdisMRegisterInterrupt(&Adapter->Interrupt,
                                    MiniportAdapterHandle,
                                    DCBBA_VECTOR,
                                    DCBBA_IRQL,
                                    TRUE,
                                    FALSE,
                                    NdisInterruptLevelSensitive);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        DPRINT1("DcBba: cannot connect the interrupt, status %lx\n", Status);
        goto Failed;
    }
    Adapter->InterruptRegistered = TRUE;

    /* Interrupts on: the chip's, the bridge's (set up), the system ASIC's */
    Adapter->HardwareReady = TRUE;
    DcBbaWrite16(NIC(RT_INTRSTATUS), 0xFFFF);
    *ASIC_ACK_B = ASIC_B_EXP_PCI;
    *ASIC_IRQ9_B |= ASIC_B_EXP_PCI;
    DcBbaWrite16(NIC(RT_INTRMASK), DCBBA_INTERRUPT_MASK);

    DcBbaUpdateLinkStatus(Adapter);
    Adapter->LinkChange = FALSE;
    DPRINT1("DcBba: Broadband Adapter, MAC %02x:%02x:%02x:%02x:%02x:%02x, link %s\n",
            Adapter->PermanentMacAddress[0], Adapter->PermanentMacAddress[1],
            Adapter->PermanentMacAddress[2], Adapter->PermanentMacAddress[3],
            Adapter->PermanentMacAddress[4], Adapter->PermanentMacAddress[5],
            Adapter->MediaState == NdisMediaStateConnected ? "up" : "down (negotiating)");
    return NDIS_STATUS_SUCCESS;

Failed:
    DcBbaStopHardware(Adapter);
    if (Adapter->InterruptRegistered)
        NdisMDeregisterInterrupt(&Adapter->Interrupt);
    NdisFreeSpinLock(&Adapter->Lock);
    NdisFreeMemory(Adapter, sizeof(*Adapter), 0);
    return Status;
}

NTSTATUS
NTAPI
DriverEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath)
{
    NDIS_MINIPORT_CHARACTERISTICS Characteristics;
    NDIS_HANDLE WrapperHandle;
    NDIS_STATUS Status;

    NdisZeroMemory(&Characteristics, sizeof(Characteristics));
    Characteristics.MajorNdisVersion = NDIS_MINIPORT_MAJOR_VERSION;
    Characteristics.MinorNdisVersion = NDIS_MINIPORT_MINOR_VERSION;
    Characteristics.HaltHandler = MiniportHalt;
    Characteristics.HandleInterruptHandler = MiniportHandleInterrupt;
    Characteristics.InitializeHandler = MiniportInitialize;
    Characteristics.ISRHandler = MiniportISR;
    Characteristics.QueryInformationHandler = MiniportQueryInformation;
    Characteristics.ResetHandler = MiniportReset;
    Characteristics.SendHandler = MiniportSend;
    Characteristics.SetInformationHandler = MiniportSetInformation;

    NdisMInitializeWrapper(&WrapperHandle, DriverObject, RegistryPath, NULL);
    if (!WrapperHandle)
        return NDIS_STATUS_FAILURE;

    Status = NdisMRegisterMiniport(WrapperHandle, &Characteristics, sizeof(Characteristics));
    if (Status != NDIS_STATUS_SUCCESS)
    {
        NdisTerminateWrapper(WrapperHandle, 0);
        return NDIS_STATUS_FAILURE;
    }
    return NDIS_STATUS_SUCCESS;
}

/* EOF */
