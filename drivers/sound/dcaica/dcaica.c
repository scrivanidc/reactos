/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Wave output on the AICA sound processor (NT4 sound driver)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The AICA register sequences (sound processor reset, channel set-up, key
 * on and off, play position, the volume table) follow KallistiOS,
 * kernel/arch/dreamcast/hardware/spu.c and sound/arm/aica.c:
 *     Copyright (C) 2000-2002 Megan Potter
 *     Copyright (C) 2023, 2024, 2026 Ruslan Rostovtsev
 *     Copyright (C) 2024 Stefanos Kornilios Mitsis Poiitidis
 * used under the KOS License (BSD-style; see the KallistiOS sources).
 *
 * The device is \Device\WaveOut0 (\\.\WaveOut0), the interface of the NT4
 * wave drivers (ntddsnd.h): the user-mode driver dcaica.drv (on mmebuddy)
 * opens it, sets the format with IOCTL_WAVE_SET_FORMAT and sends the
 * samples with WriteFileEx. Any PCM format of 8 or 16 bits, mono or
 * stereo, from 2000 to 48000 Hz, plays as it is: the AICA channels play
 * 16-bit samples at any rate (the frequency register), no conversion to a
 * fixed rate is needed.
 *
 * No ARM program: the SH-4 drives the channels itself, through the G2
 * bus. Each output channel (one for mono, two for stereo, panned full left
 * and full right) loops over a ring of 16384 16-bit samples in sound RAM.
 * A periodic timer DPC reads the play position, copies the queued writes
 * into the rings ahead of it (converted to 16-bit signed, deinterleaved)
 * and completes each write once all of it is in the ring; ahead of the
 * data it keeps the ring silent, so a stream that runs dry plays silence
 * and goes on with no stale samples. When the writer closes its handle,
 * what is in the ring still plays out before the channels stop.
 *
 * Positions are counted in samples since the stream started (ULONG,
 * compared by signed difference); a ring slot is position % 16384.
 */

#include <ntddk.h>
#include <ntddsnd.h>
#include <drivers/sh4/dcpnp.h>

#define NDEBUG
#include <debug.h>

/* The structures of mmsystem.h and mmreg.h the interface carries */
#include <pshpack1.h>
typedef struct _DCA_WAVEFORMATEX
{
    USHORT wFormatTag;
    USHORT nChannels;
    ULONG nSamplesPerSec;
    ULONG nAvgBytesPerSec;
    USHORT nBlockAlign;
    USHORT wBitsPerSample;
    USHORT cbSize;
} DCA_WAVEFORMATEX, *PDCA_WAVEFORMATEX;
#include <poppack.h>

typedef struct _DCA_WAVEOUTCAPSW
{
    USHORT wMid;
    USHORT wPid;
    ULONG vDriverVersion;
    WCHAR szPname[32];
    ULONG dwFormats;
    USHORT wChannels;
    USHORT wReserved1;
    ULONG dwSupport;
} DCA_WAVEOUTCAPSW, *PDCA_WAVEOUTCAPSW;

#define DCA_WAVE_FORMAT_PCM     1
#define DCA_WAVECAPS_VOLUME     0x0004
#define DCA_WAVECAPS_LRVOLUME   0x0008
#define DCA_ALL_FORMATS         0x0000FFFF  /* WAVE_FORMAT_1M08 to WAVE_FORMAT_48S16 */

/* G2 bus: the AICA registers and sound RAM (uncached P2), the FIFO status */
#define AICA_REGISTERS          0xA0700000UL
#define AICA_RAM                0xA0800000UL
#define G2_FIFO_STATUS          ((volatile ULONG *)0xA05F688CUL)
#define G2_FIFO_BUSY            0x30    /* SH-4 and G2 FIFOs (KOS FIFO_SH4 | FIFO_G2) */

#define AICA_CHANNEL(Ch, Off)   (AICA_REGISTERS + (Ch) * 0x80 + (Off))
#define AICA_MASTER             (AICA_REGISTERS + 0x2800)  /* volume 0-3, mono 15, 8 MB 9 */
#define AICA_MONITOR            (AICA_REGISTERS + 0x280C)  /* slot shown at 0x2814: bits 8-13 */
#define AICA_POSITION           (AICA_REGISTERS + 0x2814)  /* CA of the monitored slot */
#define AICA_MAIN_INT_ENABLE    (AICA_REGISTERS + 0x28B4)  /* MCIEB */
#define AICA_MAIN_INT_RESET     (AICA_REGISTERS + 0x28BC)  /* MCIRE */
#define AICA_ARM_RESET          (AICA_REGISTERS + 0x2C00)  /* bit 0: ARM held in reset */

/* Channel registers (32-bit slots holding 16 bits, as KOS writes them) */
#define CH_PLAY_CONTROL         0x00    /* KYONEX 15, KYONB 14, loop 9, format 7-8, SA 16-22 */
#define CH_ADDRESS              0x04    /* SA 0-15 */
#define CH_LOOP_START           0x08
#define CH_LOOP_END             0x0C
#define CH_ENVELOPE1            0x10
#define CH_ENVELOPE2            0x14
#define CH_FREQUENCY            0x18    /* OCT 11-14, FNS 0-9 */
#define CH_PAN                  0x24    /* DISDL 8-11, DIPAN 0-4 */
#define CH_LEVEL                0x28    /* TL 8-15, LPOFF etc. 0-7 */

#define PLAY_KEY_EXECUTE        0x8000
#define PLAY_KEY_ON             0x4000
#define PLAY_LOOP               0x0200
#define PAN_LEFT                0x1F
#define PAN_RIGHT               0x0F
#define PAN_CENTER              0x00

/* The rings, in sound RAM past the ARM's loop at 0 */
#define DCA_RING_SAMPLES        16384
#define DCA_RING_MASK           (DCA_RING_SAMPLES - 1)
#define DCA_RING_ADDRESS(Ch)    (0x10000UL + (Ch) * 0x10000UL)
#define DCA_GUARD               512     /* samples between the writer and the play head */
#define DCA_TICK_MS             20
#define DCA_BATCH               128     /* samples converted at a time */
#define DCA_MAX_PER_TICK        4096    /* samples written by one tick */
#define DCA_IDLE_TICKS          (1000 / DCA_TICK_MS)    /* open, no data: stop after 1 s */
#define DCA_STILL_TICKS         10      /* position not moving for 200 ms: stuck */
#define DCA_BOOT_BEEP           1       /* a short tone at load (bring-up) */

