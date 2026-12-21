/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The AICA sound driver's own requests (dcaica.sys, dcaica.drv)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Beyond the NT4 wave requests (ntddsnd.h), \Device\WaveOut0 takes two of
 * its own for the mixer: master and wave volume (0 to 0xFFFF per side)
 * and their mute switches. A handle opened only for reading may send them;
 * the driver keeps the values in its service key.
 *
 * And two for the change notices of the mixer, which go to windows of any
 * process: a handle of an open mixer gives the window and the mixer handle
 * that the program opened it with (IOCTL_DCA_MIXER_NOTIFY, until the handle
 * is closed, or a window of 0), and the program that changes a control gets
 * them all (IOCTL_DCA_GET_NOTIFY) to post MM_MIXM_CONTROL_CHANGE to.
 */

#pragma once

#define IOCTL_DCA_GET_MIXER     CTL_CODE(FILE_DEVICE_SOUND, 0x0030, METHOD_BUFFERED, FILE_READ_ACCESS)
#define IOCTL_DCA_SET_MIXER     CTL_CODE(FILE_DEVICE_SOUND, 0x0031, METHOD_BUFFERED, FILE_READ_ACCESS)
#define IOCTL_DCA_MIXER_NOTIFY  CTL_CODE(FILE_DEVICE_SOUND, 0x0032, METHOD_BUFFERED, FILE_READ_ACCESS)
#define IOCTL_DCA_GET_NOTIFY    CTL_CODE(FILE_DEVICE_SOUND, 0x0033, METHOD_BUFFERED, FILE_READ_ACCESS)

/* Open mixers that want change notices, at most */
#define DCA_MIXER_NOTIFY_MAX    8

typedef struct _DCA_MIXER
{
    ULONG MasterLeft;
    ULONG MasterRight;
    ULONG MasterMute;
    ULONG WaveLeft;
    ULONG WaveRight;
    ULONG WaveMute;
} DCA_MIXER, *PDCA_MIXER;

typedef struct _DCA_MIXER_NOTIFY
{
    ULONG Window;               /* HWND */
    ULONG Mixer;                /* HMIXER, the wParam of the notice */
} DCA_MIXER_NOTIFY, *PDCA_MIXER_NOTIFY;
