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

#define DCA_DEVICE_PATH     L"\\\\.\\WaveOut0"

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
    SetSoundDeviceFunctionTable(SoundDevice, &FuncTable);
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