#define DCA_WRITER              ((PVOID)0x44434157)     /* FsContext of the writer's handle */

typedef struct _DCA_DEVICE
{
    KSPIN_LOCK Lock;            /* everything below, but Queue */
    LIST_ENTRY Queue;           /* pending writes: the cancel spin lock */
    KTIMER Timer;
    KDPC Dpc;
    BOOLEAN TimerActive;
    BOOLEAN Running;            /* channels keyed on */
    BOOLEAN FormatValid;
    BOOLEAN CarryValid;
    PFILE_OBJECT Writer;

    /* Format */
    ULONG Rate;
    USHORT Channels;
    USHORT Bits;
    USHORT BlockAlign;

    /* The write being consumed (taken off the queue, not cancelable) */
    PIRP CurrentIrp;
    PUCHAR CurrentData;
    ULONG CurrentLength;
    ULONG CurrentOffset;
    SHORT CarryLeft, CarryRight;    /* an odd last frame waiting for its pair */

    /* Stream */
    ULONG Played;               /* samples played */
    ULONG LastPosition;         /* last CA read */
    ULONG WritePos;             /* where the next sample goes */
    ULONG DataEnd;              /* end of the samples written */
    ULONG SilentEnd;            /* the ring is silent from DataEnd up to here */
    ULONG Lead;                 /* restart point ahead of the play head */
    ULONG SilenceAhead;
    ULONG IdleTicks;
    ULONG StillTicks;           /* ticks the play position did not move */
    BOOLEAN PositionStuck;      /* then the time stands for it */
    ULONG FramesWritten;
    ULONG Underruns;
    ULONG PlayControl[2];

    /* Volume, 0-0xFFFF per side */
    ULONG VolumeLeft, VolumeRight;
} DCA_DEVICE, *PDCA_DEVICE;

static DCA_DEVICE DcaDevice;

/* Linear volume (0-255) to attenuation (TL), KOS aica.c logs[] */
static const UCHAR DcaLogs[256] =
{
    255, 127, 111, 102, 95, 90, 86, 82, 79, 77, 74, 72, 70, 68, 66, 65,
    63, 62, 61, 59, 58, 57, 56, 55, 54, 53, 52, 51, 50, 50, 49, 48,
    47, 47, 46, 45, 45, 44, 43, 43, 42, 42, 41, 41, 40, 40, 39, 39,
    38, 38, 37, 37, 36, 36, 35, 35, 34, 34, 34, 33, 33, 33, 32, 32,
    31, 31, 31, 30, 30, 30, 29, 29, 29, 28, 28, 28, 27, 27, 27, 27,
    26, 26, 26, 25, 25, 25, 25, 24, 24, 24, 24, 23, 23, 23, 23, 22,
    22, 22, 22, 21, 21, 21, 21, 20, 20, 20, 20, 20, 19, 19, 19, 19,
    18, 18, 18, 18, 18, 17, 17, 17, 17, 17, 17, 16, 16, 16, 16, 16,
    15, 15, 15, 15, 15, 15, 14, 14, 14, 14, 14, 14, 13, 13, 13, 13,
    13, 13, 12, 12, 12, 12, 12, 12, 11, 11, 11, 11, 11, 11, 11, 10,
    10, 10, 10, 10, 10, 10, 9, 9, 9, 9, 9, 9, 9, 8, 8, 8,
    8, 8, 8, 8, 8, 7, 7, 7, 7, 7, 7, 7, 7, 6, 6, 6,
    6, 6, 6, 6, 6, 5, 5, 5, 5, 5, 5, 5, 5, 5, 4, 4,
    4, 4, 4, 4, 4, 4, 4, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
};

/* ---- G2 bus access ---------------------------------------------------- */

static
inline
VOID
DcaG2Wait(VOID)
{
    while (*G2_FIFO_STATUS & G2_FIFO_BUSY)
        ;
}

static
VOID
DcaWrite(
    _In_ ULONG Address,
    _In_ ULONG Value)
{
    DcaG2Wait();
    *(volatile ULONG *)Address = Value;
}

static
ULONG
DcaRead(
    _In_ ULONG Address)
{
    DcaG2Wait();
    return *(volatile ULONG *)Address;
}

/* Stores samples (an even count, from an even position) into a ring */
static
VOID
DcaRingStore(
    _In_ ULONG Channel,
    _In_ ULONG Position,
    _In_reads_opt_(Count) const SHORT *Samples,
    _In_ ULONG Count)
{
    volatile ULONG *Ring = (volatile ULONG *)(AICA_RAM + DCA_RING_ADDRESS(Channel));
    ULONG Word = (Position & DCA_RING_MASK) >> 1;
    ULONG Index, Value = 0;

    for (Index = 0; Index < Count; Index += 2)
    {
        if (!(Index & 15))
            DcaG2Wait();
        if (Samples)
            Value = (USHORT)Samples[Index] | ((ULONG)(USHORT)Samples[Index + 1] << 16);
        Ring[Word] = Value;
        Word = (Word + 1) & (DCA_RING_MASK >> 1);
    }
}

/* The play position (CA) of channel 0 */
static
ULONG
DcaPosition(VOID)
{
    ULONG Delay;

    DcaWrite(AICA_MONITOR, 0 << 8);
    for (Delay = 0; Delay < 20; Delay++)
        __asm__ __volatile__("nop");
    return DcaRead(AICA_POSITION) & 0xFFFF;
}

static
ULONG
DcaAttenuation(
    _In_ ULONG Volume)
{
    return DcaLogs[(Volume >> 8) & 0xFF];
}

/* Sets a channel up to loop over its ring; returns its play control
   value (key off) */
