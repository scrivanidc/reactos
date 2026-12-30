/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Maple bus input: keyboard, mouse and controller
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Stands for the keyboard and mouse port and class drivers: creates
 * \Device\KeyboardClass0 and \Device\PointerClass0, which win32k's raw input
 * thread opens at startup, and completes their reads with
 * KEYBOARD_INPUT_DATA and MOUSE_INPUT_DATA records.
 *
 * A periodic timer DPC drives the Maple bus by DMA (software trigger, one
 * transfer at a time): each tick it reads the replies of the previous
 * transfer and sends one frame per port, GETCOND to the device found there
 * or, on an empty port, a DEVINFO now and then (hot plugging). The command
 * table and the reply buffers live in one page used only through its
 * uncached P2 alias, so the caches never see the DMA.
 *
 * Devices (on any of the four ports):
 * - keyboard: USB HID usage codes, turned into PC scan codes (set 1, the
 *   ones the keyboard layout DLLs expect); this driver repeats held keys,
 *   as the PC keyboard itself does;
 * - mouse: relative movement, three buttons, wheel;
 * - controller: the analog stick moves the pointer, A and B are the left
 *   and right buttons, the triggers turn the wheel, the D-pad sends the
 *   arrow keys, Start Enter, X Escape and Y Tab. The controllers are also
 *   joysticks (\\.\DcJoystick, drivers/sh4/dcjoy.h, for winejoystick.drv):
 *   while a program reads them, they are only the program's.
 *
 * Ctrl+Alt+F12 on the keyboard prints the threads of the user processes to
 * the debug port, with what each one waits for and its stack (ps/debug.c),
 * to find where a hung program stands. The keys still reach win32k.
 */

#include <ntddk.h>
#include <ntddkbd.h>
#include <ntddmou.h>
#include <drivers/sh4/dcpnp.h>
#include <drivers/sh4/dcjoy.h>

#define NDEBUG
#include <debug.h>

/* Maple bus registers (Holly, uncached P2) */
#define MAPLE_REGISTER(Offset)  ((PULONG)(0xA05F6C00UL + (Offset)))
#define MAPLE_DMA_ADDRESS       MAPLE_REGISTER(0x04)
#define MAPLE_DMA_TRIGGER       MAPLE_REGISTER(0x10)
#define MAPLE_ENABLE            MAPLE_REGISTER(0x14)
#define MAPLE_STATE             MAPLE_REGISTER(0x18)
#define MAPLE_SPEED             MAPLE_REGISTER(0x80)
#define MAPLE_DMA_PROTECTION    MAPLE_REGISTER(0x8C)

#define MAPLE_STATE_BUSY        0x00000001
#define MAPLE_SPEED_2MBPS_TIMEOUT   ((50000UL << 16) | 0x0000)
/* Key 0x6155, then the allowed DMA range in 1 MB units from 0x08000000:
   0x40 (0x0C000000) to 0x4F (0x0CFFFFFF), the 16 MB of system RAM */
#define MAPLE_DMA_PROTECTION_RAM    0x6155404FUL

/* Holly interrupt status and masks: the Maple events must not raise an
   interrupt (the HAL has no handler for them) */
#define HOLLY_ISTNRM            ((PULONG)0xA05F6900UL)
#define HOLLY_IML6NRM           ((PULONG)0xA05F6910UL)
#define HOLLY_IML4NRM           ((PULONG)0xA05F6920UL)
#define HOLLY_IML2NRM           ((PULONG)0xA05F6930UL)
#define HOLLY_MAPLE_EVENTS      ((1UL << 12) | (1UL << 13))   /* DMA end, error */

/* Maple frames */
#define MAPLE_COMMAND_DEVINFO   1
#define MAPLE_COMMAND_GETCOND   9
#define MAPLE_RESPONSE_DEVINFO  5
#define MAPLE_RESPONSE_DATATRF  8

#define MAPLE_FUNCTION_MOUSE        0x00020000UL
#define MAPLE_FUNCTION_CONTROLLER   0x01000000UL
#define MAPLE_FUNCTION_KEYBOARD     0x40000000UL

#define DCM_PORTS               4
#define DCM_TICK_MS             20      /* 50 polls per second */
#define DCM_PROBE_TICKS         25      /* DEVINFO on an empty port */

/* The DMA page: command table first, then one reply buffer per port */
#define DCM_TABLE_OFFSET        0x000
#define DCM_REPLY_OFFSET(Port)  (0x200 + (Port) * 0x200)
#define DCM_REPLY_SIZE          0x200

/* Input queues */
#define DCM_QUEUE_LENGTH        64
#define DCM_RECORD_SIZE_MAX     sizeof(MOUSE_INPUT_DATA)

/* Keyboard scan codes: bit 8 = E0 prefix */
#define DCM_E0                  0x100

/* Controller */
#define CONT_C                  0x0001
#define CONT_B                  0x0002
#define CONT_A                  0x0004
#define CONT_START              0x0008
#define CONT_UP                 0x0010
#define CONT_DOWN               0x0020
#define CONT_LEFT               0x0040
#define CONT_RIGHT              0x0080
#define CONT_Y                  0x0200
#define CONT_X                  0x0400
#define CONT_STICK_DEAD_ZONE    16
#define CONT_TRIGGER_PRESSED    128
#define CONT_WHEEL_TICKS        8       /* One wheel step every 8 ticks */
/* A game read the joystick in the last ticks: no pointer and no keys */
#define DCM_GAME_TICKS          (DCJOY_GAME_MS / DCM_TICK_MS)

/* Mouse */
#define MOUSE_AXIS_CENTER       0x200
#define DC_MOUSE_MIDDLE         0x0001
#define DC_MOUSE_RIGHT          0x0002
#define DC_MOUSE_LEFT           0x0004
#define DCM_WHEEL_DELTA         120     /* WHEEL_DELTA (winuser.h) */

DRIVER_INITIALIZE DriverEntry;

typedef struct _DCM_DEVICE
{
    KSPIN_LOCK Lock;
    PIRP PendingRead;
    ULONG RecordSize;
    ULONG Head;                 /* Oldest record */
    ULONG Count;
    UCHAR Records[DCM_QUEUE_LENGTH * DCM_RECORD_SIZE_MAX];
} DCM_DEVICE, *PDCM_DEVICE;

