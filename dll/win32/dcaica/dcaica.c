/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Wave output user-mode driver for the AICA (dcaica.sys)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The MME driver winmm loads for the Drivers32 "wave" entry, built like
 * sndblst.dll on the MME-Buddy library (sdk/lib/drivers/sound/mmebuddy):
 * MME-Buddy keeps the wave headers and streams them to \\.\WaveOut0 with
 * WriteFileEx from its sound thread. The device calls are this file's own
 * (the mment4 ones pass the capabilities buffer as input and ignore the
 * result of a format query).
 *
 * Volume: WAVE_DD_VOLUME carries Left and Right from 0 to 0xFFFF, as the
 * two halves of a waveOutSetVolume value.
 *
 * Mixer: one destination, the speakers (master volume and mute), with one
 * source, the wave output (wave volume and mute). The values live in the
 * kernel driver (IOCTL_DCA_GET_MIXER and IOCTL_DCA_SET_MIXER, on a handle
 * opened for reading, so that the mixer works while a program plays).
 *
 * Change notices: a mixer opened with a window to notify (CALLBACK_WINDOW,
 * which winmm passes on as its own function and the window), in whatever
 * process, gets MM_MIXM_CONTROL_CHANGE when a control changes, as from the
 * Windows drivers (the volume icon shows the mute switch, the volume
 * control windows follow each other). The kernel driver keeps the window
 * per handle of an open mixer, and the program that changes a control
 * posts the notices.
 */

#define WIN32_NO_STATUS
#define _INC_WINDOWS
#define COM_NO_WINDOWS_H

#include <stdarg.h>

#include <windef.h>
#include <winbase.h>
#include <winuser.h>
#include <winioctl.h>

#include <sndtypes.h>
#include <mmddk.h>
#include <ntddsnd.h>
#include <mmebuddy.h>
#include <mmebuddy_debug.h>
#include <drivers/sh4/dcaica.h>

#define DCA_DEVICE_PATH     L"\\\\.\\WaveOut0"

/* Mixer lines and controls: line IDs as the Windows drivers give them
   (destination n is 0xFFFF0000 + n, sources count from 0), which the
   volume control assumes for its first window */
#define DCA_LINE_SPEAKERS           0xFFFF0000
#define DCA_LINE_WAVE               0x00000000
#define DCA_CONTROL_MASTER_VOLUME   0
#define DCA_CONTROL_MASTER_MUTE     1
#define DCA_CONTROL_WAVE_VOLUME     2
#define DCA_CONTROL_WAVE_MUTE       3
#define DCA_CONTROLS                4
#define DCA_QUERY_MASK              0x0000000F  /* MIXER_*F_QUERYMASK */

static
MMRESULT
DcaOpenDevice(
    _In_ PSOUND_DEVICE SoundDevice,
    _In_ BOOLEAN ReadOnly,
    _Out_ PHANDLE Handle)
{
    PVOID Path;
    MMRESULT Result;

    Result = GetSoundDeviceIdentifier(SoundDevice, &Path);
    if (!MMSUCCESS(Result))
        return TranslateInternalMmResult(Result);
    return OpenKernelSoundDeviceByName((PWSTR)Path, ReadOnly, Handle);
}

static
MMRESULT
DcaGetCapabilities(
    _In_ PSOUND_DEVICE SoundDevice,
    _In_ DWORD DeviceId,
    _Out_ PVOID Capabilities,
    _In_ DWORD CapabilitiesSize)
{
    MMRESULT Result;
    HANDLE Handle;

    UNREFERENCED_PARAMETER(DeviceId);

    Result = DcaOpenDevice(SoundDevice, TRUE, &Handle);
    if (!MMSUCCESS(Result))
        return Result;
    Result = SyncOverlappedDeviceIoControl(Handle, IOCTL_WAVE_GET_CAPABILITIES, NULL, 0,
                                           Capabilities, CapabilitiesSize, NULL);
    CloseKernelSoundDevice(Handle);
    return MMSUCCESS(Result) ? MMSYSERR_NOERROR : TranslateInternalMmResult(Result);
}