static
ULONG
DcaChannelSetup(
    _In_ ULONG Channel,
    _In_ ULONG Rate,
    _In_ ULONG Pan,
    _In_ ULONG Attenuation)
{
    ULONG Base = 5644800, Mantissa, Address = DCA_RING_ADDRESS(Channel);
    LONG Octave = 7;

    /* freq = 44100 * 2^OCT * (1 + FNS / 1024) */
    while (Rate < Base && Octave > -8)
    {
        Base >>= 1;
        Octave--;
    }
    Mantissa = (Rate << 10) / Base;

    DcaWrite(AICA_CHANNEL(Channel, CH_PLAY_CONTROL),
             (DcaRead(AICA_CHANNEL(Channel, CH_PLAY_CONTROL)) & ~PLAY_KEY_ON) | PLAY_KEY_EXECUTE);
    DcaWrite(AICA_CHANNEL(Channel, CH_LOOP_START), 0);
    DcaWrite(AICA_CHANNEL(Channel, CH_LOOP_END), DCA_RING_SAMPLES);
    DcaWrite(AICA_CHANNEL(Channel, CH_FREQUENCY), (((ULONG)Octave & 0xF) << 11) | (Mantissa & 1023));
    DcaWrite(AICA_CHANNEL(Channel, CH_PAN), 0x0F00 | Pan);
    DcaWrite(AICA_CHANNEL(Channel, CH_LEVEL), (Attenuation << 8) | 0x24);
    DcaWrite(AICA_CHANNEL(Channel, CH_ENVELOPE1), 0x1F);
    DcaWrite(AICA_CHANNEL(Channel, CH_ADDRESS), Address & 0xFFFF);

    /* 16-bit PCM (format 0), looping */
    return (Address >> 16) | PLAY_LOOP;
}

/* The sound processor as KOS spu_init leaves it: ARM running an endless
   loop, every channel off, full master volume */
static
VOID
DcaResetAica(VOID)
{
    ULONG Channel, Offset;

    DcaWrite(AICA_MASTER, 0);
    DcaWrite(AICA_ARM_RESET, DcaRead(AICA_ARM_RESET) | 1);
    DcaWrite(AICA_MAIN_INT_ENABLE, 0);
    DcaWrite(AICA_MAIN_INT_RESET, 0x7FF);

    /* The ARM's loop and the rings */
    for (Offset = 0; Offset < DCA_RING_ADDRESS(2); Offset += 4)
    {
        if (!(Offset & 31))
            DcaG2Wait();
        *(volatile ULONG *)(AICA_RAM + Offset) = 0;
    }
    DcaWrite(AICA_RAM, 0xEAFFFFF8);

    for (Channel = 0; Channel < 64; Channel++)
    {
        DcaWrite(AICA_CHANNEL(Channel, CH_PLAY_CONTROL), PLAY_KEY_EXECUTE);
        DcaWrite(AICA_CHANNEL(Channel, CH_ENVELOPE1), 0x1F);
        DcaWrite(AICA_CHANNEL(Channel, CH_ENVELOPE2), 0x1F);
        for (Offset = 0x2C; Offset <= 0x3C; Offset += 4)
            DcaWrite(AICA_CHANNEL(Channel, Offset), 0x1FF8);
    }

    DcaWrite(AICA_MASTER, 0x000F);
    DcaWrite(AICA_ARM_RESET, DcaRead(AICA_ARM_RESET) & ~1);
}

/* ---- Stream ----------------------------------------------------------- */

static
VOID
DcaKeyOn(
    _Inout_ PDCA_DEVICE Device)
{
    if (Device->Channels == 2)
    {
        DcaWrite(AICA_CHANNEL(0, CH_PLAY_CONTROL), Device->PlayControl[0] | PLAY_KEY_ON);
        DcaWrite(AICA_CHANNEL(1, CH_PLAY_CONTROL),
                 Device->PlayControl[1] | PLAY_KEY_ON | PLAY_KEY_EXECUTE);
    }
    else
    {
        DcaWrite(AICA_CHANNEL(0, CH_PLAY_CONTROL),
                 Device->PlayControl[0] | PLAY_KEY_ON | PLAY_KEY_EXECUTE);
    }
}

static
VOID
DcaStop(
    _Inout_ PDCA_DEVICE Device)
{
    if (!Device->Running)
        return;

    if (Device->Channels == 2)
    {
        DcaWrite(AICA_CHANNEL(0, CH_PLAY_CONTROL), Device->PlayControl[0]);
        DcaWrite(AICA_CHANNEL(1, CH_PLAY_CONTROL), Device->PlayControl[1] | PLAY_KEY_EXECUTE);
    }
    else
    {
        DcaWrite(AICA_CHANNEL(0, CH_PLAY_CONTROL), Device->PlayControl[0] | PLAY_KEY_EXECUTE);
    }
    Device->Running = FALSE;
    DPRINT1("dcaica: stream stopped: %lu frames, %lu Hz, %u channel(s), %u bits, %lu underrun(s)\n",
            Device->FramesWritten, Device->Rate, Device->Channels, Device->Bits,
            Device->Underruns);
}

static
VOID
DcaApplyVolume(
    _In_ PDCA_DEVICE Device)
{
    if (!Device->Running)
        return;

    if (Device->Channels == 2)
    {
        DcaWrite(AICA_CHANNEL(0, CH_LEVEL), (DcaAttenuation(Device->VolumeLeft) << 8) | 0x24);
        DcaWrite(AICA_CHANNEL(1, CH_LEVEL), (DcaAttenuation(Device->VolumeRight) << 8) | 0x24);
    }
    else
    {
        DcaWrite(AICA_CHANNEL(0, CH_LEVEL),
                 (DcaAttenuation((Device->VolumeLeft + Device->VolumeRight) / 2) << 8) | 0x24);
    }
}

/* The next queued write, taken off the queue; NULL if there is none */
static
BOOLEAN
DcaTakeNextWrite(
    _Inout_ PDCA_DEVICE Device)
{
    PLIST_ENTRY Entry;
    KIRQL Irql;
    PIRP Irp;

    IoAcquireCancelSpinLock(&Irql);
    if (IsListEmpty(&Device->Queue))
    {
        IoReleaseCancelSpinLock(Irql);
        return FALSE;
    }
    Entry = RemoveHeadList(&Device->Queue);
    Irp = CONTAINING_RECORD(Entry, IRP, Tail.Overlay.ListEntry);
    /* Still on the queue under the cancel spin lock: its cancel routine
       has not run */
    IoSetCancelRoutine(Irp, NULL);
    IoReleaseCancelSpinLock(Irql);

    Device->CurrentIrp = Irp;
    Device->CurrentData = Irp->Tail.Overlay.DriverContext[0];
    Device->CurrentLength = (ULONG)(ULONG_PTR)Irp->Tail.Overlay.DriverContext[1];
    Device->CurrentOffset = 0;
    return TRUE;
}