typedef struct _DCM_PORT
{
    ULONG Function;             /* Polled function, 0 = no device */
    ULONG ProbeTicks;           /* Ticks until the next DEVINFO */
    UCHAR Command;              /* Sent in the current transfer, 0 = none */
    UCHAR Modifiers;            /* Keyboard: previous report */
    UCHAR Keys[6];
    USHORT Buttons;             /* Mouse, controller: previous buttons */
    ULONG WheelTicks;           /* Controller: trigger wheel pacing */
    UCHAR Condition[8];         /* Controller: the last condition */
} DCM_PORT, *PDCM_PORT;

static PDEVICE_OBJECT DcmKeyboard;
static PDEVICE_OBJECT DcmMouse;
static PDEVICE_OBJECT DcmJoystick;
static ULONG DcmGameTicks;      /* Ticks the joystick stays a game's */
static DCM_PORT DcmPorts[DCM_PORTS];
static KTIMER DcmTimer;
static KDPC DcmDpc;
static volatile ULONG *DcmDma;  /* P2 alias of the DMA page */
static WORK_QUEUE_ITEM DcmDumpItem;
static LONG DcmDumpQueued;

/* The kernel debugger's internal command that dumps the threads */
#define DCM_KD_ROS_COMMAND      ' soR'
#define DCM_KD_DUMP_USER_THREADS 0x22
#define DCM_HID_F12             0x45
#define DCM_MODIFIERS_CTRL      0x11
#define DCM_MODIFIERS_ALT       0x44

NTSTATUS NTAPI KdSystemDebugControl(ULONG Command, PVOID InputBuffer, ULONG InputBufferLength,
    PVOID OutputBuffer, ULONG OutputBufferLength, PULONG ReturnLength,
    KPROCESSOR_MODE PreviousMode);
static ULONG DcmDmaPhysical;
static BOOLEAN DcmTransferActive;

/* Keyboard state set by win32k */
static KEYBOARD_INDICATOR_PARAMETERS DcmIndicators;
static KEYBOARD_TYPEMATIC_PARAMETERS DcmTypematic = { 0, 20, 500 };

/* Repeat of the last key pressed */
static USHORT DcmRepeatScanCode;    /* 0 = none */
static ULONG DcmRepeatTicks;

/* USB HID keyboard usages (page 7) to PC scan codes (set 1) */
static const USHORT DcmHidToScanCode[0x8C] =
{
    [0x04] = 0x1E, [0x05] = 0x30, [0x06] = 0x2E, [0x07] = 0x20,     /* A-D */
    [0x08] = 0x12, [0x09] = 0x21, [0x0A] = 0x22, [0x0B] = 0x23,     /* E-H */
    [0x0C] = 0x17, [0x0D] = 0x24, [0x0E] = 0x25, [0x0F] = 0x26,     /* I-L */
    [0x10] = 0x32, [0x11] = 0x31, [0x12] = 0x18, [0x13] = 0x19,     /* M-P */
    [0x14] = 0x10, [0x15] = 0x13, [0x16] = 0x1F, [0x17] = 0x14,     /* Q-T */
    [0x18] = 0x16, [0x19] = 0x2F, [0x1A] = 0x11, [0x1B] = 0x2D,     /* U-X */
    [0x1C] = 0x15, [0x1D] = 0x2C,                                   /* Y Z */
    [0x1E] = 0x02, [0x1F] = 0x03, [0x20] = 0x04, [0x21] = 0x05,     /* 1-4 */
    [0x22] = 0x06, [0x23] = 0x07, [0x24] = 0x08, [0x25] = 0x09,     /* 5-8 */
    [0x26] = 0x0A, [0x27] = 0x0B,                                   /* 9 0 */
    [0x28] = 0x1C,                  /* Enter */
    [0x29] = 0x01,                  /* Escape */
    [0x2A] = 0x0E,                  /* Backspace */
    [0x2B] = 0x0F,                  /* Tab */
    [0x2C] = 0x39,                  /* Space */
    [0x2D] = 0x0C, [0x2E] = 0x0D,   /* - = */
    [0x2F] = 0x1A, [0x30] = 0x1B,   /* [ ] */
    [0x31] = 0x2B, [0x32] = 0x2B,   /* \ and non-US # */
    [0x33] = 0x27, [0x34] = 0x28,   /* ; ' */
    [0x35] = 0x29,                  /* ` */
    [0x36] = 0x33, [0x37] = 0x34, [0x38] = 0x35,    /* , . / */
    [0x39] = 0x3A,                  /* Caps Lock */
    [0x3A] = 0x3B, [0x3B] = 0x3C, [0x3C] = 0x3D, [0x3D] = 0x3E,     /* F1-F4 */
    [0x3E] = 0x3F, [0x3F] = 0x40, [0x40] = 0x41, [0x41] = 0x42,     /* F5-F8 */
    [0x42] = 0x43, [0x43] = 0x44, [0x44] = 0x57, [0x45] = 0x58,     /* F9-F12 */
    [0x46] = DCM_E0 | 0x37,         /* Print Screen */
    [0x47] = 0x46,                  /* Scroll Lock */
    [0x49] = DCM_E0 | 0x52,         /* Insert */
    [0x4A] = DCM_E0 | 0x47,         /* Home */
    [0x4B] = DCM_E0 | 0x49,         /* Page Up */
    [0x4C] = DCM_E0 | 0x53,         /* Delete */
    [0x4D] = DCM_E0 | 0x4F,         /* End */
    [0x4E] = DCM_E0 | 0x51,         /* Page Down */
    [0x4F] = DCM_E0 | 0x4D,         /* Right */
    [0x50] = DCM_E0 | 0x4B,         /* Left */
    [0x51] = DCM_E0 | 0x50,         /* Down */
    [0x52] = DCM_E0 | 0x48,         /* Up */
    [0x53] = 0x45,                  /* Num Lock */
    [0x54] = DCM_E0 | 0x35,         /* Keypad / */
    [0x55] = 0x37, [0x56] = 0x4A, [0x57] = 0x4E,    /* Keypad * - + */
    [0x58] = DCM_E0 | 0x1C,         /* Keypad Enter */
    [0x59] = 0x4F, [0x5A] = 0x50, [0x5B] = 0x51,    /* Keypad 1-3 */
    [0x5C] = 0x4B, [0x5D] = 0x4C, [0x5E] = 0x4D,    /* Keypad 4-6 */
    [0x5F] = 0x47, [0x60] = 0x48, [0x61] = 0x49,    /* Keypad 7-9 */
    [0x62] = 0x52, [0x63] = 0x53,   /* Keypad 0 . */
    [0x64] = 0x56,                  /* Non-US \ */
    [0x65] = DCM_E0 | 0x5D,         /* Application */
    [0x87] = 0x73,                  /* Japanese: Ro */
    [0x88] = 0x70,                  /* Katakana/Hiragana */
    [0x89] = 0x7D,                  /* Yen */
    [0x8A] = 0x79,                  /* Henkan */
    [0x8B] = 0x7B,                  /* Muhenkan */
};