static
MMRESULT
DcaQueryFormat(
    _In_ PSOUND_DEVICE SoundDevice,
    _In_ PWAVEFORMATEX Format,
    _In_ DWORD FormatSize)
{
    MMRESULT Result;
    HANDLE Handle;

    Result = DcaOpenDevice(SoundDevice, TRUE, &Handle);
    if (!MMSUCCESS(Result))
        return Result;
    Result = SyncOverlappedDeviceIoControl(Handle, IOCTL_WAVE_QUERY_FORMAT, Format, FormatSize,
                                           NULL, 0, NULL);
    CloseKernelSoundDevice(Handle);
    return MMSUCCESS(Result) ? MMSYSERR_NOERROR : WAVERR_BADFORMAT;
}

static
MMRESULT
DcaOpen(
    _In_ PSOUND_DEVICE SoundDevice,
    _Out_ PVOID *Handle)
{
    return DcaOpenDevice(SoundDevice, FALSE, (PHANDLE)Handle);
}

static
MMRESULT
DcaClose(
    _In_ PSOUND_DEVICE_INSTANCE SoundDeviceInstance,
    _In_ PVOID Handle)
{
    UNREFERENCED_PARAMETER(SoundDeviceInstance);
    return CloseKernelSoundDevice((HANDLE)Handle);
}

static
HANDLE
DcaInstanceHandle(
    _In_ PSOUND_DEVICE_INSTANCE SoundDeviceInstance)
{
    PVOID Handle = NULL;

    GetSoundDeviceInstanceHandle(SoundDeviceInstance, &Handle);
    return (HANDLE)Handle;
}

static
MMRESULT
DcaSetFormat(
    _In_ PSOUND_DEVICE_INSTANCE SoundDeviceInstance,
    _In_ DWORD DeviceId,
    _In_ PWAVEFORMATEX Format,
    _In_ DWORD FormatSize)
{
    MMRESULT Result;

    UNREFERENCED_PARAMETER(DeviceId);

    HANDLE Handle = DcaInstanceHandle(SoundDeviceInstance);

    Result = SyncOverlappedDeviceIoControl(Handle, IOCTL_WAVE_SET_FORMAT, Format, FormatSize,
                                           NULL, 0, NULL);
    if (MMSUCCESS(Result))
        return MMSYSERR_NOERROR;

    /* MME-Buddy keeps the instance (and its handle) of an open that fails
       here: the device would stay taken for writing */
    CloseKernelSoundDevice(Handle);
    return WAVERR_BADFORMAT;
}

static
MMRESULT
DcaGetPosition(
    _In_ PSOUND_DEVICE_INSTANCE SoundDeviceInstance,
    _In_ MMTIME *Time)
{
    MMRESULT Result;
    ULONG Bytes = 0;

    Result = SyncOverlappedDeviceIoControl(DcaInstanceHandle(SoundDeviceInstance),
                                           IOCTL_WAVE_GET_POSITION, NULL, 0,
                                           &Bytes, sizeof(Bytes), NULL);
    if (!MMSUCCESS(Result))
        return TranslateInternalMmResult(Result);
    Time->wType = TIME_BYTES;
    Time->u.cb = Bytes;
    return MMSYSERR_NOERROR;
}

/* Reset: the driver cancels the writes it still holds, so MME-Buddy does
   not wait for the rings to take them */
static
MMRESULT
DcaResetStream(
    _In_ PSOUND_DEVICE_INSTANCE SoundDeviceInstance,
    _In_ MMDEVICE_TYPE DeviceType,
    _In_ BOOLEAN StartReset)
{
    ULONG State = WAVE_DD_RESET;

    UNREFERENCED_PARAMETER(DeviceType);

    if (!StartReset)
        return MMSYSERR_NOERROR;
    SyncOverlappedDeviceIoControl(DcaInstanceHandle(SoundDeviceInstance),
                                  IOCTL_WAVE_SET_STATE, &State, sizeof(State), NULL, 0, NULL);
    return MMSYSERR_NOERROR;
}

static
MMRESULT
DcaGetVolume(
    _In_ PSOUND_DEVICE_INSTANCE SoundDeviceInstance,
    _In_ DWORD DeviceId,
    _Out_ PDWORD Volume)
{
    WAVE_DD_VOLUME Levels;
    MMRESULT Result;

    UNREFERENCED_PARAMETER(DeviceId);

    Result = SyncOverlappedDeviceIoControl(DcaInstanceHandle(SoundDeviceInstance),
                                           IOCTL_WAVE_GET_VOLUME, NULL, 0,
                                           &Levels, sizeof(Levels), NULL);
    if (!MMSUCCESS(Result))
        return TranslateInternalMmResult(Result);
    *Volume = (Levels.Left & 0xFFFF) | ((Levels.Right & 0xFFFF) << 16);
    return MMSYSERR_NOERROR;
}

