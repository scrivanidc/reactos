/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Doom sound: the sound effects and the OPL music on waveOut
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * One waveOut stream, 16-bit stereo at snd_samplerate (11025 Hz unless
 * default.cfg says otherwise), fed by a mixer thread: three short buffers
 * of snd_maxslicetime_ms each, refilled as the driver hands them back
 * (CALLBACK_EVENT). The delay from a sound's start to the speaker is
 * those buffers plus what dcaica.sys keeps ahead of the play head.
 *
 * The sound effects (DG_sound_module) are the DMX lumps of the WAD:
 * 8-bit unsigned samples, mixed with the volume and separation of Doom
 * (the levels of Chocolate Doom's i_sdlsound.c), resampled to the output
 * rate.
 *
 * The music (DG_music_module) is Chocolate Doom 2.2.1's OPL player
 * (i_oplmusic.c, music_opl_module): MUS to MIDI, played on an emulated
 * Adlib, the sound of Doom on a PC. Its chip is DBOPL (DOSBox), driven by
 * opl_dc_driver below, which is that release's opl_sdl.c with Win32
 * locks and this mixer in place of SDL_mixer. snd_musicdevice 0 in
 * default.cfg (or -nomusic) turns the music off, which saves the CPU time
 * of the emulation. The chip's output is doubled: next to the sound
 * effects at their full scale it was faint.
 *
 * One difference from opl_sdl.c: a callback taken from the queue is not
 * run when the queue was cleared while it waited for callback_lock. A
 * song stopped then (I_OPL_StopSong frees the tracks under OPL_Lock) had
 * its callback run on the freed track, which kept the old song playing
 * from freed memory and broke the heap: Doom hung on starting a level.
 */

#include "doomtype.h"
#include "deh_str.h"
#include "i_sound.h"
#include "m_misc.h"
#include "w_wad.h"
#include "z_zone.h"

#include "opl.h"
#include "opl_internal.h"
#include "opl_queue.h"
#include "dbopl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>

#define DC_CHANNELS     16
#define DC_BUFFERS      3
#define DC_OPL_GAIN     2

/* default.cfg variables that i_sound.c binds for the SDL module; unused */
int use_libsamplerate = 0;
float libsamplerate_scale = 0.65f;

/* The mixer ------------------------------------------------------------- */

static CRITICAL_SECTION DcMixLock;
static BOOL DcMixLockReady;
static HWAVEOUT DcWave;
static WAVEHDR DcHeaders[DC_BUFFERS];
static short *DcBufferMemory;
static int *DcAccumulator;
static unsigned int DcBufferSamples;
static unsigned int DcRate;
static HANDLE DcEvent;
static HANDLE DcThread;
static volatile LONG DcStopping;
static int DcUsers;
static boolean DcMixerFailed;

/* Set by opl_dc_driver: the mixer then asks it for the music first. The
 * mixer holds DcOplLock while it does, so the driver's shutdown waits */
static CRITICAL_SECTION DcOplLock;
static boolean DcOplActive;
static void DcOplFill(int *Out, unsigned int Samples);

typedef struct
{
    const unsigned char *Data;
    unsigned int Length;
    unsigned int Rate;
} DC_SFX;

typedef struct
{
    const DC_SFX *Sfx;
    unsigned int Position;  /* 16.16 samples */
    unsigned int Step;      /* 16.16 */
    int Left, Right;        /* 0-254 */
} DC_CHANNEL;

static DC_CHANNEL DcChannels[DC_CHANNELS];

static void
DcFillBuffer(WAVEHDR *Header)
{
    short *Out = (short *)Header->lpData;
    int *Acc = DcAccumulator;
    unsigned int Samples = DcBufferSamples;
    unsigned int i, c;

    EnterCriticalSection(&DcOplLock);
    if (DcOplActive)
        DcOplFill(Acc, Samples);
    else
        memset(Acc, 0, Samples * 2 * sizeof(int));
    LeaveCriticalSection(&DcOplLock);

    EnterCriticalSection(&DcMixLock);
    for (c = 0; c < DC_CHANNELS; c++)
    {
        DC_CHANNEL *Ch = &DcChannels[c];
        const unsigned char *Data;
        unsigned int Position, Step, End;
        int Left, Right;

        if (!Ch->Sfx)
            continue;
        Data = Ch->Sfx->Data;
        End = Ch->Sfx->Length << 16;
        Position = Ch->Position;
        Step = Ch->Step;
        Left = Ch->Left;
        Right = Ch->Right;
        for (i = 0; i < Samples; i++)
        {
            int Sample;

            if (Position >= End)
            {
                Ch->Sfx = NULL;
                break;
            }
            Sample = (int)Data[Position >> 16] - 128;
            Acc[i * 2] += Sample * Left;
            Acc[i * 2 + 1] += Sample * Right;
            Position += Step;
        }
        Ch->Position = Position;
    }
    LeaveCriticalSection(&DcMixLock);

    for (i = 0; i < Samples * 2; i++)
    {
        int Value = Acc[i];

        if (Value > 32767)
            Value = 32767;
        else if (Value < -32768)
            Value = -32768;
        Out[i] = (short)Value;
    }
}

static void
DcQueueBuffer(WAVEHDR *Header)
{
    DcFillBuffer(Header);
    Header->dwFlags &= ~WHDR_DONE;
    waveOutWrite(DcWave, Header, sizeof(*Header));
}

static DWORD WINAPI
DcMixerThread(LPVOID Parameter)
{
    unsigned int i;

    (void)Parameter;
    while (!DcStopping)
    {
        WaitForSingleObject(DcEvent, 250);
        if (DcStopping)
            break;
        for (i = 0; i < DC_BUFFERS; i++)
        {
            if (DcHeaders[i].dwFlags & WHDR_DONE)
                DcQueueBuffer(&DcHeaders[i]);
        }
    }
    return 0;
}

static void
DcMixerClose(void)
{
    unsigned int i;

    if (DcThread)
    {
        InterlockedExchange(&DcStopping, 1);
        SetEvent(DcEvent);
        WaitForSingleObject(DcThread, 2000);
        CloseHandle(DcThread);
        DcThread = NULL;
    }
    if (DcWave)
    {
        waveOutReset(DcWave);
        for (i = 0; i < DC_BUFFERS; i++)
        {
            if (DcHeaders[i].dwFlags & WHDR_PREPARED)
                waveOutUnprepareHeader(DcWave, &DcHeaders[i], sizeof(WAVEHDR));
        }
        waveOutClose(DcWave);
        DcWave = NULL;
    }
    if (DcEvent)
    {
        CloseHandle(DcEvent);
        DcEvent = NULL;
    }
    free(DcBufferMemory);
    DcBufferMemory = NULL;
    free(DcAccumulator);
    DcAccumulator = NULL;
}

/* Opens the stream for the first user (the sound effects or the music) */
static boolean
DcMixerStart(void)
{
    WAVEFORMATEX Format;
    MMRESULT Result;
    unsigned int i, Ms;

    if (DcUsers)
    {
        DcUsers++;
        return true;
    }
    if (DcMixerFailed)
        return false;

    if (!DcMixLockReady)
    {
        InitializeCriticalSection(&DcMixLock);
        InitializeCriticalSection(&DcOplLock);
        DcMixLockReady = TRUE;
    }
    memset(DcChannels, 0, sizeof(DcChannels));
    memset(DcHeaders, 0, sizeof(DcHeaders));

    DcRate = snd_samplerate;
    if (DcRate != 11025 && DcRate != 22050 && DcRate != 44100)
        DcRate = 11025;
    Ms = snd_maxslicetime_ms;
    if (Ms < 10)
        Ms = 10;
    else if (Ms > 200)
        Ms = 200;
    DcBufferSamples = DcRate * Ms / 1000;

    DcEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
    DcBufferMemory = malloc(DC_BUFFERS * DcBufferSamples * 2 * sizeof(short));
    DcAccumulator = malloc(DcBufferSamples * 2 * sizeof(int));
    if (!DcEvent || !DcBufferMemory || !DcAccumulator)
        goto Fail;

    Format.wFormatTag = WAVE_FORMAT_PCM;
    Format.nChannels = 2;
    Format.nSamplesPerSec = DcRate;
    Format.wBitsPerSample = 16;
    Format.nBlockAlign = 4;
    Format.nAvgBytesPerSec = DcRate * 4;
    Format.cbSize = 0;
    Result = waveOutOpen(&DcWave, WAVE_MAPPER, &Format, (DWORD_PTR)DcEvent,
                         0, CALLBACK_EVENT);
    if (Result != MMSYSERR_NOERROR)
    {
        printf("I_DcSound: waveOutOpen %u Hz failed (%u)\n", DcRate, Result);
        DcWave = NULL;
        goto Fail;
    }

    for (i = 0; i < DC_BUFFERS; i++)
    {
        DcHeaders[i].lpData = (LPSTR)(DcBufferMemory + i * DcBufferSamples * 2);
        DcHeaders[i].dwBufferLength = DcBufferSamples * 4;
        if (waveOutPrepareHeader(DcWave, &DcHeaders[i], sizeof(WAVEHDR)) != MMSYSERR_NOERROR)
            goto Fail;
    }
    /* Silence first: the thread refills each buffer once it is played */
    for (i = 0; i < DC_BUFFERS; i++)
        DcQueueBuffer(&DcHeaders[i]);

    DcStopping = 0;
    DcThread = CreateThread(NULL, 0, DcMixerThread, NULL, 0, NULL);
    if (!DcThread)
        goto Fail;
    SetThreadPriority(DcThread, THREAD_PRIORITY_HIGHEST);

    printf("I_DcSound: waveOut %u Hz, %u buffers of %u samples\n",
           DcRate, DC_BUFFERS, DcBufferSamples);
    DcUsers = 1;
    return true;

Fail:
    DcMixerClose();
    DcMixerFailed = true;
    return false;
}

static void
DcMixerRelease(void)
{
    if (DcUsers && --DcUsers == 0)
        DcMixerClose();
}

/* Sound effects ---------------------------------------------------------- */

static boolean DcSfxReady;
static boolean DcUseSfxPrefix;

/* A DMX sound lump: format 3, the rate, the length, then the samples with
 * 16 bytes of padding on each side (i_sdlsound.c) */
static DC_SFX *
DcLoadSfx(sfxinfo_t *Info)
{
    const unsigned char *Lump;
    unsigned int LumpLength, Rate, Length;
    DC_SFX *Sfx;

    if (Info->driver_data)
        return Info->driver_data;
    if (Info->lumpnum < 0)
        return NULL;

    Lump = W_CacheLumpNum(Info->lumpnum, PU_STATIC);
    LumpLength = W_LumpLength(Info->lumpnum);
    Rate = Lump[2] | (Lump[3] << 8);
    Length = Lump[4] | (Lump[5] << 8) | (Lump[6] << 16) | ((unsigned int)Lump[7] << 24);
    if (LumpLength < 8 || Lump[0] != 3 || Lump[1] != 0 ||
        Length > LumpLength - 8 || Length <= 48 || Rate == 0)
    {
        W_ReleaseLumpNum(Info->lumpnum);
        return NULL;
    }
    Length -= 32;
    Sfx = malloc(sizeof(*Sfx) + Length);
    if (Sfx)
    {
        Sfx->Data = (const unsigned char *)(Sfx + 1);
        Sfx->Length = Length;
        Sfx->Rate = Rate;
        memcpy(Sfx + 1, Lump + 8 + 16, Length);
        Info->driver_data = Sfx;
    }
    W_ReleaseLumpNum(Info->lumpnum);
    return Sfx;
}

static void
DcSetLevels(DC_CHANNEL *Ch, int Vol, int Sep)
{
    Ch->Left = ((254 - Sep) * Vol) / 127;
    Ch->Right = (Sep * Vol) / 127;
}

static boolean
DcSfxInit(boolean UseSfxPrefix)
{
    DcUseSfxPrefix = UseSfxPrefix;
    DcSfxReady = DcMixerStart();
    return DcSfxReady;
}

static void
DcSfxShutdown(void)
{
    if (!DcSfxReady)
        return;
    EnterCriticalSection(&DcMixLock);
    memset(DcChannels, 0, sizeof(DcChannels));
    LeaveCriticalSection(&DcMixLock);
    DcSfxReady = false;
    DcMixerRelease();
}

static int
DcSfxGetLumpNum(sfxinfo_t *Info)
{
    char Name[9];

    if (Info->link)
        Info = Info->link;
    if (DcUseSfxPrefix)
        M_snprintf(Name, sizeof(Name), "ds%s", DEH_String(Info->name));
    else
        M_StringCopy(Name, DEH_String(Info->name), sizeof(Name));
    return W_GetNumForName(Name);
}

static void
DcSfxUpdate(void)
{
}

static void
DcSfxUpdateParams(int Channel, int Vol, int Sep)
{
    if (!DcSfxReady || Channel < 0 || Channel >= DC_CHANNELS)
        return;
    EnterCriticalSection(&DcMixLock);
    DcSetLevels(&DcChannels[Channel], Vol, Sep);
    LeaveCriticalSection(&DcMixLock);
}

static int
DcSfxStart(sfxinfo_t *Info, int Channel, int Vol, int Sep)
{
    DC_SFX *Sfx;
    DC_CHANNEL *Ch;

    if (!DcSfxReady || Channel < 0 || Channel >= DC_CHANNELS)
        return -1;
    Sfx = DcLoadSfx(Info);
    if (!Sfx)
        return -1;
    EnterCriticalSection(&DcMixLock);
    Ch = &DcChannels[Channel];
    Ch->Sfx = Sfx;
    Ch->Position = 0;
    Ch->Step = (unsigned int)(((unsigned long long)Sfx->Rate << 16) / DcRate);
    DcSetLevels(Ch, Vol, Sep);
    LeaveCriticalSection(&DcMixLock);
    return Channel;
}

static void
DcSfxStop(int Channel)
{
    if (!DcSfxReady || Channel < 0 || Channel >= DC_CHANNELS)
        return;
    EnterCriticalSection(&DcMixLock);
    DcChannels[Channel].Sfx = NULL;
    LeaveCriticalSection(&DcMixLock);
}

static boolean
DcSfxIsPlaying(int Channel)
{
    if (!DcSfxReady || Channel < 0 || Channel >= DC_CHANNELS)
        return false;
    return DcChannels[Channel].Sfx != NULL;
}

static void
DcSfxCache(sfxinfo_t *Sounds, int Count)
{
    /* Loaded on first use */
    (void)Sounds;
    (void)Count;
}

static snddevice_t DcSfxDevices[] =
{
    SNDDEVICE_SB, SNDDEVICE_PAS, SNDDEVICE_GUS, SNDDEVICE_WAVEBLASTER,
    SNDDEVICE_SOUNDCANVAS, SNDDEVICE_AWE32,
};

sound_module_t DG_sound_module =
{
    DcSfxDevices,
    sizeof(DcSfxDevices) / sizeof(DcSfxDevices[0]),
    DcSfxInit,
    DcSfxShutdown,
    DcSfxGetLumpNum,
    DcSfxUpdate,
    DcSfxUpdateParams,
    DcSfxStart,
    DcSfxStop,
    DcSfxIsPlaying,
    DcSfxCache,
};

/* OPL driver: Chocolate Doom 2.2.1 opl_sdl.c on this mixer ----------------- */

typedef struct
{
    unsigned int rate;
    unsigned int enabled;
    unsigned int value;
    uint64_t expire_time;
} opl_timer_t;

static CRITICAL_SECTION callback_lock;
static CRITICAL_SECTION callback_queue_lock;
static opl_callback_queue_t *callback_queue;
static uint64_t current_time;
static unsigned int callback_generation;  /* counts the clears of the queue */
static int opl_dc_paused;
static uint64_t pause_offset;
static Chip opl_chip;
static int opl_opl3mode;
static Bit32s *opl_mix_buffer;
static int register_num;
static opl_timer_t timer1 = { 12500, 0, 0, 0 };
static opl_timer_t timer2 = { 3125, 0, 0, 0 };

static void
AdvanceTime(unsigned int nsamples)
{
    opl_callback_t callback;
    void *callback_data;
    unsigned int generation;
    boolean current;
    uint64_t us;

    EnterCriticalSection(&callback_queue_lock);
    us = ((uint64_t) nsamples * OPL_SECOND) / DcRate;
    current_time += us;
    if (opl_dc_paused)
        pause_offset += us;

    while (!OPL_Queue_IsEmpty(callback_queue)
        && current_time >= OPL_Queue_Peek(callback_queue) + pause_offset)
    {
        if (!OPL_Queue_Pop(callback_queue, &callback, &callback_data))
            break;
        generation = callback_generation;
        /* As opl_sdl.c: the callback runs under callback_lock (OPL_Lock
         * holds it off) but not the queue lock (it may queue the next);
         * not at all if the queue was cleared in between (the header) */
        LeaveCriticalSection(&callback_queue_lock);
        EnterCriticalSection(&callback_lock);
        EnterCriticalSection(&callback_queue_lock);
        current = (generation == callback_generation);
        LeaveCriticalSection(&callback_queue_lock);
        if (current)
            callback(callback_data);
        LeaveCriticalSection(&callback_lock);
        EnterCriticalSection(&callback_queue_lock);
    }
    LeaveCriticalSection(&callback_queue_lock);
}

static void
OplGenerate(int *Out, unsigned int nsamples)
{
    unsigned int i;

    EnterCriticalSection(&callback_lock);
    if (opl_opl3mode)
    {
        Chip__GenerateBlock3(&opl_chip, nsamples, opl_mix_buffer);
        for (i = 0; i < nsamples; ++i)
        {
            Out[i * 2] = opl_mix_buffer[i * 2] * DC_OPL_GAIN;
            Out[i * 2 + 1] = opl_mix_buffer[i * 2 + 1] * DC_OPL_GAIN;
        }
    }
    else
    {
        Chip__GenerateBlock2(&opl_chip, nsamples, opl_mix_buffer);
        for (i = 0; i < nsamples; ++i)
        {
            Out[i * 2] = opl_mix_buffer[i] * DC_OPL_GAIN;
            Out[i * 2 + 1] = opl_mix_buffer[i] * DC_OPL_GAIN;
        }
    }
    LeaveCriticalSection(&callback_lock);
}

/* The mixer's music: the chip's output up to each queued callback, then
 * the callback, as OPL_Mix_Callback does */
static void
DcOplFill(int *Out, unsigned int Samples)
{
    unsigned int filled = 0;

    while (filled < Samples)
    {
        uint64_t next_callback_time;
        uint64_t nsamples;

        EnterCriticalSection(&callback_queue_lock);
        if (opl_dc_paused || OPL_Queue_IsEmpty(callback_queue))
        {
            nsamples = Samples - filled;
        }
        else
        {
            next_callback_time = OPL_Queue_Peek(callback_queue) + pause_offset;
            if (next_callback_time <= current_time)
                nsamples = 0;
            else
            {
                nsamples = (next_callback_time - current_time) * DcRate;
                nsamples = (nsamples + OPL_SECOND - 1) / OPL_SECOND;
            }
            if (nsamples > Samples - filled)
                nsamples = Samples - filled;
        }
        LeaveCriticalSection(&callback_queue_lock);

        if (nsamples)
            OplGenerate(Out + filled * 2, (unsigned int)nsamples);
        filled += (unsigned int)nsamples;
        AdvanceTime((unsigned int)nsamples);
    }
}

static void
OPL_DC_Shutdown(void)
{
    if (!callback_queue)
        return;
    /* i_oplmusic.c shuts down without OPL_Lock held, so the mixer is not
     * stuck on callback_lock while it holds DcOplLock */
    EnterCriticalSection(&DcOplLock);
    DcOplActive = false;
    LeaveCriticalSection(&DcOplLock);
    DcMixerRelease();
    OPL_Queue_Destroy(callback_queue);
    callback_queue = NULL;
    free(opl_mix_buffer);
    opl_mix_buffer = NULL;
    DeleteCriticalSection(&callback_lock);
    DeleteCriticalSection(&callback_queue_lock);
}

static int
OPL_DC_Init(unsigned int port_base)
{
    (void)port_base;

    if (!DcMixerStart())
        return 0;

    opl_dc_paused = 0;
    pause_offset = 0;
    current_time = 0;
    register_num = 0;
    callback_queue = OPL_Queue_Create();
    opl_mix_buffer = malloc(DcBufferSamples * sizeof(Bit32s) * 2);
    if (!callback_queue || !opl_mix_buffer)
    {
        free(opl_mix_buffer);
        opl_mix_buffer = NULL;
        if (callback_queue)
            OPL_Queue_Destroy(callback_queue);
        callback_queue = NULL;
        DcMixerRelease();
        return 0;
    }
    InitializeCriticalSection(&callback_lock);
    InitializeCriticalSection(&callback_queue_lock);

    DBOPL_InitTables();
    Chip__Chip(&opl_chip);
    Chip__Setup(&opl_chip, DcRate);
    opl_opl3mode = 0;

    EnterCriticalSection(&DcOplLock);
    DcOplActive = true;
    LeaveCriticalSection(&DcOplLock);
    return 1;
}

static unsigned int
OPL_DC_PortRead(opl_port_t port)
{
    unsigned int result = 0;

    if (port == OPL_REGISTER_PORT_OPL3)
        return 0xff;
    if (timer1.enabled && current_time > timer1.expire_time)
    {
        result |= 0x80;
        result |= 0x40;
    }
    if (timer2.enabled && current_time > timer2.expire_time)
    {
        result |= 0x80;
        result |= 0x20;
    }
    return result;
}

static void
OPLTimer_CalculateEndTime(opl_timer_t *timer)
{
    int tics;

    if (timer->enabled)
    {
        tics = 0x100 - timer->value;
        timer->expire_time = current_time
                           + ((uint64_t) tics * OPL_SECOND) / timer->rate;
    }
}

static void
WriteRegister(unsigned int reg_num, unsigned int value)
{
    switch (reg_num)
    {
        case OPL_REG_TIMER1:
            timer1.value = value;
            OPLTimer_CalculateEndTime(&timer1);
            break;
        case OPL_REG_TIMER2:
            timer2.value = value;
            OPLTimer_CalculateEndTime(&timer2);
            break;
        case OPL_REG_TIMER_CTRL:
            if (value & 0x80)
            {
                timer1.enabled = 0;
                timer2.enabled = 0;
            }
            else
            {
                if ((value & 0x40) == 0)
                {
                    timer1.enabled = (value & 0x01) != 0;
                    OPLTimer_CalculateEndTime(&timer1);
                }
                if ((value & 0x20) == 0)
                {
                    /* opl_sdl.c sets timer1 here, a slip: timer 2 */
                    timer2.enabled = (value & 0x02) != 0;
                    OPLTimer_CalculateEndTime(&timer2);
                }
            }
            break;
        case OPL_REG_NEW:
            opl_opl3mode = value & 0x01;
            /* fall through */
        default:
            Chip__WriteReg(&opl_chip, reg_num, value);
            break;
    }
}

static void
OPL_DC_PortWrite(opl_port_t port, unsigned int value)
{
    if (port == OPL_REGISTER_PORT)
        register_num = value;
    else if (port == OPL_REGISTER_PORT_OPL3)
        register_num = value | 0x100;
    else if (port == OPL_DATA_PORT)
        WriteRegister(register_num, value);
}

static void
OPL_DC_SetCallback(uint64_t us, opl_callback_t callback, void *data)
{
    EnterCriticalSection(&callback_queue_lock);
    OPL_Queue_Push(callback_queue, callback, data,
                   current_time - pause_offset + us);
    LeaveCriticalSection(&callback_queue_lock);
}

static void
OPL_DC_ClearCallbacks(void)
{
    EnterCriticalSection(&callback_queue_lock);
    OPL_Queue_Clear(callback_queue);
    callback_generation++;
    LeaveCriticalSection(&callback_queue_lock);
}

static void
OPL_DC_Lock(void)
{
    EnterCriticalSection(&callback_lock);
}

static void
OPL_DC_Unlock(void)
{
    LeaveCriticalSection(&callback_lock);
}

static void
OPL_DC_SetPaused(int paused)
{
    opl_dc_paused = paused;
}

static void
OPL_DC_AdjustCallbacks(float factor)
{
    EnterCriticalSection(&callback_queue_lock);
    OPL_Queue_AdjustCallbacks(callback_queue, current_time, factor);
    LeaveCriticalSection(&callback_queue_lock);
}

opl_driver_t opl_dc_driver =
{
    "DC",
    OPL_DC_Init,
    OPL_DC_Shutdown,
    OPL_DC_PortRead,
    OPL_DC_PortWrite,
    OPL_DC_SetCallback,
    OPL_DC_ClearCallbacks,
    OPL_DC_Lock,
    OPL_DC_Unlock,
    OPL_DC_SetPaused,
    OPL_DC_AdjustCallbacks,
};

/* Music: music_opl_module, or nothing when its init failed --------------- */

static boolean DcMusicReady;

/* The song changes, on the serial port too (doom.log is lost when the
 * console is switched off) */
static void
DcMusicTrace(const char *What, const void *Handle, int Length)
{
    char Text[96];

    wsprintfA(Text, "doom: music %s %p %d\n", What, Handle, Length);
    OutputDebugStringA(Text);
}

static boolean
DcMusicInit(void)
{
    if (snd_musicdevice == SNDDEVICE_NONE)
    {
        printf("I_DcSound: no music (snd_musicdevice 0)\n");
        return false;
    }
    DcMusicReady = music_opl_module.Init();
    printf("I_DcSound: OPL music %s\n", DcMusicReady ? "on" : "failed");
    return DcMusicReady;
}

static void
DcMusicShutdown(void)
{
    if (DcMusicReady)
        music_opl_module.Shutdown();
    DcMusicReady = false;
}

static void
DcMusicSetVolume(int Volume)
{
    if (DcMusicReady)
        music_opl_module.SetMusicVolume(Volume);
}

static void
DcMusicPause(void)
{
    if (DcMusicReady)
        music_opl_module.PauseMusic();
}

static void
DcMusicResume(void)
{
    if (DcMusicReady)
        music_opl_module.ResumeMusic();
}

static void *
DcMusicRegister(void *Data, int Length)
{
    void *Handle;

    if (!DcMusicReady)
        return NULL;
    Handle = music_opl_module.RegisterSong(Data, Length);
    DcMusicTrace("registered", Handle, Length);
    return Handle;
}

static void
DcMusicUnregister(void *Handle)
{
    if (DcMusicReady && Handle)
    {
        music_opl_module.UnRegisterSong(Handle);
        DcMusicTrace("unregistered", Handle, 0);
    }
}

static void
DcMusicPlay(void *Handle, boolean Looping)
{
    if (DcMusicReady && Handle)
    {
        /* Its tracks start whole before the first callback can run */
        OPL_DC_Lock();
        music_opl_module.PlaySong(Handle, Looping);
        OPL_DC_Unlock();
        DcMusicTrace("playing", Handle, Looping);
    }
}

static void
DcMusicStop(void)
{
    if (DcMusicReady)
    {
        music_opl_module.StopSong();
        DcMusicTrace("stopped", NULL, 0);
    }
}

static boolean
DcMusicIsPlaying(void)
{
    return DcMusicReady ? music_opl_module.MusicIsPlaying() : false;
}

static void
DcMusicPoll(void)
{
    if (DcMusicReady && music_opl_module.Poll)
        music_opl_module.Poll();
}

static snddevice_t DcMusicDevices[] =
{
    SNDDEVICE_PAS, SNDDEVICE_GUS, SNDDEVICE_WAVEBLASTER,
    SNDDEVICE_SOUNDCANVAS, SNDDEVICE_GENMIDI, SNDDEVICE_AWE32,
    SNDDEVICE_ADLIB, SNDDEVICE_SB,
};

music_module_t DG_music_module =
{
    DcMusicDevices,
    sizeof(DcMusicDevices) / sizeof(DcMusicDevices[0]),
    DcMusicInit,
    DcMusicShutdown,
    DcMusicSetVolume,
    DcMusicPause,
    DcMusicResume,
    DcMusicRegister,
    DcMusicUnregister,
    DcMusicPlay,
    DcMusicStop,
    DcMusicIsPlaying,
    DcMusicPoll,
};