/* Modifier bits of the keyboard report: Ctrl, Shift, Alt, Windows (S1),
   left then right */
static const USHORT DcmModifierScanCode[8] =
{
    0x1D, 0x2A, 0x38, DCM_E0 | 0x5B,
    DCM_E0 | 0x1D, 0x36, DCM_E0 | 0x38, DCM_E0 | 0x5C
};

/* INPUT QUEUES **************************************************************/

/* Complete the pending read with the queued records. Lock held; returns the
   IRP to complete once the lock is released, or NULL. */
static
PIRP
DcmTakeRead(
    _In_ PDCM_DEVICE Device)
{
    PIRP Irp = Device->PendingRead;
    PIO_STACK_LOCATION Stack;
    PUCHAR Buffer;
    ULONG Records, i;

    if (!Irp || !Device->Count)
        return NULL;

    Device->PendingRead = NULL;

    /* The cancel routine owns an IRP being cancelled */
    if (!IoSetCancelRoutine(Irp, NULL))
        return NULL;

    Stack = IoGetCurrentIrpStackLocation(Irp);
    Records = Stack->Parameters.Read.Length / Device->RecordSize;
    Records = min(Records, Device->Count);
    Buffer = Irp->AssociatedIrp.SystemBuffer;
    for (i = 0; i < Records; i++)
    {
        RtlCopyMemory(Buffer + i * Device->RecordSize,
                      Device->Records + Device->Head * Device->RecordSize,
                      Device->RecordSize);
        Device->Head = (Device->Head + 1) % DCM_QUEUE_LENGTH;
        Device->Count--;
    }

    Irp->IoStatus.Status = STATUS_SUCCESS;
    Irp->IoStatus.Information = Records * Device->RecordSize;
    return Irp;
}

/* Queue an input record (DPC) and hand it to a waiting read */
static
VOID
DcmQueueRecord(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_reads_bytes_(Size) const VOID *Record,
    _In_ ULONG Size)
{
    PDCM_DEVICE Device = DeviceObject->DeviceExtension;
    ULONG Tail;
    PIRP Irp;

    ASSERT(Size == Device->RecordSize);

    KeAcquireSpinLockAtDpcLevel(&Device->Lock);

    /* A full queue drops its oldest record */
    if (Device->Count == DCM_QUEUE_LENGTH)
    {
        Device->Head = (Device->Head + 1) % DCM_QUEUE_LENGTH;
        Device->Count--;
    }
    Tail = (Device->Head + Device->Count) % DCM_QUEUE_LENGTH;
    RtlCopyMemory(Device->Records + Tail * Device->RecordSize, Record, Size);
    Device->Count++;

    Irp = DcmTakeRead(Device);
    KeReleaseSpinLockFromDpcLevel(&Device->Lock);

    if (Irp)
        IoCompleteRequest(Irp, IO_KEYBOARD_INCREMENT);
}

static
VOID
DcmKey(
    _In_ USHORT ScanCode,
    _In_ BOOLEAN Pressed)
{
    KEYBOARD_INPUT_DATA Data;

    RtlZeroMemory(&Data, sizeof(Data));
    Data.MakeCode = ScanCode & 0xFF;
    Data.Flags = (Pressed ? KEY_MAKE : KEY_BREAK) | ((ScanCode & DCM_E0) ? KEY_E0 : 0);
    DcmQueueRecord(DcmKeyboard, &Data, sizeof(Data));
}

/* A key that repeats while held (not the modifiers) */
static
VOID
DcmRepeatingKey(
    _In_ USHORT ScanCode,
    _In_ BOOLEAN Pressed)
{
    DcmKey(ScanCode, Pressed);
    if (Pressed)
    {
        DcmRepeatScanCode = ScanCode;
        DcmRepeatTicks = max(1, DcmTypematic.Delay / DCM_TICK_MS);
    }
    else if (DcmRepeatScanCode == ScanCode)
    {
        DcmRepeatScanCode = 0;
    }
}

static
VOID
DcmPointer(
    _In_ LONG DeltaX,
    _In_ LONG DeltaY,
    _In_ USHORT ButtonFlags,
    _In_ SHORT Wheel)
{
    MOUSE_INPUT_DATA Data;

    RtlZeroMemory(&Data, sizeof(Data));
    Data.Flags = MOUSE_MOVE_RELATIVE;
    Data.ButtonFlags = ButtonFlags;
    if (Wheel)
    {
        Data.ButtonFlags |= MOUSE_WHEEL;
        Data.ButtonData = (USHORT)Wheel;
    }
    Data.LastX = DeltaX;
    Data.LastY = DeltaY;
    DcmQueueRecord(DcmMouse, &Data, sizeof(Data));
}

/* Button transitions: left, right, middle in the down/up flags */
static
USHORT
DcmButtonFlags(
    _In_ USHORT Old,
    _In_ USHORT New,
    _In_ USHORT Left,
    _In_ USHORT Right,
    _In_ USHORT Middle)
{
    USHORT Flags = 0, Changed = Old ^ New;

    if (Changed & Left)
        Flags |= (New & Left) ? MOUSE_LEFT_BUTTON_DOWN : MOUSE_LEFT_BUTTON_UP;
    if (Changed & Right)
        Flags |= (New & Right) ? MOUSE_RIGHT_BUTTON_DOWN : MOUSE_RIGHT_BUTTON_UP;
    if (Middle && (Changed & Middle))
        Flags |= (New & Middle) ? MOUSE_MIDDLE_BUTTON_DOWN : MOUSE_MIDDLE_BUTTON_UP;
    return Flags;
}

/* DEVICES *******************************************************************/