static
MMRESULT
DcaSetVolume(
    _In_ PSOUND_DEVICE_INSTANCE SoundDeviceInstance,
    _In_ DWORD DeviceId,
    _In_ DWORD Volume)
{
    WAVE_DD_VOLUME Levels;
    MMRESULT Result;

    UNREFERENCED_PARAMETER(DeviceId);

    Levels.Left = LOWORD(Volume);
    Levels.Right = HIWORD(Volume);
    Result = SyncOverlappedDeviceIoControl(DcaInstanceHandle(SoundDeviceInstance),
                                           IOCTL_WAVE_SET_VOLUME, &Levels, sizeof(Levels),
                                           NULL, 0, NULL);
    return MMSUCCESS(Result) ? MMSYSERR_NOERROR : TranslateInternalMmResult(Result);
}

/* Pause (bStart FALSE) and restart */
static
MMRESULT
DcaSetState(
    _In_ PSOUND_DEVICE_INSTANCE SoundDeviceInstance,
    _In_ BOOL bStart)
{
    ULONG State = bStart ? WAVE_DD_PLAY : WAVE_DD_STOP;
    MMRESULT Result;

    Result = SyncOverlappedDeviceIoControl(DcaInstanceHandle(SoundDeviceInstance),
                                           IOCTL_WAVE_SET_STATE, &State, sizeof(State),
                                           NULL, 0, NULL);
    return MMSUCCESS(Result) ? MMSYSERR_NOERROR : TranslateInternalMmResult(Result);
}

/* ---- Mixer ------------------------------------------------------------ */

static
MMRESULT
DcaMixerIo(
    _In_ DWORD IoControl,
    _Inout_ PDCA_MIXER Mixer)
{
    static WCHAR Path[] = DCA_DEVICE_PATH;
    MMRESULT Result;
    HANDLE Handle;

    Result = OpenKernelSoundDeviceByName(Path, TRUE, &Handle);
    if (!MMSUCCESS(Result))
        return MMSYSERR_NODRIVER;
    if (IoControl == IOCTL_DCA_GET_MIXER)
        Result = SyncOverlappedDeviceIoControl(Handle, IoControl, NULL, 0,
                                               Mixer, sizeof(*Mixer), NULL);
    else
        Result = SyncOverlappedDeviceIoControl(Handle, IoControl, Mixer, sizeof(*Mixer),
                                               NULL, 0, NULL);
    CloseKernelSoundDevice(Handle);
    return MMSUCCESS(Result) ? MMSYSERR_NOERROR : MMSYSERR_ERROR;
}

static
MMRESULT
DcaMixerGetCapabilities(
    _In_ PSOUND_DEVICE SoundDevice,
    _In_ DWORD DeviceId,
    _Out_ PVOID Capabilities,
    _In_ DWORD CapabilitiesSize)
{
    LPMIXERCAPSW Caps = Capabilities;

    UNREFERENCED_PARAMETER(SoundDevice);
    UNREFERENCED_PARAMETER(DeviceId);

    if (CapabilitiesSize < sizeof(MIXERCAPSW))
        return MMSYSERR_INVALPARAM;
    ZeroMemory(Caps, sizeof(MIXERCAPSW));
    Caps->wMid = 1;     /* MM_MICROSOFT */
    Caps->wPid = 0x0D;  /* MM_MSFT_GENERIC_WAVEOUT */
    Caps->vDriverVersion = 0x0100;
    lstrcpynW(Caps->szPname, L"Dreamcast AICA Mixer", MAXPNAMELEN);
    Caps->cDestinations = 1;
    return MMSYSERR_NOERROR;
}

/* The open mixers of this process that asked the kernel driver for change
   notices (the mixer entry point is serialized by MME-Buddy) */
static PSOUND_DEVICE_INSTANCE DcaNotifyInstances[DCA_MIXER_NOTIFY_MAX];