static
BOOLEAN
DcaHasData(
    _In_ PDCA_DEVICE Device)
{
    BOOLEAN Queued;
    KIRQL Irql;

    if (Device->CurrentIrp || Device->CarryValid)
        return TRUE;
    IoAcquireCancelSpinLock(&Irql);
    Queued = !IsListEmpty(&Device->Queue);
    IoReleaseCancelSpinLock(Irql);
    return Queued;
}

/* The next frame as 16-bit signed samples; FALSE when nothing is queued.
   A write that is all used goes onto Done, to be completed. */
static
BOOLEAN
DcaNextFrame(
    _Inout_ PDCA_DEVICE Device,
    _Inout_ PLIST_ENTRY Done,
    _Out_ PSHORT Left,
    _Out_ PSHORT Right)
{
    const UCHAR *Frame;

    while (!Device->CurrentIrp || Device->CurrentOffset + Device->BlockAlign > Device->CurrentLength)
    {
        if (Device->CurrentIrp)
        {
            /* A last partial frame is dropped */
            Device->CurrentIrp->IoStatus.Status = STATUS_SUCCESS;
            Device->CurrentIrp->IoStatus.Information = Device->CurrentLength;
            InsertTailList(Done, &Device->CurrentIrp->Tail.Overlay.ListEntry);
            Device->CurrentIrp = NULL;
        }
        if (!DcaTakeNextWrite(Device))
            return FALSE;
    }

    Frame = Device->CurrentData + Device->CurrentOffset;
    Device->CurrentOffset += Device->BlockAlign;
    if (Device->Bits == 16)
    {
        *Left = (SHORT)(Frame[0] | (Frame[1] << 8));
        *Right = (Device->Channels == 2) ? (SHORT)(Frame[2] | (Frame[3] << 8)) : *Left;
    }
    else
    {
        *Left = (SHORT)((Frame[0] ^ 0x80) << 8);
        *Right = (Device->Channels == 2) ? (SHORT)((Frame[1] ^ 0x80) << 8) : *Left;
    }

    /* Done with this write: complete it now, not at the next frame */
    if (Device->CurrentOffset + Device->BlockAlign > Device->CurrentLength)
    {
        Device->CurrentIrp->IoStatus.Status = STATUS_SUCCESS;
        Device->CurrentIrp->IoStatus.Information = Device->CurrentLength;
        InsertTailList(Done, &Device->CurrentIrp->Tail.Overlay.ListEntry);
        Device->CurrentIrp = NULL;
    }
    return TRUE;
}

/* Silence in the rings from Start (even) for Count (even) samples */
static
VOID
DcaRingSilence(
    _In_ PDCA_DEVICE Device,
    _In_ ULONG Start,
    _In_ ULONG Count)
{
    DcaRingStore(0, Start, NULL, Count);
    if (Device->Channels == 2)
        DcaRingStore(1, Start, NULL, Count);
}

/* Copies queued samples into the rings, up to Limit */
static
VOID
DcaFill(
    _Inout_ PDCA_DEVICE Device,
    _Inout_ PLIST_ENTRY Done,
    _In_ ULONG Limit)
{
    SHORT Left[DCA_BATCH], Right[DCA_BATCH];
    ULONG Count, Room, Written = 0;

    while (Written < DCA_MAX_PER_TICK)
    {
        if ((LONG)(Limit - Device->WritePos) < 2)
            break;
        Room = Limit - Device->WritePos;
        if (Room > DCA_BATCH)
            Room = DCA_BATCH;
        Room &= ~1UL;

        Count = 0;
        if (Device->CarryValid)
        {
            Left[0] = Device->CarryLeft;
            Right[0] = Device->CarryRight;
            Device->CarryValid = FALSE;
            Count = 1;
        }
        while (Count < Room && DcaNextFrame(Device, Done, &Left[Count], &Right[Count]))
            Count++;

        /* Words hold two samples: an odd last frame waits for the next
           write, or gets a silent pair once the writer is gone */
        if (Count & 1)
        {
            if (Device->Writer)
            {
                Count--;
                Device->CarryLeft = Left[Count];
                Device->CarryRight = Right[Count];
                Device->CarryValid = TRUE;
            }
            else
            {
                Left[Count] = Right[Count] = 0;
                Count++;
            }
        }
        if (!Count)
            break;

        /* Data after a gap (the stream ran dry): what lies between must be
           silent */
        if (Device->FramesWritten && Device->WritePos != Device->DataEnd)
            Device->Underruns++;
        if ((LONG)(Device->WritePos - Device->SilentEnd) > 0)
        {
            DcaRingSilence(Device, Device->SilentEnd, Device->WritePos - Device->SilentEnd);
            Device->SilentEnd = Device->WritePos;
        }

        DcaRingStore(0, Device->WritePos, Left, Count);
        if (Device->Channels == 2)
            DcaRingStore(1, Device->WritePos, Right, Count);
        Device->WritePos += Count;
        Device->DataEnd = Device->WritePos;
        if ((LONG)(Device->DataEnd - Device->SilentEnd) > 0)
            Device->SilentEnd = Device->DataEnd;
        Device->FramesWritten += Count;
        Written += Count;
        if (Count < Room)
            break;
    }
}

/* Keeps the ring silent ahead of the play head, past the data */
static
VOID
DcaSilenceAhead(
    _Inout_ PDCA_DEVICE Device)
{
    ULONG Want = (Device->Played + Device->SilenceAhead) & ~1UL;
    ULONG Start = Device->SilentEnd;

    if ((LONG)(Device->Played - Start) > 0)
        Start = Device->Played & ~1UL;
    if ((LONG)(Want - Start) > 0)
    {
        DcaRingSilence(Device, Start, Want - Start);
        Device->SilentEnd = Want;
    }
}

static
VOID
DcaStart(
    _Inout_ PDCA_DEVICE Device,
    _Inout_ PLIST_ENTRY Done)
{
    ULONG Attenuation;

    Device->Played = 0;
    Device->LastPosition = 0;
    Device->WritePos = 0;
    Device->DataEnd = 0;
    Device->SilentEnd = 0;
    Device->IdleTicks = 0;
    Device->StillTicks = 0;
    Device->Lead = ((Device->Rate / 50) + 64) & ~1UL;             /* 20 ms */
    Device->SilenceAhead = ((Device->Rate * 3) / 50 + 256) & ~1UL; /* 60 ms */

    DcaFill(Device, Done, DCA_RING_SAMPLES - DCA_GUARD);
    DcaSilenceAhead(Device);

    if (Device->Channels == 2)
    {
        Device->PlayControl[0] = DcaChannelSetup(0, Device->Rate, PAN_LEFT,
                                                 DcaAttenuation(Device->VolumeLeft));
        Device->PlayControl[1] = DcaChannelSetup(1, Device->Rate, PAN_RIGHT,
                                                 DcaAttenuation(Device->VolumeRight));
    }
    else
    {
        Attenuation = DcaAttenuation((Device->VolumeLeft + Device->VolumeRight) / 2);
        Device->PlayControl[0] = DcaChannelSetup(0, Device->Rate, PAN_CENTER, Attenuation);
    }
    DcaKeyOn(Device);
    Device->Running = TRUE;
}