/* Ctrl+Alt+F12: dump the threads, at passive level (system worker thread) */
static
VOID
NTAPI
DcmDumpThreads(
    _In_ PVOID Context)
{
    DbgPrint("dcmaple: Ctrl+Alt+F12, threads of the user processes:\n");
    KdSystemDebugControl(DCM_KD_ROS_COMMAND, (PVOID)DCM_KD_DUMP_USER_THREADS, 0,
                         NULL, 0, NULL, KernelMode);
    DbgPrint("dcmaple: end of the thread dump\n");
    InterlockedExchange(&DcmDumpQueued, 0);
}

static
VOID
DcmKeyboardReport(
    _Inout_ PDCM_PORT Port,
    _In_reads_(8) const UCHAR *Condition)
{
    UCHAR Modifiers = Condition[0];
    const UCHAR *Keys = Condition + 2;
    UCHAR Changed;
    ULONG i, j;

    /* Too many keys at once (the keys read ERRORROLLOVER): keep the state */
    for (i = 0; i < 6; i++)
    {
        if ((Keys[i] >= 0x01) && (Keys[i] <= 0x03))
            return;
    }

    Changed = Modifiers ^ Port->Modifiers;
    for (i = 0; i < 8; i++)
    {
        if (Changed & (1 << i))
            DcmKey(DcmModifierScanCode[i], (Modifiers & (1 << i)) != 0);
    }

    /* Released keys, then pressed keys */
    for (i = 0; i < 6; i++)
    {
        if (!Port->Keys[i] || (Port->Keys[i] >= RTL_NUMBER_OF(DcmHidToScanCode)))
            continue;
        for (j = 0; (j < 6) && (Keys[j] != Port->Keys[i]); j++)
            ;
        if ((j == 6) && DcmHidToScanCode[Port->Keys[i]])
            DcmRepeatingKey(DcmHidToScanCode[Port->Keys[i]], FALSE);
    }
    for (i = 0; i < 6; i++)
    {
        if (!Keys[i] || (Keys[i] >= RTL_NUMBER_OF(DcmHidToScanCode)))
            continue;
        for (j = 0; (j < 6) && (Port->Keys[j] != Keys[i]); j++)
            ;
        if ((j == 6) && DcmHidToScanCode[Keys[i]])
            DcmRepeatingKey(DcmHidToScanCode[Keys[i]], TRUE);
        if ((j == 6) && (Keys[i] == DCM_HID_F12) &&
            (Modifiers & DCM_MODIFIERS_CTRL) && (Modifiers & DCM_MODIFIERS_ALT) &&
            !InterlockedExchange(&DcmDumpQueued, 1))
        {
            ExInitializeWorkItem(&DcmDumpItem, DcmDumpThreads, NULL);
            ExQueueWorkItem(&DcmDumpItem, DelayedWorkQueue);
        }
    }

    Port->Modifiers = Modifiers;
    RtlCopyMemory(Port->Keys, Keys, sizeof(Port->Keys));
}

static
VOID
DcmMouseReport(
    _Inout_ PDCM_PORT Port,
    _In_reads_(10) const UCHAR *Condition)
{
    USHORT Buttons = ~(Condition[0] | (Condition[1] << 8)) &
                     (DC_MOUSE_LEFT | DC_MOUSE_RIGHT | DC_MOUSE_MIDDLE);
    LONG DeltaX = (LONG)(Condition[4] | (Condition[5] << 8)) - MOUSE_AXIS_CENTER;
    LONG DeltaY = (LONG)(Condition[6] | (Condition[7] << 8)) - MOUSE_AXIS_CENTER;
    LONG DeltaZ = (LONG)(Condition[8] | (Condition[9] << 8)) - MOUSE_AXIS_CENTER;
    USHORT Flags;

    Flags = DcmButtonFlags(Port->Buttons, Buttons, DC_MOUSE_LEFT, DC_MOUSE_RIGHT, DC_MOUSE_MIDDLE);
    if (DeltaX || DeltaY || DeltaZ || Flags)
        DcmPointer(DeltaX, DeltaY, Flags, (SHORT)(-DeltaZ * DCM_WHEEL_DELTA));
    Port->Buttons = Buttons;
}

/* Pointer speed of the analog stick: quadratic past the dead zone */
static
LONG
DcmStickSpeed(
    _In_ LONG Axis)
{
    LONG Magnitude = (Axis < 0) ? -Axis : Axis;
    LONG Speed;

    if (Magnitude <= CONT_STICK_DEAD_ZONE)
        return 0;
    Magnitude -= CONT_STICK_DEAD_ZONE;
    Speed = max(1, (Magnitude * Magnitude) >> 10);
    return (Axis < 0) ? -Speed : Speed;
}

/* A controller with nothing held and the sticks centered */
static const UCHAR DcmCenteredCondition[8] = { 0xFF, 0xFF, 0, 0, 128, 128, 128, 128 };

/* The desktop mapping of a controller: pointer, wheel and keys */
static
VOID
DcmControllerDesktop(
    _Inout_ PDCM_PORT Port,
    _In_reads_(8) const UCHAR *Condition)
{
    static const struct
    {
        USHORT Button;
        USHORT ScanCode;
    } Keys[] =
    {
        { CONT_UP, DCM_E0 | 0x48 }, { CONT_DOWN, DCM_E0 | 0x50 },
        { CONT_LEFT, DCM_E0 | 0x4B }, { CONT_RIGHT, DCM_E0 | 0x4D },
        { CONT_START, 0x1C }, { CONT_X, 0x01 }, { CONT_Y, 0x0F },
    };
    USHORT Buttons = ~(Condition[0] | (Condition[1] << 8));
    UCHAR RightTrigger = Condition[2], LeftTrigger = Condition[3];
    LONG DeltaX = DcmStickSpeed((LONG)Condition[4] - 128);
    LONG DeltaY = DcmStickSpeed((LONG)Condition[5] - 128);
    USHORT Changed = Buttons ^ Port->Buttons, Flags;
    SHORT Wheel = 0;
    ULONG i;

    for (i = 0; i < RTL_NUMBER_OF(Keys); i++)
    {
        if (Changed & Keys[i].Button)
            DcmRepeatingKey(Keys[i].ScanCode, (Buttons & Keys[i].Button) != 0);
    }

    /* The triggers turn the wheel, one step every few ticks */
    if ((LeftTrigger >= CONT_TRIGGER_PRESSED) || (RightTrigger >= CONT_TRIGGER_PRESSED))
    {
        if (Port->WheelTicks == 0)
        {
            Wheel = (LeftTrigger >= CONT_TRIGGER_PRESSED) ? DCM_WHEEL_DELTA : -DCM_WHEEL_DELTA;
            Port->WheelTicks = CONT_WHEEL_TICKS;
        }
        else
        {
            Port->WheelTicks--;
        }
    }
    else
    {
        Port->WheelTicks = 0;
    }

    Flags = DcmButtonFlags(Port->Buttons, Buttons, CONT_A, CONT_B, 0);
    if (DeltaX || DeltaY || Flags || Wheel)
        DcmPointer(DeltaX, DeltaY, Flags, Wheel);
    Port->Buttons = Buttons;
}

