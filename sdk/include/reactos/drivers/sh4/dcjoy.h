/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The controllers of the Maple bus as joysticks (dcmaple.sys,
 *              winejoystick.drv)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * dcmaple.sys creates \Device\DcJoystick (\\.\DcJoystick), whose one request
 * gives the condition of the controller of each Maple port, as it came in
 * the last poll (50 per second). winejoystick.drv, the joystick driver that
 * winmm opens, turns it into joyGetPos(Ex) answers.
 *
 * While a program reads it (a request in the last DCJOY_GAME_MS), the
 * controllers are the program's: the driver stops turning them into
 * pointer movement and keys, so that a game does not also get the arrow
 * keys and clicks of the desktop mapping. A request whose input is a ULONG
 * with DCJOY_PEEK (the joystick's capabilities, the list of the control
 * panel) leaves the controllers to the desktop.
 */

#pragma once

#define DCJOY_DEVICE_NAME       L"\\Device\\DcJoystick"
#define DCJOY_LINK_NAME         L"\\DosDevices\\DcJoystick"
#define DCJOY_USER_PATH         L"\\\\.\\DcJoystick"

#define IOCTL_DCJOY_GET_STATE   CTL_CODE(FILE_DEVICE_UNKNOWN, 0x0040, METHOD_BUFFERED, FILE_READ_ACCESS)

#define DCJOY_PORTS             4
#define DCJOY_GAME_MS           300

/* Input flags of the request */
#define DCJOY_PEEK              0x00000001

/* Buttons of the controller (1 = held) */
#define DCJOY_C                 0x0001
#define DCJOY_B                 0x0002
#define DCJOY_A                 0x0004
#define DCJOY_START             0x0008
#define DCJOY_UP                0x0010
#define DCJOY_DOWN              0x0020
#define DCJOY_LEFT              0x0040
#define DCJOY_RIGHT             0x0080
#define DCJOY_Z                 0x0100
#define DCJOY_Y                 0x0200
#define DCJOY_X                 0x0400
#define DCJOY_D                 0x0800

typedef struct _DCJOY_PAD
{
    ULONG Present;              /* A controller answers on this port */
    ULONG Buttons;              /* DCJOY_* */
    UCHAR RightTrigger;         /* 0 released, 255 fully pressed */
    UCHAR LeftTrigger;
    UCHAR StickX;               /* 0 left, 128 center, 255 right */
    UCHAR StickY;               /* 0 up, 128 center, 255 down */
    UCHAR Stick2X;              /* The second stick of some pads */
    UCHAR Stick2Y;
    UCHAR Reserved[2];
} DCJOY_PAD, *PDCJOY_PAD;

typedef struct _DCJOY_STATE
{
    DCJOY_PAD Pads[DCJOY_PORTS];
} DCJOY_STATE, *PDCJOY_STATE;