static
VOID
DcaUpdate(
    _Inout_ PDCA_DEVICE Device,
    _Inout_ PLIST_ENTRY Done)
{
    ULONG Position = DcaPosition();

    /* A play position that does not move (the channel does not play, or
       it cannot be read): the time stands for it, so that the writes
       still complete and no program waits forever */
    if (!Device->PositionStuck && Position == Device->LastPosition &&
        ++Device->StillTicks >= DCA_STILL_TICKS)
    {
        Device->PositionStuck = TRUE;
        DPRINT1("dcaica: play position stuck at %lu, going by the time\n", Position);
    }
    if (Position != Device->LastPosition)
        Device->StillTicks = 0;

    if (Device->PositionStuck)
        Device->Played += Device->Rate * DCA_TICK_MS / 1000;
    else
        Device->Played += (Position - Device->LastPosition) & DCA_RING_MASK;
    Device->LastPosition = Position;

    /* Ran dry: new data starts a little ahead of the play head */
    if ((LONG)(Device->WritePos - (Device->Played + Device->Lead)) < 0)
        Device->WritePos = (Device->Played + Device->Lead + 1) & ~1UL;

    DcaFill(Device, Done, Device->Played + DCA_RING_SAMPLES - DCA_GUARD);
    DcaSilenceAhead(Device);

    if ((LONG)(Device->Played - Device->DataEnd) >= 0 && !DcaHasData(Device))
    {
        /* All played: stop once the writer is gone, or after a second
           with nothing to play */
        if (!Device->Writer || ++Device->IdleTicks > DCA_IDLE_TICKS)
            DcaStop(Device);
    }
    else
    {
        Device->IdleTicks = 0;
    }
}

static
VOID
DcaCompleteList(
    _Inout_ PLIST_ENTRY Done)
{
    PLIST_ENTRY Entry;
    PIRP Irp;

    while (!IsListEmpty(Done))
    {
        Entry = RemoveHeadList(Done);
        Irp = CONTAINING_RECORD(Entry, IRP, Tail.Overlay.ListEntry);
        IoCompleteRequest(Irp, IO_SOUND_INCREMENT);
    }
}

static KDEFERRED_ROUTINE DcaTimerDpc;

static
VOID
NTAPI
DcaTimerDpc(
    _In_ PKDPC Dpc,
    _In_opt_ PVOID Context,
    _In_opt_ PVOID Argument1,
    _In_opt_ PVOID Argument2)
{
    PDCA_DEVICE Device = &DcaDevice;
    LIST_ENTRY Done;

    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(Argument1);
    UNREFERENCED_PARAMETER(Argument2);

    InitializeListHead(&Done);
    KeAcquireSpinLockAtDpcLevel(&Device->Lock);
    if (Device->Running)
    {
        DcaUpdate(Device, &Done);
    }
    else if (Device->FormatValid && DcaHasData(Device))
    {
        DcaStart(Device, &Done);
    }
    else
    {
        KeCancelTimer(&Device->Timer);
        Device->TimerActive = FALSE;
    }
    KeReleaseSpinLockFromDpcLevel(&Device->Lock);
    DcaCompleteList(&Done);
}

/* Takes every pending write off (cancelled); the caller holds the lock */
static
VOID
DcaCancelWrites(
    _Inout_ PDCA_DEVICE Device,
    _Inout_ PLIST_ENTRY Done)
{
    PLIST_ENTRY Entry;
    KIRQL Irql;
    PIRP Irp;

    if (Device->CurrentIrp)
    {
        Device->CurrentIrp->IoStatus.Status = STATUS_CANCELLED;
        Device->CurrentIrp->IoStatus.Information = Device->CurrentOffset;
        InsertTailList(Done, &Device->CurrentIrp->Tail.Overlay.ListEntry);
        Device->CurrentIrp = NULL;
    }
    IoAcquireCancelSpinLock(&Irql);
    while (!IsListEmpty(&Device->Queue))
    {
        Entry = RemoveHeadList(&Device->Queue);
        Irp = CONTAINING_RECORD(Entry, IRP, Tail.Overlay.ListEntry);
        IoSetCancelRoutine(Irp, NULL);
        Irp->IoStatus.Status = STATUS_CANCELLED;
        Irp->IoStatus.Information = 0;
        InsertTailList(Done, Entry);
    }
    IoReleaseCancelSpinLock(Irql);
    Device->CarryValid = FALSE;
}

/* A new stream: counters back to zero; the caller holds the lock */
static
VOID
DcaResetStream(
    _Inout_ PDCA_DEVICE Device,
    _Inout_ PLIST_ENTRY Done)
{
    DcaCancelWrites(Device, Done);
    DcaStop(Device);
    Device->FramesWritten = 0;
    Device->Underruns = 0;
    Device->Played = 0;
    Device->DataEnd = 0;
}

/* ---- Dispatch --------------------------------------------------------- */

static DRIVER_CANCEL DcaCancel;

static
VOID
NTAPI
DcaCancel(
    _Inout_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    UNREFERENCED_PARAMETER(DeviceObject);

    RemoveEntryList(&Irp->Tail.Overlay.ListEntry);
    IoReleaseCancelSpinLock(Irp->CancelIrql);
    Irp->IoStatus.Status = STATUS_CANCELLED;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
}

static
NTSTATUS
DcaComplete(
    _Inout_ PIRP Irp,
    _In_ NTSTATUS Status,
    _In_ ULONG_PTR Information)
{
    Irp->IoStatus.Status = Status;
    Irp->IoStatus.Information = Information;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return Status;
}