/* The condition of a controller: kept for the joystick, and the desktop
   mapping unless a game reads the joystick (then it sees the controller
   released, which lets go of what it held) */
static
VOID
DcmControllerReport(
    _Inout_ PDCM_PORT Port,
    _In_reads_(8) const UCHAR *Condition)
{
    RtlCopyMemory(Port->Condition, Condition, sizeof(Port->Condition));
    DcmControllerDesktop(Port, DcmGameTicks ? DcmCenteredCondition : Condition);
}

/* The joystick request: the controllers' last conditions */
static
VOID
DcmJoystickState(
    _Out_ PDCJOY_STATE State,
    _In_ BOOLEAN Game)
{
    PDCM_PORT Port;
    PDCJOY_PAD Pad;
    KIRQL OldIrql;
    ULONG i;

    RtlZeroMemory(State, sizeof(*State));

    /* The timer DPC changes the ports: read them at its level */
    KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
    if (Game)
        DcmGameTicks = DCM_GAME_TICKS;
    for (i = 0; i < DCM_PORTS; i++)
    {
        Port = &DcmPorts[i];
        Pad = &State->Pads[i];
        if (Port->Function != MAPLE_FUNCTION_CONTROLLER)
            continue;
        Pad->Present = 1;
        Pad->Buttons = (USHORT)~(Port->Condition[0] | (Port->Condition[1] << 8));
        Pad->RightTrigger = Port->Condition[2];
        Pad->LeftTrigger = Port->Condition[3];
        Pad->StickX = Port->Condition[4];
        Pad->StickY = Port->Condition[5];
        Pad->Stick2X = Port->Condition[6];
        Pad->Stick2Y = Port->Condition[7];
    }
    KeLowerIrql(OldIrql);
}

/* The device of a port went away: release what it held */
static
VOID
DcmPortGone(
    _Inout_ PDCM_PORT Port,
    _In_ ULONG Index)
{
    static const UCHAR Released[10] = { 0xFF, 0xFF, 0, 0, 0x00, 0x02, 0x00, 0x02, 0x00, 0x02 };
    static const UCHAR NoKeys[8] = { 0 };

    DPRINT1("Maple port %c: device removed\n", 'A' + Index);
    switch (Port->Function)
    {
        case MAPLE_FUNCTION_KEYBOARD:
            DcmKeyboardReport(Port, NoKeys);
            break;
        case MAPLE_FUNCTION_MOUSE:
            DcmMouseReport(Port, Released);
            break;
        case MAPLE_FUNCTION_CONTROLLER:
            DcmControllerReport(Port, DcmCenteredCondition);
            break;
    }
    RtlZeroMemory(Port, sizeof(*Port));
}

/* MAPLE BUS *****************************************************************/

/* The reply of a port to the previous transfer */
static
VOID
DcmPortReply(
    _Inout_ PDCM_PORT Port,
    _In_ ULONG Index)
{
    volatile ULONG *Reply = (volatile ULONG *)((volatile UCHAR *)DcmDma + DCM_REPLY_OFFSET(Index));
    ULONG Header = Reply[0];
    UCHAR Response = (UCHAR)Header;
    ULONG Words = Header >> 24;
    ULONG ConditionWords[3];
    PUCHAR Condition = (PUCHAR)ConditionWords;
    ULONG Functions, i;

    if (Port->Command == MAPLE_COMMAND_DEVINFO)
    {
        if ((Response != MAPLE_RESPONSE_DEVINFO) || (Words < 1))
            return;

        /* One function per port: keyboard, then mouse, then controller */
        Functions = Reply[1];
        if (Functions & MAPLE_FUNCTION_KEYBOARD)
            Port->Function = MAPLE_FUNCTION_KEYBOARD;
        else if (Functions & MAPLE_FUNCTION_MOUSE)
            Port->Function = MAPLE_FUNCTION_MOUSE;
        else if (Functions & MAPLE_FUNCTION_CONTROLLER)
            Port->Function = MAPLE_FUNCTION_CONTROLLER;
        else
            return;

        /* Nothing held yet */
        Port->Modifiers = 0;
        RtlZeroMemory(Port->Keys, sizeof(Port->Keys));
        Port->Buttons = 0;
        RtlCopyMemory(Port->Condition, DcmCenteredCondition, sizeof(Port->Condition));
        DPRINT1("Maple port %c: %s (functions %08lx)\n", 'A' + Index,
                (Port->Function == MAPLE_FUNCTION_KEYBOARD) ? "keyboard" :
                (Port->Function == MAPLE_FUNCTION_MOUSE) ? "mouse" : "controller",
                Functions);
        return;
    }

    /* GETCOND: the function, then its condition */
    if ((Response != MAPLE_RESPONSE_DATATRF) || (Words < 3) || (Reply[1] != Port->Function))
    {
        DcmPortGone(Port, Index);
        return;
    }

    /* The condition words that came (keyboard 2, controller 2, mouse 5:
       only the first 10 bytes are used) */
    for (i = 0; i < RTL_NUMBER_OF(ConditionWords); i++)
        ConditionWords[i] = (i + 2 <= Words) ? Reply[2 + i] : 0;

    switch (Port->Function)
    {
        case MAPLE_FUNCTION_KEYBOARD:
            DcmKeyboardReport(Port, Condition);
            break;
        case MAPLE_FUNCTION_MOUSE:
            DcmMouseReport(Port, Condition);
            break;
        case MAPLE_FUNCTION_CONTROLLER:
            DcmControllerReport(Port, Condition);
            break;
    }
}

