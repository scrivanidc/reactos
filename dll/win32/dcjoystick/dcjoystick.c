/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The joystick driver of winmm (winejoystick.drv): the
 *              Dreamcast controllers
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * winmm opens "winejoystick.drv" once per joystick number (the lParam of
 * DRV_OPEN) and sends it JDD_GETNUMDEVS, JDD_GETDEVCAPS, JDD_GETPOS and
 * JDD_GETPOSEX. The answers come from dcmaple.sys (\\.\DcJoystick,
 * drivers/sh4/dcjoy.h): joystick 1 is the first port (A to D) with a
 * controller, joystick 2 the second one, and so on.
 *
 * Every DRV_OPEN succeeds: winmm stops loading the driver for good after
 * the first one that fails, and it opens all 32 numbers in joyGetNumDevs.
 * A number with no controller answers JOYERR_UNPLUGGED to the positions
 * and JOYERR_PARMS to the capabilities (not configured), which only peek
 * at the controllers (DCJOY_PEEK: they stay the desktop's).
 *
 * The controller as a joystick:
 * - X and Y: the analog stick; the D-pad, when held, puts them at the end
 *   of their range (for games that only read the axes);
 * - Z: the left trigger, R: the right trigger (0 released);
 * - the point of view: the D-pad, in eight directions;
 * - buttons 1 A, 2 B, 3 X, 4 Y, 5 left trigger, 6 right trigger (held past
 *   half), 7 Start, and 8 C, 9 Z, 10 D of the arcade sticks.
 */

#include <stdarg.h>
#include <windef.h>
#include <winbase.h>
#include <winuser.h>
#include <winioctl.h>
#include <mmsystem.h>
#include <mmddk.h>
#include <drivers/sh4/dcjoy.h>

#define DCJ_JOYSTICKS           32      /* MAXJOYSTICK of winmm */
#define DCJ_BUTTONS             7       /* Of the standard controller */
#define DCJ_BUTTONS_MAX         10
#define DCJ_TRIGGER_PRESSED     128
#define DCJ_AXIS(Value)         ((DWORD)(Value) * 257)  /* 0..255 to 0..65535 */

static HANDLE DcjDevice = INVALID_HANDLE_VALUE;
static CRITICAL_SECTION DcjLock;

/* The state of the controllers, through the Maple driver; Peek: without
   taking the controllers from the desktop */
static
BOOL
DcjGetState(
    _Out_ PDCJOY_STATE State,
    _In_ BOOL Peek)
{
    ULONG Flags = Peek ? DCJOY_PEEK : 0;
    DWORD Returned;
    BOOL Ok;

    EnterCriticalSection(&DcjLock);
    if (DcjDevice == INVALID_HANDLE_VALUE)
    {
        DcjDevice = CreateFileW(DCJOY_USER_PATH, GENERIC_READ,
                                FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                OPEN_EXISTING, 0, NULL);
    }
    Ok = (DcjDevice != INVALID_HANDLE_VALUE) &&
         DeviceIoControl(DcjDevice, IOCTL_DCJOY_GET_STATE, &Flags, sizeof(Flags),
                         State, sizeof(*State), &Returned, NULL) &&
         (Returned >= sizeof(*State));
    LeaveCriticalSection(&DcjLock);
    return Ok;
}

/* The controller of a joystick number: the Number-th port with one */
static
PDCJOY_PAD
DcjFindPad(
    _In_ PDCJOY_STATE State,
    _In_ DWORD Number,
    _Out_opt_ PULONG Port)
{
    ULONG i;

    for (i = 0; i < DCJOY_PORTS; i++)
    {
        if (!State->Pads[i].Present)
            continue;
        if (Number-- == 0)
        {
            if (Port)
                *Port = i;
            return &State->Pads[i];
        }
    }
    return NULL;
}

static
DWORD
DcjButtons(
    _In_ PDCJOY_PAD Pad)
{
    static const ULONG Order[DCJ_BUTTONS_MAX] =
    {
        DCJOY_A, DCJOY_B, DCJOY_X, DCJOY_Y, 0, 0, DCJOY_START, DCJOY_C, DCJOY_Z, DCJOY_D
    };
    DWORD Buttons = 0;
    ULONG i;

    for (i = 0; i < DCJ_BUTTONS_MAX; i++)
    {
        if (Order[i] && (Pad->Buttons & Order[i]))
            Buttons |= 1UL << i;
    }
    if (Pad->LeftTrigger >= DCJ_TRIGGER_PRESSED)
        Buttons |= JOY_BUTTON5;
    if (Pad->RightTrigger >= DCJ_TRIGGER_PRESSED)
        Buttons |= JOY_BUTTON6;
    return Buttons;
}

static
VOID
DcjAxes(
    _In_ PDCJOY_PAD Pad,
    _Out_ PDWORD X,
    _Out_ PDWORD Y)
{
    *X = DCJ_AXIS(Pad->StickX);
    *Y = DCJ_AXIS(Pad->StickY);
    if (Pad->Buttons & DCJOY_LEFT)
        *X = 0;
    else if (Pad->Buttons & DCJOY_RIGHT)
        *X = 0xFFFF;
    if (Pad->Buttons & DCJOY_UP)
        *Y = 0;
    else if (Pad->Buttons & DCJOY_DOWN)
        *Y = 0xFFFF;
}

/* The D-pad as a point of view, in hundredths of a degree */
static
DWORD
DcjPov(
    _In_ PDCJOY_PAD Pad)
{
    BOOL Up = (Pad->Buttons & DCJOY_UP) != 0, Down = (Pad->Buttons & DCJOY_DOWN) != 0;
    BOOL Left = (Pad->Buttons & DCJOY_LEFT) != 0, Right = (Pad->Buttons & DCJOY_RIGHT) != 0;

    if (Up && Right)
        return 4500;
    if (Down && Right)
        return 13500;
    if (Down && Left)
        return 22500;
    if (Up && Left)
        return 31500;
    if (Up)
        return JOY_POVFORWARD;
    if (Right)
        return JOY_POVRIGHT;
    if (Down)
        return JOY_POVBACKWARD;
    if (Left)
        return JOY_POVLEFT;
    return JOY_POVCENTERED;
}

static
LRESULT
DcjGetDevCaps(
    _In_ DWORD Number,
    _Out_writes_bytes_(Size) LPJOYCAPSW Caps,
    _In_ DWORD Size)
{
    JOYCAPSW Info;
    DCJOY_STATE State;
    ULONG Port;

    if (!Caps || (Number >= DCJOY_PORTS))
        return JOYERR_PARMS;

    /* No controller for the number: not a configured joystick */
    if (!DcjGetState(&State, TRUE) || !DcjFindPad(&State, Number, &Port))
        return JOYERR_PARMS;

    ZeroMemory(&Info, sizeof(Info));
    Info.wMid = MM_MICROSOFT;
    Info.wPid = 12;             /* MM_PC_JOYSTICK (mmreg.h) */
    wsprintfW(Info.szPname, L"Dreamcast controller (port %c)", L'A' + Port);
    Info.wXmax = Info.wYmax = Info.wZmax = 0xFFFF;
    Info.wNumButtons = DCJ_BUTTONS;
    Info.wPeriodMin = 10;
    Info.wPeriodMax = 1000;
    Info.wRmax = 0xFFFF;
    Info.wCaps = JOYCAPS_HASZ | JOYCAPS_HASR | JOYCAPS_HASPOV | JOYCAPS_POVCTS;
    Info.wMaxAxes = 4;
    Info.wNumAxes = 4;
    Info.wMaxButtons = DCJ_BUTTONS_MAX;
    lstrcpyW(Info.szRegKey, L"DINPUT.DLL");

    CopyMemory(Caps, &Info, min(Size, sizeof(Info)));
    return JOYERR_NOERROR;
}

static
LRESULT
DcjGetPos(
    _In_ DWORD Number,
    _Out_ LPJOYINFO Info)
{
    DCJOY_STATE State;
    PDCJOY_PAD Pad;
    DWORD X, Y;

    if (!Info)
        return JOYERR_PARMS;
    if (!DcjGetState(&State, FALSE) || !(Pad = DcjFindPad(&State, Number, NULL)))
        return JOYERR_UNPLUGGED;

    DcjAxes(Pad, &X, &Y);
    Info->wXpos = X;
    Info->wYpos = Y;
    Info->wZpos = DCJ_AXIS(Pad->LeftTrigger);
    Info->wButtons = DcjButtons(Pad) & (JOY_BUTTON1 | JOY_BUTTON2 | JOY_BUTTON3 | JOY_BUTTON4);
    return JOYERR_NOERROR;
}

static
LRESULT
DcjGetPosEx(
    _In_ DWORD Number,
    _Inout_ LPJOYINFOEX Info)
{
    DCJOY_STATE State;
    PDCJOY_PAD Pad;
    DWORD Buttons, Count;

    if (!Info)
        return JOYERR_PARMS;
    if (!DcjGetState(&State, FALSE) || !(Pad = DcjFindPad(&State, Number, NULL)))
        return JOYERR_UNPLUGGED;

    DcjAxes(Pad, &Info->dwXpos, &Info->dwYpos);
    Info->dwZpos = DCJ_AXIS(Pad->LeftTrigger);
    Info->dwRpos = DCJ_AXIS(Pad->RightTrigger);
    Info->dwUpos = 0;
    Info->dwVpos = 0;
    Buttons = DcjButtons(Pad);
    Info->dwButtons = Buttons;
    for (Count = 0; Buttons; Buttons &= Buttons - 1)
        Count++;
    Info->dwButtonNumber = Count;
    Info->dwPOV = DcjPov(Pad);
    return JOYERR_NOERROR;
}

LRESULT
CALLBACK
DriverProc(
    DWORD_PTR DriverId,
    HDRVR Driver,
    UINT Message,
    LPARAM Param1,
    LPARAM Param2)
{
    /* The joystick number + 1, as DRV_OPEN gave it */
    DWORD Number = (DWORD)DriverId - 1;

    switch (Message)
    {
        case DRV_LOAD:
        case DRV_FREE:
        case DRV_ENABLE:
        case DRV_DISABLE:
        case DRV_CLOSE:
        case DRV_INSTALL:
        case DRV_REMOVE:
            return 1;

        case DRV_OPEN:
            return ((DWORD)Param2 < DCJ_JOYSTICKS) ? (LRESULT)Param2 + 1 : 0;

        case DRV_QUERYCONFIGURE:
            return 0;

        case DRV_CONFIGURE:
            return DRVCNF_OK;

        case JDD_GETNUMDEVS:
            return (Number < DCJOY_PORTS) ? 1 : 0;

        case JDD_GETDEVCAPS:
            return DcjGetDevCaps(Number, (LPJOYCAPSW)Param1, (DWORD)Param2);

        case JDD_GETPOS:
            return DcjGetPos(Number, (LPJOYINFO)Param1);

        case JDD_GETPOSEX:
            return DcjGetPosEx(Number, (LPJOYINFOEX)Param1);
    }

    return DefDriverProc(DriverId, Driver, Message, Param1, Param2);
}

BOOL
WINAPI
DllMain(
    HINSTANCE Instance,
    DWORD Reason,
    LPVOID Reserved)
{
    UNREFERENCED_PARAMETER(Reserved);

    switch (Reason)
    {
        case DLL_PROCESS_ATTACH:
            DisableThreadLibraryCalls(Instance);
            InitializeCriticalSection(&DcjLock);
            break;

        case DLL_PROCESS_DETACH:
            if (DcjDevice != INVALID_HANDLE_VALUE)
                CloseHandle(DcjDevice);
            DeleteCriticalSection(&DcjLock);
            break;
    }
    return TRUE;
}