static
BOOLEAN
DcaFormatSupported(
    _In_ const DCA_WAVEFORMATEX *Format)
{
    return Format->wFormatTag == DCA_WAVE_FORMAT_PCM &&
           (Format->nChannels == 1 || Format->nChannels == 2) &&
           (Format->wBitsPerSample == 8 || Format->wBitsPerSample == 16) &&
           Format->nSamplesPerSec >= 2000 && Format->nSamplesPerSec <= 48000 &&
           Format->nBlockAlign == Format->nChannels * Format->wBitsPerSample / 8;
}

static DRIVER_DISPATCH DcaDispatchCreate;

static
NTSTATUS
NTAPI
DcaDispatchCreate(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
    PDCA_DEVICE Device = &DcaDevice;
    ACCESS_MASK Access = 0;
    NTSTATUS Status = STATUS_SUCCESS;
    KIRQL Irql;

    UNREFERENCED_PARAMETER(DeviceObject);

    /* DesiredAccess holds what is left to grant (none, once the device's
       access check granted it all): the access asked for is the original
       one (generic rights mapped) */
    if (Stack->Parameters.Create.SecurityContext)
    {
        Access = Stack->Parameters.Create.SecurityContext->DesiredAccess;
        if (Stack->Parameters.Create.SecurityContext->AccessState)
            Access |= Stack->Parameters.Create.SecurityContext->AccessState->OriginalDesiredAccess;
    }

    /* One handle that writes; any number that only ask */
    if (Access & (FILE_WRITE_DATA | GENERIC_WRITE | GENERIC_ALL))
    {
        KeAcquireSpinLock(&Device->Lock, &Irql);
        if (Device->Writer)
        {
            Status = STATUS_DEVICE_BUSY;
        }
        else
        {
            Device->Writer = Stack->FileObject;
            Stack->FileObject->FsContext = DCA_WRITER;
        }
        KeReleaseSpinLock(&Device->Lock, Irql);
        DPRINT1("dcaica: opened for writing (access 0x%08lx), status 0x%08lx\n",
                Access, Status);
    }
    return DcaComplete(Irp, Status, 0);
}

static DRIVER_DISPATCH DcaDispatchCleanup;

static
NTSTATUS
NTAPI
DcaDispatchCleanup(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
    PDCA_DEVICE Device = &DcaDevice;
    LIST_ENTRY Done;
    KIRQL Irql;

    UNREFERENCED_PARAMETER(DeviceObject);

    InitializeListHead(&Done);
    if (Stack->FileObject->FsContext == DCA_WRITER)
    {
        /* What is in the rings plays out (the timer stops the channels) */
        KeAcquireSpinLock(&Device->Lock, &Irql);
        DcaCancelWrites(Device, &Done);
        Device->Writer = NULL;
        Stack->FileObject->FsContext = NULL;
        KeReleaseSpinLock(&Device->Lock, Irql);
        DcaCompleteList(&Done);
    }
    return DcaComplete(Irp, STATUS_SUCCESS, 0);
}

static DRIVER_DISPATCH DcaDispatchClose;

static
NTSTATUS
NTAPI
DcaDispatchClose(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    UNREFERENCED_PARAMETER(DeviceObject);
    return DcaComplete(Irp, STATUS_SUCCESS, 0);
}

static DRIVER_DISPATCH DcaDispatchWrite;

static
NTSTATUS
NTAPI
DcaDispatchWrite(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
    PDCA_DEVICE Device = &DcaDevice;
    ULONG Length = Stack->Parameters.Write.Length;
    LARGE_INTEGER DueTime;
    KIRQL Irql, CancelIrql;
    PVOID Data;

    UNREFERENCED_PARAMETER(DeviceObject);

    if (Stack->FileObject->FsContext != DCA_WRITER)
        return DcaComplete(Irp, STATUS_ACCESS_DENIED, 0);
    if (!Length)
        return DcaComplete(Irp, STATUS_SUCCESS, 0);
    if (!Irp->MdlAddress)
        return DcaComplete(Irp, STATUS_INVALID_PARAMETER, 0);
    Data = MmGetSystemAddressForMdlSafe(Irp->MdlAddress, NormalPagePriority);
    if (!Data)
        return DcaComplete(Irp, STATUS_INSUFFICIENT_RESOURCES, 0);
    Irp->Tail.Overlay.DriverContext[0] = Data;
    Irp->Tail.Overlay.DriverContext[1] = (PVOID)(ULONG_PTR)Length;

    KeAcquireSpinLock(&Device->Lock, &Irql);
    if (!Device->FormatValid)
    {
        KeReleaseSpinLock(&Device->Lock, Irql);
        return DcaComplete(Irp, STATUS_INVALID_DEVICE_STATE, 0);
    }

    IoAcquireCancelSpinLock(&CancelIrql);
    if (Irp->Cancel)
    {
        IoReleaseCancelSpinLock(CancelIrql);
        KeReleaseSpinLock(&Device->Lock, Irql);
        return DcaComplete(Irp, STATUS_CANCELLED, 0);
    }
    IoSetCancelRoutine(Irp, DcaCancel);
    IoMarkIrpPending(Irp);
    InsertTailList(&Device->Queue, &Irp->Tail.Overlay.ListEntry);
    IoReleaseCancelSpinLock(CancelIrql);

    if (!Device->TimerActive)
    {
        DueTime.QuadPart = -10000;  /* 1 ms */
        KeSetTimerEx(&Device->Timer, DueTime, DCA_TICK_MS, &Device->Dpc);
        Device->TimerActive = TRUE;
    }
    KeReleaseSpinLock(&Device->Lock, Irql);
    return STATUS_PENDING;
}

static DRIVER_DISPATCH DcaDispatchDeviceControl;