/* Send one frame per port that has something to ask */
static
VOID
DcmStartTransfer(VOID)
{
    volatile ULONG *Table = (volatile ULONG *)((volatile UCHAR *)DcmDma + DCM_TABLE_OFFSET);
    volatile ULONG *Last = NULL;
    ULONG Index, Length, Address;
    PDCM_PORT Port;

    for (Index = 0; Index < DCM_PORTS; Index++)
    {
        Port = &DcmPorts[Index];
        Port->Command = 0;

        if (Port->Function)
        {
            Port->Command = MAPLE_COMMAND_GETCOND;
        }
        else if (Port->ProbeTicks)
        {
            Port->ProbeTicks--;
            continue;
        }
        else
        {
            Port->Command = MAPLE_COMMAND_DEVINFO;
            Port->ProbeTicks = DCM_PROBE_TICKS;
        }

        /* No reply reads as no device */
        *(volatile ULONG *)((volatile UCHAR *)DcmDma + DCM_REPLY_OFFSET(Index)) = 0;

        /* Main unit of the port, sent from the port itself */
        Length = (Port->Command == MAPLE_COMMAND_GETCOND) ? 1 : 0;
        Address = (Index << 6) | 0x20;
        Last = Table;
        Table[0] = Length | (Index << 16);
        Table[1] = DcmDmaPhysical + DCM_REPLY_OFFSET(Index);
        Table[2] = Port->Command | (Address << 8) | ((Index << 6) << 16) | (Length << 24);
        if (Length)
            Table[3] = Port->Function;
        Table += 3 + Length;
    }

    if (!Last)
        return;

    *Last |= 0x80000000;    /* End of the table */
    WRITE_REGISTER_ULONG(MAPLE_DMA_ADDRESS, DcmDmaPhysical + DCM_TABLE_OFFSET);
    WRITE_REGISTER_ULONG(MAPLE_STATE, MAPLE_STATE_BUSY);
    DcmTransferActive = TRUE;
}

static
VOID
NTAPI
DcmTimerDpc(
    _In_ PKDPC Dpc,
    _In_opt_ PVOID Context,
    _In_opt_ PVOID SystemArgument1,
    _In_opt_ PVOID SystemArgument2)
{
    ULONG Index;

    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(SystemArgument1);
    UNREFERENCED_PARAMETER(SystemArgument2);

    /* The previous transfer is still running: next tick */
    if (READ_REGISTER_ULONG(MAPLE_STATE) & MAPLE_STATE_BUSY)
        return;

    if (DcmTransferActive)
    {
        DcmTransferActive = FALSE;
        WRITE_REGISTER_ULONG(HOLLY_ISTNRM, HOLLY_MAPLE_EVENTS);
        for (Index = 0; Index < DCM_PORTS; Index++)
        {
            if (DcmPorts[Index].Command)
                DcmPortReply(&DcmPorts[Index], Index);
        }
    }

    if (DcmGameTicks)
        DcmGameTicks--;

    /* Key repeat */
    if (DcmRepeatScanCode && (--DcmRepeatTicks == 0))
    {
        DcmKey(DcmRepeatScanCode, TRUE);
        DcmRepeatTicks = max(1, 1000 / (max(1, DcmTypematic.Rate) * DCM_TICK_MS));
    }

    DcmStartTransfer();
}

/* DISPATCH ******************************************************************/

static
NTSTATUS
DcmComplete(
    _In_ PIRP Irp,
    _In_ NTSTATUS Status,
    _In_ ULONG_PTR Information)
{
    Irp->IoStatus.Status = Status;
    Irp->IoStatus.Information = Information;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return Status;
}

static
VOID
NTAPI
DcmCancelRead(
    _Inout_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    PDCM_DEVICE Device = DeviceObject->DeviceExtension;
    KIRQL OldIrql;

    IoReleaseCancelSpinLock(Irp->CancelIrql);

    KeAcquireSpinLock(&Device->Lock, &OldIrql);
    if (Device->PendingRead == Irp)
        Device->PendingRead = NULL;
    KeReleaseSpinLock(&Device->Lock, OldIrql);

    DcmComplete(Irp, STATUS_CANCELLED, 0);
}

static
NTSTATUS
NTAPI
DcmDispatchCreateClose(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    UNREFERENCED_PARAMETER(DeviceObject);
    return DcmComplete(Irp, STATUS_SUCCESS, 0);
}

static
NTSTATUS
NTAPI
DcmDispatchCleanup(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    PDCM_DEVICE Device = DeviceObject->DeviceExtension;
    PFILE_OBJECT FileObject = IoGetCurrentIrpStackLocation(Irp)->FileObject;
    PIRP Read = NULL;
    KIRQL OldIrql;

    /* The read of a handle being closed */
    KeAcquireSpinLock(&Device->Lock, &OldIrql);
    if (Device->PendingRead &&
        (IoGetCurrentIrpStackLocation(Device->PendingRead)->FileObject == FileObject) &&
        IoSetCancelRoutine(Device->PendingRead, NULL))
    {
        Read = Device->PendingRead;
        Device->PendingRead = NULL;
    }
    KeReleaseSpinLock(&Device->Lock, OldIrql);

    if (Read)
        DcmComplete(Read, STATUS_CANCELLED, 0);
    return DcmComplete(Irp, STATUS_SUCCESS, 0);
}

static
NTSTATUS
NTAPI
DcmDispatchRead(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    PDCM_DEVICE Device = DeviceObject->DeviceExtension;
    PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
    PIRP Ready;
    KIRQL OldIrql;

    /* The joystick is read by requests only */
    if (DeviceObject == DcmJoystick)
        return DcmComplete(Irp, STATUS_INVALID_DEVICE_REQUEST, 0);

    if (Stack->Parameters.Read.Length < Device->RecordSize)
        return DcmComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);

    KeAcquireSpinLock(&Device->Lock, &OldIrql);

    /* One reader at a time (win32k's raw input thread) */
    if (Device->PendingRead)
    {
        KeReleaseSpinLock(&Device->Lock, OldIrql);
        return DcmComplete(Irp, STATUS_DEVICE_BUSY, 0);
    }

    IoSetCancelRoutine(Irp, DcmCancelRead);
    if (Irp->Cancel && IoSetCancelRoutine(Irp, NULL))
    {
        KeReleaseSpinLock(&Device->Lock, OldIrql);
        return DcmComplete(Irp, STATUS_CANCELLED, 0);
    }

    IoMarkIrpPending(Irp);
    Device->PendingRead = Irp;
    Ready = DcmTakeRead(Device);
    KeReleaseSpinLock(&Device->Lock, OldIrql);

    if (Ready)
        IoCompleteRequest(Ready, IO_NO_INCREMENT);
    return STATUS_PENDING;
}