static
VOID
DcaMixerAskForNotices(
    _In_opt_ PSOUND_DEVICE_INSTANCE SoundDeviceInstance)
{
    DCA_MIXER_NOTIFY Notify;
    ULONG i, Slot = DCA_MIXER_NOTIFY_MAX;
    HWND Window;

    /* A query by mixer ID has no instance; the callback is known once the
       mixer is open (MME-Buddy stores it after the device's Open) */
    if (!SoundDeviceInstance)
        return;

    /* winmm opens every mixer with CALLBACK_FUNCTION: its own function,
       which posts to the window given as the instance data (mixerOpen,
       dll/win32/winmm/winmm.c). Take a window from either form. */
    if ((SoundDeviceInstance->WinMM.Flags & CALLBACK_TYPEMASK) == CALLBACK_WINDOW)
        Window = (HWND)SoundDeviceInstance->WinMM.ClientCallback;
    else
        Window = (HWND)SoundDeviceInstance->WinMM.ClientCallbackInstanceData;
    if (!Window || !IsWindow(Window))
        return;

    for (i = 0; i < DCA_MIXER_NOTIFY_MAX; i++)
    {
        if (DcaNotifyInstances[i] == SoundDeviceInstance)
            return;
        if (!DcaNotifyInstances[i] && (Slot == DCA_MIXER_NOTIFY_MAX))
            Slot = i;
    }
    if (Slot == DCA_MIXER_NOTIFY_MAX)
        return;

    Notify.Window = (ULONG)(ULONG_PTR)Window;
    Notify.Mixer = (ULONG)(ULONG_PTR)SoundDeviceInstance->WinMM.Handle;
    if (MMSUCCESS(SyncOverlappedDeviceIoControl(DcaInstanceHandle(SoundDeviceInstance),
                                                IOCTL_DCA_MIXER_NOTIFY,
                                                &Notify, sizeof(Notify),
                                                NULL, 0, NULL)))
    {
        DcaNotifyInstances[Slot] = SoundDeviceInstance;
    }
}

/* A control changed: tell every open mixer that asked, in any process */
static
VOID
DcaMixerPostNotices(
    _In_ DWORD ControlId)
{
    static WCHAR Path[] = DCA_DEVICE_PATH;
    DCA_MIXER_NOTIFY Notify[DCA_MIXER_NOTIFY_MAX];
    DWORD Bytes = 0, i;
    HANDLE Handle;

    if (!MMSUCCESS(OpenKernelSoundDeviceByName(Path, TRUE, &Handle)))
        return;
    if (MMSUCCESS(SyncOverlappedDeviceIoControl(Handle, IOCTL_DCA_GET_NOTIFY, NULL, 0,
                                                Notify, sizeof(Notify), &Bytes)))
    {
        for (i = 0; i < Bytes / sizeof(Notify[0]); i++)
        {
            PostMessageW((HWND)(ULONG_PTR)Notify[i].Window,
                         MM_MIXM_CONTROL_CHANGE,
                         (WPARAM)Notify[i].Mixer,
                         (LPARAM)ControlId);
        }
    }
    CloseKernelSoundDevice(Handle);
}

/* The mixer's handle only reads (the wave output's is the one writer) */
static
MMRESULT
DcaMixerOpen(
    _In_ PSOUND_DEVICE SoundDevice,
    _Out_ PVOID *Handle)
{
    return DcaOpenDevice(SoundDevice, TRUE, (PHANDLE)Handle);
}

/* Closing the handle ends its notices in the kernel driver */
static
MMRESULT
DcaMixerClose(
    _In_ PSOUND_DEVICE_INSTANCE SoundDeviceInstance,
    _In_ PVOID Handle)
{
    ULONG i;

    for (i = 0; i < DCA_MIXER_NOTIFY_MAX; i++)
    {
        if (DcaNotifyInstances[i] == SoundDeviceInstance)
            DcaNotifyInstances[i] = NULL;
    }
    return CloseKernelSoundDevice((HANDLE)Handle);
}

static
MMRESULT
DcaMixerSetFormat(
    _In_ PSOUND_DEVICE_INSTANCE SoundDeviceInstance,
    _In_ DWORD DeviceId,
    _In_ PWAVEFORMATEX Format,
    _In_ DWORD FormatSize)
{
    UNREFERENCED_PARAMETER(SoundDeviceInstance);
    UNREFERENCED_PARAMETER(DeviceId);
    UNREFERENCED_PARAMETER(Format);
    UNREFERENCED_PARAMETER(FormatSize);
    return MMSYSERR_NOERROR;
}