static
NTSTATUS
NTAPI
DcaDispatchDeviceControl(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
    PDCA_DEVICE Device = &DcaDevice;
    ULONG InLength = Stack->Parameters.DeviceIoControl.InputBufferLength;
    ULONG OutLength = Stack->Parameters.DeviceIoControl.OutputBufferLength;
    PVOID Buffer = Irp->AssociatedIrp.SystemBuffer;
    BOOLEAN IsWriter = (Stack->FileObject->FsContext == DCA_WRITER);
    NTSTATUS Status = STATUS_SUCCESS;
    ULONG_PTR Information = 0;
    LIST_ENTRY Done;
    KIRQL Irql;

    UNREFERENCED_PARAMETER(DeviceObject);

    InitializeListHead(&Done);
    switch (Stack->Parameters.DeviceIoControl.IoControlCode)
    {
        case IOCTL_WAVE_GET_CAPABILITIES:
        {
            DCA_WAVEOUTCAPSW Caps;
            static const WCHAR Name[] = L"Dreamcast AICA";

            RtlZeroMemory(&Caps, sizeof(Caps));
            Caps.wMid = 1;      /* MM_MICROSOFT */
            Caps.wPid = 0x0D;   /* MM_MSFT_GENERIC_WAVEOUT */
            Caps.vDriverVersion = 0x0100;
            RtlCopyMemory(Caps.szPname, Name, sizeof(Name));
            Caps.dwFormats = DCA_ALL_FORMATS;
            Caps.wChannels = 2;
            Caps.dwSupport = DCA_WAVECAPS_VOLUME | DCA_WAVECAPS_LRVOLUME;
            Information = min(OutLength, sizeof(Caps));
            RtlCopyMemory(Buffer, &Caps, Information);
            break;
        }

        case IOCTL_WAVE_QUERY_FORMAT:
            if (InLength < sizeof(DCA_WAVEFORMATEX) - sizeof(USHORT))
                Status = STATUS_INVALID_PARAMETER;
            else if (!DcaFormatSupported(Buffer))
                Status = STATUS_NOT_SUPPORTED;
            break;

        case IOCTL_WAVE_SET_FORMAT:
        {
            PDCA_WAVEFORMATEX Format = Buffer;

            if (!IsWriter)
                Status = STATUS_ACCESS_DENIED;
            else if (InLength < sizeof(DCA_WAVEFORMATEX) - sizeof(USHORT))
                Status = STATUS_INVALID_PARAMETER;
            else if (!DcaFormatSupported(Format))
                Status = STATUS_NOT_SUPPORTED;
            if (!NT_SUCCESS(Status))
            {
                DPRINT1("dcaica: set format failed, status 0x%08lx, writer %u, %lu bytes, "
                        "tag %u, %lu Hz, %u channel(s), %u bits, block %u\n", Status, IsWriter,
                        InLength, Format->wFormatTag, Format->nSamplesPerSec, Format->nChannels,
                        Format->wBitsPerSample, Format->nBlockAlign);
                break;
            }

            KeAcquireSpinLock(&Device->Lock, &Irql);
            DcaResetStream(Device, &Done);
            Device->PositionStuck = FALSE;
            Device->Rate = Format->nSamplesPerSec;
            Device->Channels = Format->nChannels;
            Device->Bits = Format->wBitsPerSample;
            Device->BlockAlign = Format->nBlockAlign;
            Device->FormatValid = TRUE;
            KeReleaseSpinLock(&Device->Lock, Irql);
            DPRINT1("dcaica: format %lu Hz, %u channel(s), %u bits\n",
                    Device->Rate, Device->Channels, Device->Bits);
            break;
        }

        case IOCTL_WAVE_SET_STATE:
            if (!IsWriter)
            {
                Status = STATUS_ACCESS_DENIED;
            }
            else if (InLength < sizeof(ULONG))
            {
                Status = STATUS_INVALID_PARAMETER;
            }
            else if (*(PULONG)Buffer == WAVE_DD_RESET)
            {
                KeAcquireSpinLock(&Device->Lock, &Irql);
                DcaResetStream(Device, &Done);
                KeReleaseSpinLock(&Device->Lock, Irql);
            }
            else
            {
                /* No pause yet */
                Status = STATUS_NOT_SUPPORTED;
            }
            break;

        case IOCTL_WAVE_GET_STATE:
            if (OutLength < sizeof(ULONG))
            {
                Status = STATUS_BUFFER_TOO_SMALL;
                break;
            }
            *(PULONG)Buffer = Device->Running ? WAVE_DD_PLAYING : WAVE_DD_IDLE;
            Information = sizeof(ULONG);
            break;

        case IOCTL_WAVE_GET_POSITION:
        {
            LONG Pending;

            /* Bytes of the stream played (as the writer sent them) */
            if (OutLength < sizeof(ULONG))
            {
                Status = STATUS_BUFFER_TOO_SMALL;
                break;
            }
            KeAcquireSpinLock(&Device->Lock, &Irql);
            Pending = Device->Running ? (LONG)(Device->DataEnd - Device->Played) : 0;
            if (Pending < 0)
                Pending = 0;
            *(PULONG)Buffer = (Device->FramesWritten - (ULONG)Pending) * Device->BlockAlign;
            KeReleaseSpinLock(&Device->Lock, Irql);
            Information = sizeof(ULONG);
            break;
        }

        case IOCTL_WAVE_SET_VOLUME:
        {
            PWAVE_DD_VOLUME Volume = Buffer;

            /* Left and Right from 0 to 0xFFFF (dcaica.drv) */
            if (InLength < sizeof(WAVE_DD_VOLUME))
            {
                Status = STATUS_INVALID_PARAMETER;
                break;
            }
            KeAcquireSpinLock(&Device->Lock, &Irql);
            Device->VolumeLeft = min(Volume->Left, 0xFFFF);
            Device->VolumeRight = min(Volume->Right, 0xFFFF);
            DcaApplyVolume(Device);
            KeReleaseSpinLock(&Device->Lock, Irql);
            break;
        }

        case IOCTL_WAVE_GET_VOLUME:
        {
            PWAVE_DD_VOLUME Volume = Buffer;

            if (OutLength < sizeof(WAVE_DD_VOLUME))
            {
                Status = STATUS_BUFFER_TOO_SMALL;
                break;
            }
            Volume->Left = Device->VolumeLeft;
            Volume->Right = Device->VolumeRight;
            Information = sizeof(WAVE_DD_VOLUME);
            break;
        }

        default:
            Status = STATUS_NOT_SUPPORTED;
            break;
    }
    DcaCompleteList(&Done);
    return DcaComplete(Irp, Status, Information);
}

/* ---- Initialization --------------------------------------------------- */

/*
 * Bring-up checks, to the debug port: sound RAM written and read back, the
 * RTC (a G2 register that counts by itself), the channel registers as read
 * back, and the play position of channel 0 over 200 ms while it plays a
 * 441 Hz square wave (a short beep, or silence with DCA_BOOT_BEEP 0).
 */