static
NTSTATUS
NTAPI
DcmDispatchDeviceControl(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
    ULONG InputLength = Stack->Parameters.DeviceIoControl.InputBufferLength;
    ULONG OutputLength = Stack->Parameters.DeviceIoControl.OutputBufferLength;
    PVOID Buffer = Irp->AssociatedIrp.SystemBuffer;

    if (DeviceObject == DcmKeyboard)
    {
        switch (Stack->Parameters.DeviceIoControl.IoControlCode)
        {
            case IOCTL_KEYBOARD_QUERY_ATTRIBUTES:
            {
                PKEYBOARD_ATTRIBUTES Attributes = Buffer;

                if (OutputLength < sizeof(*Attributes))
                    return DcmComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                RtlZeroMemory(Attributes, sizeof(*Attributes));
                Attributes->KeyboardIdentifier.Type = 4;    /* Enhanced 101/102 keys */
                Attributes->KeyboardMode = 1;               /* Scan code set 1 */
                Attributes->NumberOfFunctionKeys = 12;
                Attributes->NumberOfIndicators = 3;
                Attributes->NumberOfKeysTotal = 101;
                Attributes->InputDataQueueLength = DCM_QUEUE_LENGTH;
                Attributes->KeyRepeatMinimum.Rate = 2;
                Attributes->KeyRepeatMinimum.Delay = 250;
                Attributes->KeyRepeatMaximum.Rate = 30;
                Attributes->KeyRepeatMaximum.Delay = 1000;
                return DcmComplete(Irp, STATUS_SUCCESS, sizeof(*Attributes));
            }

            case IOCTL_KEYBOARD_QUERY_INDICATOR_TRANSLATION:
            {
                PKEYBOARD_INDICATOR_TRANSLATION Translation = Buffer;
                ULONG Size = FIELD_OFFSET(KEYBOARD_INDICATOR_TRANSLATION, IndicatorList[3]);

                if (OutputLength < Size)
                    return DcmComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                Translation->NumberOfIndicatorKeys = 3;
                Translation->IndicatorList[0].MakeCode = 0x3A;
                Translation->IndicatorList[0].IndicatorFlags = KEYBOARD_CAPS_LOCK_ON;
                Translation->IndicatorList[1].MakeCode = 0x45;
                Translation->IndicatorList[1].IndicatorFlags = KEYBOARD_NUM_LOCK_ON;
                Translation->IndicatorList[2].MakeCode = 0x46;
                Translation->IndicatorList[2].IndicatorFlags = KEYBOARD_SCROLL_LOCK_ON;
                return DcmComplete(Irp, STATUS_SUCCESS, Size);
            }

            case IOCTL_KEYBOARD_QUERY_INDICATORS:
                if (OutputLength < sizeof(DcmIndicators))
                    return DcmComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                RtlCopyMemory(Buffer, &DcmIndicators, sizeof(DcmIndicators));
                return DcmComplete(Irp, STATUS_SUCCESS, sizeof(DcmIndicators));

            case IOCTL_KEYBOARD_SET_INDICATORS:
                /* Kept for the queries; the keyboard's own LEDs are not set */
                if (InputLength < sizeof(DcmIndicators))
                    return DcmComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                RtlCopyMemory(&DcmIndicators, Buffer, sizeof(DcmIndicators));
                return DcmComplete(Irp, STATUS_SUCCESS, 0);

            case IOCTL_KEYBOARD_QUERY_TYPEMATIC:
                if (OutputLength < sizeof(DcmTypematic))
                    return DcmComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                RtlCopyMemory(Buffer, &DcmTypematic, sizeof(DcmTypematic));
                return DcmComplete(Irp, STATUS_SUCCESS, sizeof(DcmTypematic));

            case IOCTL_KEYBOARD_SET_TYPEMATIC:
            {
                PKEYBOARD_TYPEMATIC_PARAMETERS Typematic = Buffer;

                if (InputLength < sizeof(*Typematic))
                    return DcmComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                DcmTypematic.Rate = max(2, min(30, Typematic->Rate));
                DcmTypematic.Delay = max(250, min(1000, Typematic->Delay));
                return DcmComplete(Irp, STATUS_SUCCESS, 0);
            }
        }
    }
    else if (DeviceObject == DcmJoystick)
    {
        if (Stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_DCJOY_GET_STATE)
        {
            /* The input flags share the buffer with the state */
            ULONG Flags = (InputLength >= sizeof(ULONG)) ? *(PULONG)Buffer : 0;

            if (OutputLength < sizeof(DCJOY_STATE))
                return DcmComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
            DcmJoystickState(Buffer, !(Flags & DCJOY_PEEK));
            return DcmComplete(Irp, STATUS_SUCCESS, sizeof(DCJOY_STATE));
        }
    }
    else if (Stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_MOUSE_QUERY_ATTRIBUTES)
    {
        PMOUSE_ATTRIBUTES Attributes = Buffer;

        if (OutputLength < sizeof(*Attributes))
            return DcmComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
        Attributes->MouseIdentifier = WHEELMOUSE_HID_HARDWARE;
        Attributes->NumberOfButtons = 3;
        Attributes->SampleRate = 1000 / DCM_TICK_MS;
        Attributes->InputDataQueueLength = DCM_QUEUE_LENGTH;
        return DcmComplete(Irp, STATUS_SUCCESS, sizeof(*Attributes));
    }

    return DcmComplete(Irp, STATUS_INVALID_DEVICE_REQUEST, 0);
}

/* INITIALIZATION ************************************************************/