static
VOID
DcaMixerFillLine(
    _Out_ LPMIXERLINEW Line,
    _In_ BOOLEAN Wave)
{
    DWORD Size = Line->cbStruct;

    ZeroMemory(Line, sizeof(MIXERLINEW));
    Line->cbStruct = Size;
    Line->dwDestination = 0;
    Line->dwSource = 0;
    Line->cChannels = 2;
    Line->cControls = 2;
    if (Wave)
    {
        Line->dwLineID = DCA_LINE_WAVE;
        Line->fdwLine = MIXERLINE_LINEF_ACTIVE | MIXERLINE_LINEF_SOURCE;
        Line->dwComponentType = MIXERLINE_COMPONENTTYPE_SRC_WAVEOUT;
        Line->cConnections = 0;
        lstrcpynW(Line->szShortName, L"Wave", MIXER_SHORT_NAME_CHARS);
        lstrcpynW(Line->szName, L"Wave", MIXER_LONG_NAME_CHARS);
        Line->Target.dwType = MIXERLINE_TARGETTYPE_WAVEOUT;
    }
    else
    {
        Line->dwLineID = DCA_LINE_SPEAKERS;
        Line->fdwLine = MIXERLINE_LINEF_ACTIVE;
        Line->dwComponentType = MIXERLINE_COMPONENTTYPE_DST_SPEAKERS;
        Line->cConnections = 1;
        lstrcpynW(Line->szShortName, L"Volume", MIXER_SHORT_NAME_CHARS);
        lstrcpynW(Line->szName, L"Volume Control", MIXER_LONG_NAME_CHARS);
        Line->Target.dwType = MIXERLINE_TARGETTYPE_UNDEFINED;
    }
    Line->Target.dwDeviceID = 0;
    Line->Target.wMid = 1;     /* MM_MICROSOFT */
    Line->Target.wPid = 0x0D;  /* MM_MSFT_GENERIC_WAVEOUT */
    Line->Target.vDriverVersion = 0x0100;
    lstrcpynW(Line->Target.szPname, L"Dreamcast AICA", MAXPNAMELEN);
}

static
MMRESULT
DcaMixerGetLineInfo(
    _Inout_ LPMIXERLINEW Line,
    _In_ DWORD Flags)
{
    BOOLEAN Wave;

    if (!Line || Line->cbStruct < sizeof(MIXERLINEW))
        return MMSYSERR_INVALPARAM;

    switch (Flags & DCA_QUERY_MASK)
    {
        case MIXER_GETLINEINFOF_DESTINATION:
            if (Line->dwDestination != 0)
                return MIXERR_INVALLINE;
            Wave = FALSE;
            break;

        case MIXER_GETLINEINFOF_SOURCE:
            if (Line->dwDestination != 0 || Line->dwSource != 0)
                return MIXERR_INVALLINE;
            Wave = TRUE;
            break;

        case MIXER_GETLINEINFOF_LINEID:
            if (Line->dwLineID == DCA_LINE_SPEAKERS)
                Wave = FALSE;
            else if (Line->dwLineID == DCA_LINE_WAVE)
                Wave = TRUE;
            else
                return MIXERR_INVALLINE;
            break;

        case MIXER_GETLINEINFOF_COMPONENTTYPE:
            if (Line->dwComponentType == MIXERLINE_COMPONENTTYPE_DST_SPEAKERS)
                Wave = FALSE;
            else if (Line->dwComponentType == MIXERLINE_COMPONENTTYPE_SRC_WAVEOUT)
                Wave = TRUE;
            else
                return MIXERR_INVALLINE;
            break;

        case MIXER_GETLINEINFOF_TARGETTYPE:
            if (Line->Target.dwType != MIXERLINE_TARGETTYPE_WAVEOUT)
                return MIXERR_INVALLINE;
            Wave = TRUE;
            break;

        default:
            return MMSYSERR_INVALFLAG;
    }
    DcaMixerFillLine(Line, Wave);
    return MMSYSERR_NOERROR;
}