static
ULONG
DcaSelfTest(VOID)
{
    SHORT Wave[DCA_BATCH];
    ULONG PlayControl, Position[5], Index, Offset, RamOk;
    ULONG Rtc1, Rtc2;

    /* Sound RAM: a pattern past the rings */
    for (Offset = 0; Offset < 64; Offset += 4)
        DcaWrite(AICA_RAM + 0x30000 + Offset, 0x12345678 ^ (Offset * 0x01010101));
    for (Offset = 0, RamOk = 0; Offset < 64; Offset += 4)
    {
        if (DcaRead(AICA_RAM + 0x30000 + Offset) == (0x12345678 ^ (Offset * 0x01010101)))
            RamOk++;
    }
    Rtc1 = ((DcaRead(AICA_REGISTERS + 0x10000) & 0xFFFF) << 16) |
           (DcaRead(AICA_REGISTERS + 0x10004) & 0xFFFF);

    /* The ring: the square wave (silence if no beep) */
    for (Index = 0; Index < DCA_BATCH; Index++)
        Wave[Index] = 0;
    for (Offset = 0; Offset < DCA_RING_SAMPLES; Offset += DCA_BATCH)
    {
        for (Index = 0; Index < DCA_BATCH && DCA_BOOT_BEEP; Index++)
            Wave[Index] = (((Offset + Index) % 100) < 50) ? 3000 : -3000;
        DcaRingStore(0, Offset, Wave, DCA_BATCH);
    }

    PlayControl = DcaChannelSetup(0, 44100, PAN_CENTER, DCA_BOOT_BEEP ? 0 : 255);
    DcaWrite(AICA_CHANNEL(0, CH_PLAY_CONTROL), PlayControl | PLAY_KEY_ON | PLAY_KEY_EXECUTE);
    Position[0] = DcaPosition();
    KeStallExecutionProcessor(1000);
    Position[1] = DcaPosition();
    KeStallExecutionProcessor(4000);
    Position[2] = DcaPosition();
    KeStallExecutionProcessor(15000);
    Position[3] = DcaPosition();
    KeStallExecutionProcessor(180000);
    Position[4] = DcaPosition();

    DPRINT1("dcaica: RAM check %lu/16, master %04lx, ARM %04lx, slot status %04lx\n", RamOk,
            DcaRead(AICA_MASTER) & 0xFFFF, DcaRead(AICA_ARM_RESET) & 0xFFFF,
            DcaRead(AICA_REGISTERS + 0x2810) & 0xFFFF);
    DPRINT1("dcaica: channel 0: %04lx %04lx %04lx %04lx %04lx %04lx %04lx %04lx %04lx\n",
            DcaRead(AICA_CHANNEL(0, 0x00)) & 0xFFFF, DcaRead(AICA_CHANNEL(0, 0x04)) & 0xFFFF,
            DcaRead(AICA_CHANNEL(0, 0x08)) & 0xFFFF, DcaRead(AICA_CHANNEL(0, 0x0C)) & 0xFFFF,
            DcaRead(AICA_CHANNEL(0, 0x10)) & 0xFFFF, DcaRead(AICA_CHANNEL(0, 0x14)) & 0xFFFF,
            DcaRead(AICA_CHANNEL(0, 0x18)) & 0xFFFF, DcaRead(AICA_CHANNEL(0, 0x24)) & 0xFFFF,
            DcaRead(AICA_CHANNEL(0, 0x28)) & 0xFFFF);
    DcaWrite(AICA_CHANNEL(0, CH_PLAY_CONTROL), PlayControl | PLAY_KEY_EXECUTE);

    Rtc2 = ((DcaRead(AICA_REGISTERS + 0x10000) & 0xFFFF) << 16) |
           (DcaRead(AICA_REGISTERS + 0x10004) & 0xFFFF);
    DPRINT1("dcaica: play position at 0, 1, 5, 20, 200 ms: %lu %lu %lu %lu %lu "
            "(44100 Hz: 0 44 220 882 8820); RTC %lu -> %lu\n", Position[0], Position[1],
            Position[2], Position[3], Position[4], Rtc1, Rtc2);

    /* The ring silent again */
    DcaRingStore(0, 0, NULL, DCA_RING_SAMPLES);
    return Position[3];
}

NTSTATUS
NTAPI
DriverEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath)
{
    UNICODE_STRING DeviceName = RTL_CONSTANT_STRING(L"\\Device\\WaveOut0");
    UNICODE_STRING LinkName = RTL_CONSTANT_STRING(L"\\DosDevices\\WaveOut0");
    PDCA_DEVICE Device = &DcaDevice;
    PDEVICE_OBJECT DeviceObject;
    NTSTATUS Status;
    ULONG Moved;

    UNREFERENCED_PARAMETER(RegistryPath);

    KeInitializeSpinLock(&Device->Lock);
    InitializeListHead(&Device->Queue);
    KeInitializeTimerEx(&Device->Timer, NotificationTimer);
    KeInitializeDpc(&Device->Dpc, DcaTimerDpc, Device);
    Device->VolumeLeft = 0xFFFF;
    Device->VolumeRight = 0xFFFF;

    /* No extension: the Plug and Play helper tells this device from its
       function device objects by the extension */
    Status = IoCreateDevice(DriverObject, 0, &DeviceName, FILE_DEVICE_SOUND, 0, FALSE,
                            &DeviceObject);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("dcaica: no device, status 0x%08lx\n", Status);
        return Status;
    }
    DeviceObject->Flags |= DO_DIRECT_IO;
    Status = IoCreateSymbolicLink(&LinkName, &DeviceName);
    if (!NT_SUCCESS(Status))
    {
        IoDeleteDevice(DeviceObject);
        return Status;
    }

    DcaResetAica();
    Moved = DcaSelfTest();
    DPRINT1("dcaica: AICA reset, play position %lu after 20 ms at 44100 Hz (about 882 expected)\n",
            Moved);

    DriverObject->MajorFunction[IRP_MJ_CREATE] = DcaDispatchCreate;
    DriverObject->MajorFunction[IRP_MJ_CLEANUP] = DcaDispatchCleanup;
    DriverObject->MajorFunction[IRP_MJ_CLOSE] = DcaDispatchClose;
    DriverObject->MajorFunction[IRP_MJ_WRITE] = DcaDispatchWrite;
    DriverObject->MajorFunction[IRP_MJ_DEVICE_CONTROL] = DcaDispatchDeviceControl;
    DriverObject->DriverExtension->AddDevice = DcPnpAddDevice;
    DriverObject->MajorFunction[IRP_MJ_PNP] = DcPnpDispatchPnp;
    DriverObject->MajorFunction[IRP_MJ_POWER] = DcPnpDispatchPower;

    DeviceObject->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}