static
NTSTATUS
DcmCreateDevice(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PCWSTR Name,
    _In_ DEVICE_TYPE Type,
    _In_ ULONG RecordSize,
    _Out_ PDEVICE_OBJECT *DeviceObject)
{
    UNICODE_STRING DeviceName;
    PDCM_DEVICE Device;
    NTSTATUS Status;

    RtlInitUnicodeString(&DeviceName, Name);
    Status = IoCreateDevice(DriverObject, sizeof(DCM_DEVICE), &DeviceName,
                            Type, 0, FALSE, DeviceObject);
    if (!NT_SUCCESS(Status))
        return Status;

    Device = (*DeviceObject)->DeviceExtension;
    RtlZeroMemory(Device, sizeof(*Device));
    KeInitializeSpinLock(&Device->Lock);
    Device->RecordSize = RecordSize;

    (*DeviceObject)->Flags |= DO_BUFFERED_IO;
    (*DeviceObject)->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

/* The DMA page: physically contiguous in system RAM, used only through P2 */
static
NTSTATUS
DcmAllocateDmaPage(VOID)
{
    PHYSICAL_ADDRESS Highest;
    PVOID Page;
    PMDL Mdl;

    Highest.QuadPart = 0x0CFFFFFF;
    Page = MmAllocateContiguousMemory(PAGE_SIZE, Highest);
    if (!Page)
        return STATUS_INSUFFICIENT_RESOURCES;

    /* No dirty line of the cached mapping may be written back over the
       replies later: write back and drop them once */
    Mdl = IoAllocateMdl(Page, PAGE_SIZE, FALSE, FALSE, NULL);
    if (!Mdl)
        return STATUS_INSUFFICIENT_RESOURCES;
    MmBuildMdlForNonPagedPool(Mdl);
    KeFlushIoBuffers(Mdl, TRUE, TRUE);
    IoFreeMdl(Mdl);

    DcmDmaPhysical = MmGetPhysicalAddress(Page).LowPart;
    DcmDma = (volatile ULONG *)(ULONG_PTR)(0xA0000000UL | DcmDmaPhysical);
    RtlZeroMemory((PVOID)DcmDma, PAGE_SIZE);
    return STATUS_SUCCESS;
}

static
VOID
DcmInitializeBus(VOID)
{
    ULONG i;

    /* Software-triggered DMA only (not at each vertical blank), and let a
       transfer left running by the boot code end */
    WRITE_REGISTER_ULONG(MAPLE_DMA_TRIGGER, 0);
    for (i = 0; (i < 1000000) && (READ_REGISTER_ULONG(MAPLE_STATE) & MAPLE_STATE_BUSY); i++)
        ;

    WRITE_REGISTER_ULONG(MAPLE_DMA_PROTECTION, MAPLE_DMA_PROTECTION_RAM);
    WRITE_REGISTER_ULONG(MAPLE_SPEED, MAPLE_SPEED_2MBPS_TIMEOUT);
    WRITE_REGISTER_ULONG(MAPLE_ENABLE, 1);

    /* The Maple events stay masked and acknowledged */
    WRITE_REGISTER_ULONG(HOLLY_IML2NRM, READ_REGISTER_ULONG(HOLLY_IML2NRM) & ~HOLLY_MAPLE_EVENTS);
    WRITE_REGISTER_ULONG(HOLLY_IML4NRM, READ_REGISTER_ULONG(HOLLY_IML4NRM) & ~HOLLY_MAPLE_EVENTS);
    WRITE_REGISTER_ULONG(HOLLY_IML6NRM, READ_REGISTER_ULONG(HOLLY_IML6NRM) & ~HOLLY_MAPLE_EVENTS);
    WRITE_REGISTER_ULONG(HOLLY_ISTNRM, HOLLY_MAPLE_EVENTS);
}

NTSTATUS
NTAPI
DriverEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath)
{
    UNICODE_STRING LinkName = RTL_CONSTANT_STRING(DCJOY_LINK_NAME);
    UNICODE_STRING DeviceName = RTL_CONSTANT_STRING(DCJOY_DEVICE_NAME);
    LARGE_INTEGER DueTime;
    NTSTATUS Status;

    UNREFERENCED_PARAMETER(RegistryPath);

    Status = DcmAllocateDmaPage();
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("Maple: no DMA page (Status %lx)\n", Status);
        return Status;
    }

    Status = DcmCreateDevice(DriverObject, L"\\Device\\KeyboardClass0", FILE_DEVICE_KEYBOARD,
                             sizeof(KEYBOARD_INPUT_DATA), &DcmKeyboard);
    if (NT_SUCCESS(Status))
    {
        Status = DcmCreateDevice(DriverObject, L"\\Device\\PointerClass0", FILE_DEVICE_MOUSE,
                                 sizeof(MOUSE_INPUT_DATA), &DcmMouse);
    }
    if (NT_SUCCESS(Status))
    {
        Status = DcmCreateDevice(DriverObject, DCJOY_DEVICE_NAME, FILE_DEVICE_UNKNOWN,
                                 0, &DcmJoystick);
    }
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("Maple: cannot create the input devices (Status %lx)\n", Status);
        if (DcmMouse)
            IoDeleteDevice(DcmMouse);
        if (DcmKeyboard)
            IoDeleteDevice(DcmKeyboard);
        return Status;
    }

    /* \\.\DcJoystick for winejoystick.drv; without it there is no joystick */
    Status = IoCreateSymbolicLink(&LinkName, &DeviceName);
    if (!NT_SUCCESS(Status))
        DPRINT1("Maple: no joystick link (Status %lx)\n", Status);

    DriverObject->MajorFunction[IRP_MJ_CREATE] = DcmDispatchCreateClose;
    DriverObject->MajorFunction[IRP_MJ_CLOSE] = DcmDispatchCreateClose;
    DriverObject->MajorFunction[IRP_MJ_CLEANUP] = DcmDispatchCleanup;
    DriverObject->MajorFunction[IRP_MJ_READ] = DcmDispatchRead;
    DriverObject->MajorFunction[IRP_MJ_DEVICE_CONTROL] = DcmDispatchDeviceControl;
    /* The keyboard's, mouse's and controller's nodes of the device tree
       (Enum\Root\DC_KEYBOARD, DC_MOUSE, DC_CONTROLLER) */
    DriverObject->DriverExtension->AddDevice = DcPnpAddDevice;
    DriverObject->MajorFunction[IRP_MJ_PNP] = DcPnpDispatchPnp;
    DriverObject->MajorFunction[IRP_MJ_POWER] = DcPnpDispatchPower;

    DcmInitializeBus();

    KeInitializeDpc(&DcmDpc, DcmTimerDpc, NULL);
    KeInitializeTimerEx(&DcmTimer, NotificationTimer);
    DueTime.QuadPart = -10000LL * DCM_TICK_MS;
    KeSetTimerEx(&DcmTimer, DueTime, DCM_TICK_MS, &DcmDpc);

    DPRINT1("Maple: input devices ready, DMA page at %08lx\n", DcmDmaPhysical);
    return STATUS_SUCCESS;
}

/* EOF */