static
VOID
DcaMixerFillControl(
    _Out_ LPMIXERCONTROLW Control,
    _In_ DWORD ControlId)
{
    ZeroMemory(Control, sizeof(MIXERCONTROLW));
    Control->cbStruct = sizeof(MIXERCONTROLW);
    Control->dwControlID = ControlId;
    if (ControlId == DCA_CONTROL_MASTER_VOLUME || ControlId == DCA_CONTROL_WAVE_VOLUME)
    {
        Control->dwControlType = MIXERCONTROL_CONTROLTYPE_VOLUME;
        Control->Bounds.dwMinimum = 0;
        Control->Bounds.dwMaximum = 0xFFFF;
        Control->Metrics.cSteps = 255;
        lstrcpynW(Control->szShortName, L"Volume", MIXER_SHORT_NAME_CHARS);
        lstrcpynW(Control->szName, ControlId == DCA_CONTROL_WAVE_VOLUME ?
                  L"Wave Volume" : L"Master Volume", MIXER_LONG_NAME_CHARS);
    }
    else
    {
        Control->dwControlType = MIXERCONTROL_CONTROLTYPE_MUTE;
        Control->fdwControl = MIXERCONTROL_CONTROLF_UNIFORM;
        Control->Bounds.dwMinimum = 0;
        Control->Bounds.dwMaximum = 1;
        lstrcpynW(Control->szShortName, L"Mute", MIXER_SHORT_NAME_CHARS);
        lstrcpynW(Control->szName, ControlId == DCA_CONTROL_WAVE_MUTE ?
                  L"Wave Mute" : L"Master Mute", MIXER_LONG_NAME_CHARS);
    }
}

static
MMRESULT
DcaMixerGetLineControls(
    _Inout_ LPMIXERLINECONTROLSW Controls,
    _In_ DWORD Flags)
{
    DWORD First;

    if (!Controls || Controls->cbStruct < sizeof(MIXERLINECONTROLSW) ||
        Controls->cbmxctrl < sizeof(MIXERCONTROLW) || !Controls->pamxctrl)
    {
        return MMSYSERR_INVALPARAM;
    }

    switch (Flags & DCA_QUERY_MASK)
    {
        case MIXER_GETLINECONTROLSF_ALL:
            if (Controls->dwLineID != DCA_LINE_SPEAKERS && Controls->dwLineID != DCA_LINE_WAVE)
                return MIXERR_INVALLINE;
            if (Controls->cControls < 2)
                return MMSYSERR_INVALPARAM;
            First = (Controls->dwLineID == DCA_LINE_WAVE) ? DCA_CONTROL_WAVE_VOLUME
                                                          : DCA_CONTROL_MASTER_VOLUME;
            DcaMixerFillControl(Controls->pamxctrl, First);
            DcaMixerFillControl((LPMIXERCONTROLW)((PBYTE)Controls->pamxctrl + Controls->cbmxctrl),
                                First + 1);
            Controls->cControls = 2;
            return MMSYSERR_NOERROR;

        case MIXER_GETLINECONTROLSF_ONEBYID:
            if (Controls->dwControlID >= DCA_CONTROLS)
                return MIXERR_INVALCONTROL;
            DcaMixerFillControl(Controls->pamxctrl, Controls->dwControlID);
            Controls->dwLineID = (Controls->dwControlID >= DCA_CONTROL_WAVE_VOLUME) ?
                                 DCA_LINE_WAVE : DCA_LINE_SPEAKERS;
            Controls->cControls = 1;
            return MMSYSERR_NOERROR;

        case MIXER_GETLINECONTROLSF_ONEBYTYPE:
            if (Controls->dwLineID != DCA_LINE_SPEAKERS && Controls->dwLineID != DCA_LINE_WAVE)
                return MIXERR_INVALLINE;
            First = (Controls->dwLineID == DCA_LINE_WAVE) ? DCA_CONTROL_WAVE_VOLUME
                                                          : DCA_CONTROL_MASTER_VOLUME;
            if (Controls->dwControlType == MIXERCONTROL_CONTROLTYPE_VOLUME)
                DcaMixerFillControl(Controls->pamxctrl, First);
            else if (Controls->dwControlType == MIXERCONTROL_CONTROLTYPE_MUTE)
                DcaMixerFillControl(Controls->pamxctrl, First + 1);
            else
                return MIXERR_INVALCONTROL;
            Controls->cControls = 1;
            return MMSYSERR_NOERROR;

        default:
            return MMSYSERR_INVALFLAG;
    }
}

static
MMRESULT
DcaMixerControlDetails(
    _Inout_ LPMIXERCONTROLDETAILS Details,
    _In_ DWORD Flags,
    _In_ BOOLEAN Set)
{
    PULONG Left, Right, Mute;
    DCA_MIXER Mixer;
    MMRESULT Result;
    PBYTE Item;
    DWORD Channel, Channels;

    if (!Details || Details->cbStruct < sizeof(MIXERCONTROLDETAILS) || !Details->paDetails)
        return MMSYSERR_INVALPARAM;
    if ((Flags & DCA_QUERY_MASK) != MIXER_GETCONTROLDETAILSF_VALUE)
        return MMSYSERR_NOTSUPPORTED;
    if (Details->dwControlID >= DCA_CONTROLS)
        return MIXERR_INVALCONTROL;
    if (Details->cbDetails < sizeof(DWORD))
        return MMSYSERR_INVALPARAM;
    Channels = Details->cChannels ? min(Details->cChannels, 2) : 1;

    Result = DcaMixerIo(IOCTL_DCA_GET_MIXER, &Mixer);
    if (!MMSUCCESS(Result))
        return Result;

    if (Details->dwControlID >= DCA_CONTROL_WAVE_VOLUME)
    {
        Left = &Mixer.WaveLeft;
        Right = &Mixer.WaveRight;
        Mute = &Mixer.WaveMute;
    }
    else
    {
        Left = &Mixer.MasterLeft;
        Right = &Mixer.MasterRight;
        Mute = &Mixer.MasterMute;
    }

    Item = Details->paDetails;
    if (Details->dwControlID == DCA_CONTROL_MASTER_MUTE ||
        Details->dwControlID == DCA_CONTROL_WAVE_MUTE)
    {
        /* Uniform: one value for both sides */
        if (Set)
        {
            *Mute = ((LPMIXERCONTROLDETAILS_BOOLEAN)Item)->fValue ? 1 : 0;
            Result = DcaMixerIo(IOCTL_DCA_SET_MIXER, &Mixer);
            if (MMSUCCESS(Result))
                DcaMixerPostNotices(Details->dwControlID);
            return Result;
        }
        for (Channel = 0; Channel < Channels; Channel++)
            ((LPMIXERCONTROLDETAILS_BOOLEAN)(Item + Channel * Details->cbDetails))->fValue = *Mute;
        return MMSYSERR_NOERROR;
    }

    if (Set)
    {
        *Left = min(((LPMIXERCONTROLDETAILS_UNSIGNED)Item)->dwValue, 0xFFFF);
        if (Channels == 2)
            Item += Details->cbDetails;
        *Right = min(((LPMIXERCONTROLDETAILS_UNSIGNED)Item)->dwValue, 0xFFFF);
        Result = DcaMixerIo(IOCTL_DCA_SET_MIXER, &Mixer);
        if (MMSUCCESS(Result))
            DcaMixerPostNotices(Details->dwControlID);
        return Result;
    }
    if (Channels == 2)
    {
        ((LPMIXERCONTROLDETAILS_UNSIGNED)Item)->dwValue = *Left;
        ((LPMIXERCONTROLDETAILS_UNSIGNED)(Item + Details->cbDetails))->dwValue = *Right;
    }
    else
    {
        ((LPMIXERCONTROLDETAILS_UNSIGNED)Item)->dwValue = max(*Left, *Right);
    }
    return MMSYSERR_NOERROR;
}

static
MMRESULT
DcaMixerQuery(
    _In_ PSOUND_DEVICE_INSTANCE SoundDeviceInstance,
    _In_ DWORD DeviceId,
    _In_ UINT Message,
    _In_ LPVOID Parameter,
    _In_ DWORD Flags)
{
    if (DeviceId != 0)
        return MMSYSERR_BADDEVICEID;

    DcaMixerAskForNotices(SoundDeviceInstance);

    switch (Message)
    {
        case MXDM_GETLINEINFO:
            return DcaMixerGetLineInfo(Parameter, Flags);
        case MXDM_GETLINECONTROLS:
            return DcaMixerGetLineControls(Parameter, Flags);
        case MXDM_GETCONTROLDETAILS:
            return DcaMixerControlDetails(Parameter, Flags, FALSE);
        case MXDM_SETCONTROLDETAILS:
            return DcaMixerControlDetails(Parameter, Flags, TRUE);
        default:
            return MMSYSERR_NOTSUPPORTED;
    }
}

static
BOOLEAN
DcaListMixer(VOID)
{
    static WCHAR Path[] = DCA_DEVICE_PATH;
    PSOUND_DEVICE SoundDevice = NULL;
    MMFUNCTION_TABLE FuncTable;

    if (!MMSUCCESS(ListSoundDevice(MIXER_DEVICE_TYPE, Path, &SoundDevice)))
        return FALSE;

    ZeroMemory(&FuncTable, sizeof(FuncTable));
    FuncTable.GetCapabilities = DcaMixerGetCapabilities;
    FuncTable.Open = DcaMixerOpen;
    FuncTable.Close = DcaMixerClose;
    FuncTable.SetWaveFormat = DcaMixerSetFormat;
    FuncTable.QueryMixerInfo = DcaMixerQuery;
    SetSoundDeviceFunctionTable(SoundDevice, &FuncTable);
    return TRUE;
}

/* ---- Wave output ------------------------------------------------------ */

static
BOOLEAN
DcaListDevice(VOID)
{
    static WCHAR Path[] = DCA_DEVICE_PATH;
    PSOUND_DEVICE SoundDevice = NULL;
    MMFUNCTION_TABLE FuncTable;
    HANDLE Handle;

    /* No device (dcaica.sys not loaded): no wave output */
    if (!MMSUCCESS(OpenKernelSoundDeviceByName(Path, TRUE, &Handle)))
        return FALSE;
    CloseKernelSoundDevice(Handle);

    if (!MMSUCCESS(ListSoundDevice(WAVE_OUT_DEVICE_TYPE, Path, &SoundDevice)))
        return FALSE;

    ZeroMemory(&FuncTable, sizeof(FuncTable));
    FuncTable.GetCapabilities = DcaGetCapabilities;
    FuncTable.QueryWaveFormatSupport = DcaQueryFormat;
    FuncTable.SetWaveFormat = DcaSetFormat;
    FuncTable.Open = DcaOpen;
    FuncTable.Close = DcaClose;
    FuncTable.CommitWaveBuffer = WriteFileEx_Committer;
    FuncTable.GetPos = DcaGetPosition;
    FuncTable.ResetStream = DcaResetStream;
    FuncTable.GetVolume = DcaGetVolume;
    FuncTable.SetVolume = DcaSetVolume;
    FuncTable.SetState = DcaSetState;
    SetSoundDeviceFunctionTable(SoundDevice, &FuncTable);

    /* No mixer: the wave output still works */
    DcaListMixer();
    return TRUE;
}

LONG
APIENTRY
DriverProc(
    DWORD DriverId,
    HANDLE DriverHandle,
    UINT Message,
    LONG Parameter1,
    LONG Parameter2)
{
    switch (Message)
    {
        case DRV_LOAD:
            if (!MMSUCCESS(InitEntrypointMutexes()))
                return 0;
            if (!DcaListDevice())
            {
                UnlistAllSoundDevices();
                CleanupEntrypointMutexes();
                return 0;
            }
            return 1;

        case DRV_FREE:
            UnlistAllSoundDevices();
            CleanupEntrypointMutexes();
            return 1;

        case DRV_ENABLE:
        case DRV_DISABLE:
        case DRV_OPEN:
        case DRV_CLOSE:
            return 1;

        case DRV_QUERYCONFIGURE:
            return 0;

        case DRV_CONFIGURE:
            return DRVCNF_OK;

        default:
            return DefDriverProc(DriverId, DriverHandle, Message, Parameter1, Parameter2);
    }
}

BOOL
WINAPI
DllMain(
    HINSTANCE hinstDLL,
    DWORD fdwReason,
    LPVOID lpvReserved)
{
    UNREFERENCED_PARAMETER(hinstDLL);
    UNREFERENCED_PARAMETER(fdwReason);
    UNREFERENCED_PARAMETER(lpvReserved);
    return TRUE;
}
