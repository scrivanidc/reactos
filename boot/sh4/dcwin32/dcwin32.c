/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Initial command (starts winlogon, or stands in for it), the
 *              shell launcher and Win32 tests
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Started by smss as the initial command. With winlogon.exe, msgina.dll
 * and userinit.exe on the card it makes the card's registry (made from the
 * LiveCD hives) that of an installed system, then starts winlogon and
 * waits on it (DcRunLogon); userinit starts "dcwin32 shell explorer.exe",
 * which registers the shell's COM classes when the registry lacks them,
 * makes the Start menu shortcuts and keeps explorer.exe running.
 * Without winlogon.exe it does what winlogon and userinit do itself, as
 * before the logon was ported: the interactive window station and
 * desktop, the keyboard layout, the user environment (LocalSystem with
 * the Default profile, as on the LiveCD), services.exe and lsass, the
 * shell. It never exits: smss treats the end of the initial command as
 * fatal. The output goes to the boot screen and, through
 * OutputDebugString, to the serial port.
 *
 * "dcwin32 tests" (from Start > Run) runs the tests that brought up the
 * port: system information, files, a thread, a child process, the GUI
 * DLLs and a test window that shows the input it gets. "dcwin32 sound"
 * tests the wave output (tones, then the system sounds).
 */

#include <stdarg.h>

#define WIN32_NO_STATUS
#define COBJMACROS  /* before windows.h, which brings objidl.h */
#include <windows.h>
#include <winioctl.h>
#include <commctrl.h>
#include <shlobj.h>
#include <setupapi.h>
#include <ntsecapi.h>
#include <sddl.h>

#define NTOS_MODE_USER
#include <ndk/exfuncs.h>
#include <ndk/rtlfuncs.h>

#include <ndk/ketypes.h>
#include <ndk/kefuncs.h>
#include <ndk/psfuncs.h>
#include <ndk/iofuncs.h>
#include <ndk/cmfuncs.h>
#include <ndk/obfuncs.h>
#include <ndk/setypes.h>
#include <drivers/sh4/dcsd.h>

/* From ntdll.dll */
int __cdecl _vsnprintf(char *Buffer, size_t Count, const char *Format, va_list Arguments);
int __cdecl _snprintf(char *Buffer, size_t Count, const char *Format, ...);
unsigned long __cdecl strtoul(const char *String, char **End, int Base);

static
VOID
DcPrint(
    _In_ PCSTR Format,
    ...)
{
    CHAR Buffer[256];
    va_list Arguments;
    int Length;

    va_start(Arguments, Format);
    Length = _vsnprintf(Buffer, sizeof(Buffer) - 1, Format, Arguments);
    va_end(Arguments);
    if (Length < 0)
        Length = sizeof(Buffer) - 1;
    Buffer[Length] = ANSI_NULL;

    /* OutputDebugString raises DBG_PRINTEXCEPTION_C and prints from its
       handler (a test of user-mode SEH on its own). The kernel debugger
       output goes to the boot screen (DEBUGPORT=SCREEN) and to the serial
       port unless the SD card uses it, so no NtDisplayString as well. */
    OutputDebugStringA(Buffer);
}

static HANDLE DcThreadEvent;

static
DWORD
WINAPI
DcThread(
    _In_ LPVOID Parameter)
{
    DcPrint("dcwin32: thread %lu running, parameter %p\r\n",
            GetCurrentThreadId(), Parameter);
    SetEvent(DcThreadEvent);
    return 7;
}

static
VOID
DcTestSystem(VOID)
{
    OSVERSIONINFOA Version;
    SYSTEM_INFO SystemInfo;
    MEMORYSTATUS Memory;
    CHAR Directory[MAX_PATH];

    Version.dwOSVersionInfoSize = sizeof(Version);
    if (GetVersionExA(&Version))
    {
        DcPrint("dcwin32: Windows %lu.%lu build %lu %s\r\n",
                Version.dwMajorVersion, Version.dwMinorVersion,
                Version.dwBuildNumber, Version.szCSDVersion);
    }

    GetSystemInfo(&SystemInfo);
    DcPrint("dcwin32: processor architecture %u, level %u, %lu processor(s), page size %lu\r\n",
            SystemInfo.wProcessorArchitecture, SystemInfo.wProcessorLevel,
            SystemInfo.dwNumberOfProcessors, SystemInfo.dwPageSize);

    Memory.dwLength = sizeof(Memory);
    GlobalMemoryStatus(&Memory);
    DcPrint("dcwin32: memory %lu KB, %lu KB free\r\n",
            (ULONG)(Memory.dwTotalPhys / 1024), (ULONG)(Memory.dwAvailPhys / 1024));

    if (GetSystemDirectoryA(Directory, sizeof(Directory)))
        DcPrint("dcwin32: system directory %s\r\n", Directory);
}

static
VOID
DcTestFiles(VOID)
{
    WIN32_FIND_DATAA FindData;
    CHAR Header[2];
    HANDLE File, Find;
    DWORD Read;

    File = CreateFileA("C:\\ReactOS\\System32\\kernel32.dll", GENERIC_READ, FILE_SHARE_READ,
                       NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (File == INVALID_HANDLE_VALUE)
    {
        DcPrint("dcwin32: CreateFile failed, error %lu\r\n", GetLastError());
    }
    else
    {
        if (ReadFile(File, Header, sizeof(Header), &Read, NULL) && (Read == sizeof(Header)))
        {
            DcPrint("dcwin32: kernel32.dll is %lu bytes, starts with %c%c\r\n",
                    GetFileSize(File, NULL), Header[0], Header[1]);
        }
        else
        {
            DcPrint("dcwin32: ReadFile failed, error %lu\r\n", GetLastError());
        }
        CloseHandle(File);
    }

    /* \Device\Null, created by null.sys (loaded from the card) */
    File = CreateFileA("NUL", GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (File == INVALID_HANDLE_VALUE)
    {
        DcPrint("dcwin32: cannot open NUL, error %lu\r\n", GetLastError());
    }
    else
    {
        if (WriteFile(File, "Dreamcast", 9, &Read, NULL))
            DcPrint("dcwin32: NUL (null.sys) took %lu bytes\r\n", Read);
        else
            DcPrint("dcwin32: WriteFile to NUL failed, error %lu\r\n", GetLastError());
        CloseHandle(File);
    }

    Find = FindFirstFileA("C:\\ReactOS\\System32\\*.*", &FindData);
    if (Find == INVALID_HANDLE_VALUE)
    {
        DcPrint("dcwin32: FindFirstFile failed, error %lu\r\n", GetLastError());
        return;
    }
    do
    {
        DcPrint("dcwin32:   %-14s %8lu%s\r\n", FindData.cFileName, FindData.nFileSizeLow,
                (FindData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? " <DIR>" : "");
    } while (FindNextFileA(Find, &FindData));
    FindClose(Find);
}

static
VOID
DcTestThread(VOID)
{
    HANDLE Thread;
    DWORD ThreadId, ExitCode = 0;

    DcThreadEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
    Thread = CreateThread(NULL, 0, DcThread, (LPVOID)0x1234, 0, &ThreadId);
    if (!Thread)
    {
        DcPrint("dcwin32: CreateThread failed, error %lu\r\n", GetLastError());
        return;
    }

    if (WaitForSingleObject(DcThreadEvent, 5000) != WAIT_OBJECT_0)
        DcPrint("dcwin32: the thread did not signal its event\r\n");
    WaitForSingleObject(Thread, 5000);
    GetExitCodeThread(Thread, &ExitCode);
    DcPrint("dcwin32: thread %lu exited with %lu\r\n", ThreadId, ExitCode);
    CloseHandle(Thread);
}

/* Writes to the SD card: a boot counter that survives restarts, and a
   64 KB file written, read back and compared */
static
VOID
DcTestWrite(VOID)
{
    static ULONG Data[64 * 1024 / sizeof(ULONG)];
    CHAR Text[32];
    HANDLE File;
    DWORD Done, i, Errors;
    ULONG Count = 0;

    File = CreateFileA("C:\\dcboot.txt", GENERIC_READ | GENERIC_WRITE, 0, NULL,
                       OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (File == INVALID_HANDLE_VALUE)
    {
        DcPrint("dcwin32: cannot open C:\\dcboot.txt, error %lu\r\n", GetLastError());
        return;
    }
    if (ReadFile(File, Text, sizeof(Text) - 1, &Done, NULL) && Done)
    {
        Text[Done] = ANSI_NULL;
        Count = strtoul(Text, NULL, 10);
    }
    Count++;
    Done = (DWORD)_snprintf(Text, sizeof(Text), "%lu\r\n", Count);
    SetFilePointer(File, 0, NULL, FILE_BEGIN);
    if (WriteFile(File, Text, Done, &Done, NULL) && SetEndOfFile(File) &&
        FlushFileBuffers(File))
    {
        DcPrint("dcwin32: boot %lu with this card (C:\\dcboot.txt)\r\n", Count);
    }
    else
    {
        DcPrint("dcwin32: cannot update C:\\dcboot.txt, error %lu\r\n", GetLastError());
    }
    CloseHandle(File);

    /* A larger file: many sectors, several pages */
    for (i = 0; i < RTL_NUMBER_OF(Data); i++)
        Data[i] = (i * 2654435761UL) ^ Count;
    File = CreateFileA("C:\\dcwrite.bin", GENERIC_READ | GENERIC_WRITE, 0, NULL,
                       CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (File == INVALID_HANDLE_VALUE)
    {
        DcPrint("dcwin32: cannot create C:\\dcwrite.bin, error %lu\r\n", GetLastError());
        return;
    }
    if (!WriteFile(File, Data, sizeof(Data), &Done, NULL) || (Done != sizeof(Data)) ||
        !FlushFileBuffers(File))
    {
        DcPrint("dcwin32: writing C:\\dcwrite.bin failed, error %lu\r\n", GetLastError());
        CloseHandle(File);
        return;
    }
    CloseHandle(File);

    /* Read it back from a new handle */
    RtlZeroMemory(Data, sizeof(Data));
    File = CreateFileA("C:\\dcwrite.bin", GENERIC_READ, 0, NULL, OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL, NULL);
    if ((File == INVALID_HANDLE_VALUE) ||
        !ReadFile(File, Data, sizeof(Data), &Done, NULL) || (Done != sizeof(Data)))
    {
        DcPrint("dcwin32: reading C:\\dcwrite.bin failed, error %lu\r\n", GetLastError());
        if (File != INVALID_HANDLE_VALUE)
            CloseHandle(File);
        return;
    }
    CloseHandle(File);

    for (i = 0, Errors = 0; i < RTL_NUMBER_OF(Data); i++)
    {
        if (Data[i] != ((i * 2654435761UL) ^ Count))
            Errors++;
    }
    DcPrint("dcwin32: C:\\dcwrite.bin: %lu bytes written and read back, %lu bad words\r\n",
            (ULONG)sizeof(Data), Errors);
}

/* The GUI DLLs: the registry through advapi32.dll, then gdi32.dll (with
   user32.dll), whose initialization makes the first win32k system calls */
typedef LONG (WINAPI *PDC_REG_OPEN_KEY_EX_A)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
typedef LONG (WINAPI *PDC_REG_QUERY_VALUE_EX_A)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
typedef LONG (WINAPI *PDC_REG_CLOSE_KEY)(HKEY);
typedef HGDIOBJ (WINAPI *PDC_GET_STOCK_OBJECT)(int);

static
VOID
DcTestGuiDlls(VOID)
{
    PDC_REG_OPEN_KEY_EX_A DcRegOpenKeyExA;
    PDC_REG_QUERY_VALUE_EX_A DcRegQueryValueExA;
    PDC_REG_CLOSE_KEY DcRegCloseKey;
    PDC_GET_STOCK_OBJECT DcGetStockObject;
    HMODULE Advapi32, Gdi32;
    CHAR Value[128];
    DWORD Type, Size = sizeof(Value) - 1;
    HKEY Key;
    LONG Error;

    Advapi32 = LoadLibraryA("advapi32.dll");
    if (!Advapi32)
    {
        DcPrint("dcwin32: cannot load advapi32.dll, error %lu\r\n", GetLastError());
    }
    else
    {
        DcRegOpenKeyExA = (PDC_REG_OPEN_KEY_EX_A)GetProcAddress(Advapi32, "RegOpenKeyExA");
        DcRegQueryValueExA = (PDC_REG_QUERY_VALUE_EX_A)GetProcAddress(Advapi32, "RegQueryValueExA");
        DcRegCloseKey = (PDC_REG_CLOSE_KEY)GetProcAddress(Advapi32, "RegCloseKey");
        Error = DcRegOpenKeyExA(HKEY_LOCAL_MACHINE,
                                "SYSTEM\\CurrentControlSet\\Control\\Session Manager\\SubSystems",
                                0, KEY_READ, &Key);
        if (Error == ERROR_SUCCESS)
        {
            Error = DcRegQueryValueExA(Key, "Kmode", NULL, &Type, (LPBYTE)Value, &Size);
            if (Error == ERROR_SUCCESS)
            {
                Value[Size] = ANSI_NULL;
                DcPrint("dcwin32: registry (advapi32.dll): Kmode = %s\r\n", Value);
            }
            DcRegCloseKey(Key);
        }
        if (Error != ERROR_SUCCESS)
            DcPrint("dcwin32: registry (advapi32.dll) error %ld\r\n", Error);
    }

    DcPrint("dcwin32: loading gdi32.dll (and user32.dll)\r\n");
    Gdi32 = LoadLibraryA("gdi32.dll");
    if (!Gdi32)
    {
        DcPrint("dcwin32: cannot load gdi32.dll, error %lu\r\n", GetLastError());
        return;
    }
    DcGetStockObject = (PDC_GET_STOCK_OBJECT)GetProcAddress(Gdi32, "GetStockObject");
    DcPrint("dcwin32: gdi32.dll loaded, white brush %p\r\n", DcGetStockObject(WHITE_BRUSH));
}

/*
 * The first window: a window station and a desktop (win32k loads the
 * display driver for the first desktop), a window class, a window painted
 * by its window procedure (win32k calls it back in user mode), and a few
 * seconds of messages.
 */
static ULONG DcPaintCount;

/* Where the memory goes: the kernel's page census (printed by the kernel,
   SH-4 port) and the processes. Off unless HKLM\SOFTWARE\ReactOS-DC has
   the DWORD value Census = 1 (a memory investigation). */
static
BOOL
DcCensusEnabled(VOID)
{
    static LONG Enabled = -1;
    DWORD Value = 0, Type, Size = sizeof(Value);
    HKEY Key;

    if (Enabled < 0)
    {
        Enabled = 0;
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\ReactOS-DC", 0, KEY_QUERY_VALUE,
                          &Key) == ERROR_SUCCESS)
        {
            if (RegQueryValueExA(Key, "Census", NULL, &Type, (LPBYTE)&Value, &Size) ==
                    ERROR_SUCCESS && Type == REG_DWORD && Value == 1)
            {
                Enabled = 1;
            }
            RegCloseKey(Key);
        }
    }
    return (Enabled == 1);
}

static
VOID
DcCensus(
    _In_ PCSTR Where)
{
    static UCHAR Buffer[16 * 1024];
    PSYSTEM_PROCESS_INFORMATION Process;
    ULONG Value, Offset = 0;

    if (!DcCensusEnabled())
        return;
    DcPrint("dcwin32: memory census, %s\r\n", Where);
    NtQuerySystemInformation(SystemFullMemoryInformation, &Value, sizeof(Value), NULL);

    if (!NT_SUCCESS(NtQuerySystemInformation(SystemProcessInformation, Buffer, sizeof(Buffer), NULL)))
        return;
    do
    {
        Process = (PSYSTEM_PROCESS_INFORMATION)(Buffer + Offset);
        DcPrint("dcwin32:   process %4lu %-12.*S working set %5lu KB, private %5lu KB\r\n",
                HandleToUlong(Process->UniqueProcessId),
                Process->ImageName.Length / sizeof(WCHAR),
                Process->ImageName.Buffer ? Process->ImageName.Buffer : L"(idle)",
                (ULONG)(Process->WorkingSetSize / 1024),
                (ULONG)(Process->PagefileUsage / 1024));
        Offset += Process->NextEntryOffset;
    } while (Process->NextEntryOffset);
}

static
ULONG
DcFreeKb(VOID)
{
    MEMORYSTATUS Memory;

    Memory.dwLength = sizeof(Memory);
    GlobalMemoryStatus(&Memory);
    return (ULONG)(Memory.dwAvailPhys / 1024);
}

/* user32: what winlogon calls before creating the interactive window
   station (win32k accepts that only from the logon process) */
BOOL WINAPI RegisterLogonProcess(DWORD ProcessId, BOOL Register);

/* Rectangle of one text line of the test window (line 1 typed text,
   2 last event): inside color band number Line */
static
VOID
DcLineRect(
    _In_ const RECT *Client,
    _In_ ULONG Line,
    _Out_ RECT *Rect)
{
    *Rect = *Client;
    Rect->top = Client->bottom * Line / 6 + 12;
    Rect->bottom = Rect->top + 24;
}

/* Repaint one text line */
static
VOID
DcInvalidateLine(
    _In_ HWND Window,
    _In_ ULONG Line)
{
    RECT Client, Rect;

    GetClientRect(Window, &Client);
    DcLineRect(&Client, Line, &Rect);
    InvalidateRect(Window, &Rect, FALSE);
}

/* Repaint the 7x7 click marker */
static
VOID
DcInvalidateMarker(
    _In_ HWND Window,
    _In_ const POINT *Click)
{
    RECT Rect;

    if (Click->x < 0)
        return;
    Rect.left = Click->x - 3;
    Rect.top = Click->y - 3;
    Rect.right = Click->x + 4;
    Rect.bottom = Click->y + 4;
    InvalidateRect(Window, &Rect, FALSE);
}

static
LRESULT
CALLBACK
DcWindowProc(
    _In_ HWND Window,
    _In_ UINT Message,
    _In_ WPARAM WParam,
    _In_ LPARAM LParam)
{
    static const COLORREF Colors[] =
    {
        RGB(0xE0, 0x30, 0x30), RGB(0xF0, 0x90, 0x20), RGB(0xF0, 0xE0, 0x30),
        RGB(0x30, 0xB0, 0x40), RGB(0x30, 0x60, 0xE0), RGB(0x80, 0x40, 0xC0)
    };
    static const WCHAR Text[] = L"ReactOS on the Sega Dreamcast";
    static WCHAR Typed[64] = L"Type: ";
    static ULONG TypedLength = 6;
    static WCHAR Event[96] = L"Keyboard, mouse or controller...";
    static POINT Click = { -1, -1 };
    PAINTSTRUCT Paint;
    RECT Client, Band, Marker, TypedRect, EventRect;
    HBRUSH Brush;
    HDC Dc;
    INT SavedDc;
    ULONG i;

    switch (Message)
    {
        case WM_CHAR:
            if ((WParam == L'\b') && (TypedLength > 6))
                TypedLength--;
            else if ((WParam >= L' ') && (TypedLength < RTL_NUMBER_OF(Typed) - 2))
                Typed[TypedLength++] = (WCHAR)WParam;
            Typed[TypedLength] = UNICODE_NULL;
            DcInvalidateLine(Window, 1);
            return 0;

        case WM_KEYDOWN:
        case WM_KEYUP:
            wsprintfW(Event, L"Key %s: virtual key %02X, scan code %03X",
                      (Message == WM_KEYDOWN) ? L"down" : L"up",
                      (UINT)WParam, (UINT)((LParam >> 16) & 0x1FF));
            DcPrint("dcwin32: %S\r\n", Event);
            DcInvalidateLine(Window, 2);
            return 0;

        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN:
            DcInvalidateMarker(Window, &Click);
            Click.x = (SHORT)LOWORD(LParam);
            Click.y = (SHORT)HIWORD(LParam);
            DcInvalidateMarker(Window, &Click);
            wsprintfW(Event, L"%s button at %d, %d",
                      (Message == WM_LBUTTONDOWN) ? L"Left" :
                      (Message == WM_RBUTTONDOWN) ? L"Right" : L"Middle",
                      Click.x, Click.y);
            DcPrint("dcwin32: %S\r\n", Event);
            DcInvalidateLine(Window, 2);
            return 0;

        case WM_MOUSEWHEEL:
            wsprintfW(Event, L"Wheel %d", (SHORT)HIWORD(WParam));
            DcPrint("dcwin32: %S\r\n", Event);
            DcInvalidateLine(Window, 2);
            return 0;

        case WM_TIMER:
            DcPrint("dcwin32: up %lu s, %lu KB free\r\n", GetTickCount() / 1000, DcFreeKb());
            return 0;

        case WM_PAINT:
            DcPaintCount++;
            Dc = BeginPaint(Window, &Paint);
            GetClientRect(Window, &Client);
            DcLineRect(&Client, 1, &TypedRect);
            DcLineRect(&Client, 2, &EventRect);

            /* The bands leave out the two changing lines: those are drawn
               opaque below, so they never show an empty band (flicker) */
            SavedDc = SaveDC(Dc);
            ExcludeClipRect(Dc, TypedRect.left, TypedRect.top, TypedRect.right, TypedRect.bottom);
            ExcludeClipRect(Dc, EventRect.left, EventRect.top, EventRect.right, EventRect.bottom);
            for (i = 0; i < RTL_NUMBER_OF(Colors); i++)
            {
                Band = Client;
                Band.top = Client.bottom * i / RTL_NUMBER_OF(Colors);
                Band.bottom = Client.bottom * (i + 1) / RTL_NUMBER_OF(Colors);
                Brush = CreateSolidBrush(Colors[i]);
                FillRect(Dc, &Band, Brush);
                DeleteObject(Brush);
            }
            RestoreDC(Dc, SavedDc);

            SetBkMode(Dc, TRANSPARENT);
            SetTextColor(Dc, RGB(0xFF, 0xFF, 0xFF));
            TextOutW(Dc, 16, 16, Text, RTL_NUMBER_OF(Text) - 1);
            SetBkColor(Dc, Colors[1]);
            ExtTextOutW(Dc, 16, TypedRect.top, ETO_OPAQUE, &TypedRect, Typed, TypedLength, NULL);
            SetBkColor(Dc, Colors[2]);
            ExtTextOutW(Dc, 16, EventRect.top, ETO_OPAQUE, &EventRect, Event, lstrlenW(Event), NULL);
            if (Click.x >= 0)
            {
                Marker.left = Click.x - 3;
                Marker.top = Click.y - 3;
                Marker.right = Click.x + 4;
                Marker.bottom = Click.y + 4;
                FillRect(Dc, &Marker, GetStockObject(WHITE_BRUSH));
            }
            EndPaint(Window, &Paint);
            return 0;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(Window, Message, WParam, LParam);
}

static
BOOL
DcCreateDesktop(VOID)
{
    HWINSTA WindowStation;
    HDESK Desktop;
    HKL Layout;
    HDC Dc;

    DcPrint("dcwin32: %lu KB free before the window station\r\n", DcFreeKb());
    DcCensus("before the window station");

    /* dcwin32 stands in for winlogon */
    if (!RegisterLogonProcess(GetCurrentProcessId(), TRUE))
        DcPrint("dcwin32: RegisterLogonProcess failed, error %lu\r\n", GetLastError());

    WindowStation = CreateWindowStationW(L"WinSta0", 0, WINSTA_ALL_ACCESS, NULL);
    if (!WindowStation || !SetProcessWindowStation(WindowStation))
    {
        DcPrint("dcwin32: no window station, error %lu\r\n", GetLastError());
        return FALSE;
    }
    Desktop = CreateDesktopW(L"Default", NULL, NULL, 0, GENERIC_ALL, NULL);
    if (!Desktop || !SetThreadDesktop(Desktop))
    {
        DcPrint("dcwin32: no desktop, error %lu\r\n", GetLastError());
        return FALSE;
    }
    SwitchDesktop(Desktop);
    DcPrint("dcwin32: desktop created, screen %dx%d, %lu KB free\r\n",
            GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), DcFreeKb());
    DcCensus("after the desktop");

    /* The user's keyboard layout (winlogon loads it on a PC): without one
       win32k drops the keystrokes */
    Layout = LoadKeyboardLayoutW(L"00000409", KLF_ACTIVATE);
    DcPrint("dcwin32: keyboard layout %p%s\r\n", Layout,
            Layout ? "" : " NOT LOADED");

    /* win32k starts the display (driver, system cursors) for the first
       process that takes a DC or creates a window, and stops it when no
       such process is left. winlogon does that on a PC, before the shell:
       classes registered earlier get no cursor (SYSTEMCUR(ARROW) == NULL),
       which left the busy cursor over explorer's desktop; and the display
       went down whenever explorer exited. */
    Dc = GetDC(NULL);
    if (Dc)
        ReleaseDC(NULL, Dc);
    else
        DcPrint("dcwin32: no display DC, error %lu\r\n", GetLastError());
    DcPrint("dcwin32: display started, %lu KB free\r\n", DcFreeKb());
    return TRUE;
}

/* The test window, on the desktop of the caller */
static
HWND
DcTestWindow(VOID)
{
    WNDCLASSW Class;
    HWND Window;

    ZeroMemory(&Class, sizeof(Class));
    Class.lpfnWndProc = DcWindowProc;
    Class.hInstance = GetModuleHandleW(NULL);
    Class.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    Class.lpszClassName = L"DcWin32";
    if (!RegisterClassW(&Class))
    {
        DcPrint("dcwin32: RegisterClass failed, error %lu\r\n", GetLastError());
        return NULL;
    }

    Window = CreateWindowExW(0, L"DcWin32", L"ReactOS on the Dreamcast",
                             WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                             80, 60, 480, 320, NULL, NULL, Class.hInstance, NULL);
    if (!Window)
    {
        DcPrint("dcwin32: CreateWindow failed, error %lu\r\n", GetLastError());
        return NULL;
    }
    UpdateWindow(Window);
    DcPrint("dcwin32: window %p created, %lu paint(s), %lu KB free\r\n",
            Window, DcPaintCount, DcFreeKb());

    SetFocus(Window);
    return Window;
}

static
VOID
DcTestResources(VOID)
{
    CHAR Text[128];
    SYSTEMTIME Time;
    DWORD Length;

    /* A system message text (kernel32 message table) */
    Length = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                            NULL, ERROR_FILE_NOT_FOUND, 0, Text, sizeof(Text), NULL);
    if (Length)
    {
        /* Drop the trailing line break */
        while (Length && ((Text[Length - 1] == '\r') || (Text[Length - 1] == '\n')))
            Text[--Length] = ANSI_NULL;
        DcPrint("dcwin32: message %lu: \"%s\"\r\n", (ULONG)ERROR_FILE_NOT_FOUND, Text);
    }
    else
    {
        DcPrint("dcwin32: FormatMessage failed, error %lu\r\n", GetLastError());
    }

    /* Locale tables */
    if (GetLocaleInfoA(LOCALE_USER_DEFAULT, LOCALE_SENGLANGUAGE, Text, sizeof(Text)))
    {
        DcPrint("dcwin32: user locale %04lx, language %s\r\n",
                (ULONG)GetUserDefaultLCID(), Text);
    }
    else
    {
        DcPrint("dcwin32: GetLocaleInfo failed, error %lu\r\n", GetLastError());
    }

    GetLocalTime(&Time);
    if (GetDateFormatA(LOCALE_USER_DEFAULT, DATE_LONGDATE, &Time, NULL, Text, sizeof(Text)))
        DcPrint("dcwin32: date %s\r\n", Text);
    else
        DcPrint("dcwin32: GetDateFormat failed, error %lu\r\n", GetLastError());

    if (GetNumberFormatA(LOCALE_USER_DEFAULT, 0, "1234567.891", NULL, Text, sizeof(Text)))
        DcPrint("dcwin32: number %s\r\n", Text);
    else
        DcPrint("dcwin32: GetNumberFormat failed, error %lu\r\n", GetLastError());
}

static
VOID
DcTestProcess(VOID)
{
    CHAR CommandLine[] = "C:\\ReactOS\\System32\\dcwin32.exe child";
    STARTUPINFOA StartupInfo;
    PROCESS_INFORMATION ProcessInfo;
    DWORD ExitCode = 0;

    ZeroMemory(&StartupInfo, sizeof(StartupInfo));
    StartupInfo.cb = sizeof(StartupInfo);
    if (!CreateProcessA(NULL, CommandLine, NULL, NULL, FALSE, 0, NULL, NULL,
                        &StartupInfo, &ProcessInfo))
    {
        DcPrint("dcwin32: CreateProcess failed, error %lu\r\n", GetLastError());
        return;
    }

    DcPrint("dcwin32: started process %lu\r\n", ProcessInfo.dwProcessId);
    if (WaitForSingleObject(ProcessInfo.hProcess, 30000) != WAIT_OBJECT_0)
        DcPrint("dcwin32: the child process did not exit\r\n");
    GetExitCodeProcess(ProcessInfo.hProcess, &ExitCode);
    DcPrint("dcwin32: process %lu exited with %lu\r\n", ProcessInfo.dwProcessId, ExitCode);
    CloseHandle(ProcessInfo.hThread);
    CloseHandle(ProcessInfo.hProcess);
}

/*
 * The common controls (comctl32.dll, explorer's first DLLs): a progress
 * bar, a trackbar, a list view and a status bar in the color bands below
 * the text lines. The list shows the file version of the new DLLs, read
 * with version.dll. Both DLLs are loaded here, so that dcwin32 still runs
 * without them.
 */
typedef BOOL (WINAPI *PDC_INIT_COMMON_CONTROLS_EX)(const INITCOMMONCONTROLSEX *);
typedef DWORD (WINAPI *PDC_GET_FILE_VERSION_INFO_SIZE_W)(LPCWSTR, LPDWORD);
typedef BOOL (WINAPI *PDC_GET_FILE_VERSION_INFO_W)(LPCWSTR, DWORD, DWORD, LPVOID);
typedef BOOL (WINAPI *PDC_VER_QUERY_VALUE_W)(LPCVOID, LPCWSTR, LPVOID *, PUINT);

static
VOID
DcFileVersion(
    _In_ HMODULE Version,
    _In_ PCWSTR File,
    _Out_writes_(Size) PWSTR Text,
    _In_ ULONG Size)
{
    PDC_GET_FILE_VERSION_INFO_SIZE_W DcGetFileVersionInfoSizeW;
    PDC_GET_FILE_VERSION_INFO_W DcGetFileVersionInfoW;
    PDC_VER_QUERY_VALUE_W DcVerQueryValueW;
    VS_FIXEDFILEINFO *Fixed;
    DWORD Handle, InfoSize;
    UINT FixedSize;
    PVOID Info;

    lstrcpynW(Text, L"(no version)", Size);
    if (!Version)
        return;
    DcGetFileVersionInfoSizeW = (PDC_GET_FILE_VERSION_INFO_SIZE_W)
        GetProcAddress(Version, "GetFileVersionInfoSizeW");
    DcGetFileVersionInfoW = (PDC_GET_FILE_VERSION_INFO_W)
        GetProcAddress(Version, "GetFileVersionInfoW");
    DcVerQueryValueW = (PDC_VER_QUERY_VALUE_W)GetProcAddress(Version, "VerQueryValueW");
    if (!DcGetFileVersionInfoSizeW || !DcGetFileVersionInfoW || !DcVerQueryValueW)
        return;

    InfoSize = DcGetFileVersionInfoSizeW(File, &Handle);
    if (!InfoSize)
        return;
    Info = HeapAlloc(GetProcessHeap(), 0, InfoSize);
    if (!Info)
        return;
    if (DcGetFileVersionInfoW(File, 0, InfoSize, Info) &&
        DcVerQueryValueW(Info, L"\\", (PVOID *)&Fixed, &FixedSize) &&
        (FixedSize >= sizeof(*Fixed)))
    {
        wsprintfW(Text, L"%u.%u.%u.%u",
                  HIWORD(Fixed->dwFileVersionMS), LOWORD(Fixed->dwFileVersionMS),
                  HIWORD(Fixed->dwFileVersionLS), LOWORD(Fixed->dwFileVersionLS));
    }
    HeapFree(GetProcessHeap(), 0, Info);
}

static
VOID
DcTestCommonControls(
    _In_ HWND Window)
{
    static PCWSTR const Files[] =
    {
        L"comctl32.dll", L"version.dll", L"uxtheme.dll", L"usp10.dll",
        L"imm32.dll", L"msimg32.dll"
    };
    PDC_INIT_COMMON_CONTROLS_EX DcInitCommonControlsEx;
    INITCOMMONCONTROLSEX Controls;
    HINSTANCE Instance = GetModuleHandleW(NULL);
    HMODULE Comctl32, Version;
    HWND Status, Progress, Trackbar, List;
    RECT Client, StatusRect;
    LVCOLUMNW Column;
    LVITEMW Item;
    WCHAR Text[32];
    LONG Top, Bottom;
    ULONG i;

    DcPrint("dcwin32: %lu KB free before comctl32\r\n", DcFreeKb());
    Comctl32 = LoadLibraryW(L"comctl32.dll");
    if (!Comctl32)
    {
        DcPrint("dcwin32: cannot load comctl32.dll, error %lu\r\n", GetLastError());
        return;
    }
    Version = LoadLibraryW(L"version.dll");
    if (!Version)
        DcPrint("dcwin32: cannot load version.dll, error %lu\r\n", GetLastError());
    DcPrint("dcwin32: comctl32.dll and version.dll loaded, %lu KB free\r\n", DcFreeKb());

    DcInitCommonControlsEx = (PDC_INIT_COMMON_CONTROLS_EX)
        GetProcAddress(Comctl32, "InitCommonControlsEx");
    Controls.dwSize = sizeof(Controls);
    Controls.dwICC = ICC_WIN95_CLASSES;
    if (!DcInitCommonControlsEx || !DcInitCommonControlsEx(&Controls))
    {
        DcPrint("dcwin32: InitCommonControlsEx failed, error %lu\r\n", GetLastError());
        return;
    }

    /* The window's bands must not paint over its controls */
    SetWindowLongW(Window, GWL_STYLE, GetWindowLongW(Window, GWL_STYLE) | WS_CLIPCHILDREN);
    GetClientRect(Window, &Client);

    Status = CreateWindowExW(0, STATUSCLASSNAMEW, L"comctl32.dll: status bar",
                             WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP,
                             0, 0, 0, 0, Window, (HMENU)1, Instance, NULL);
    Bottom = Client.bottom;
    if (Status && GetWindowRect(Status, &StatusRect))
        Bottom -= StatusRect.bottom - StatusRect.top;

    Top = Client.bottom * 3 / 6 + 6;
    Progress = CreateWindowExW(0, PROGRESS_CLASSW, NULL, WS_CHILD | WS_VISIBLE,
                               16, Top, 200, 18, Window, (HMENU)2, Instance, NULL);
    if (Progress)
        SendMessageW(Progress, PBM_SETPOS, 60, 0);

    Trackbar = CreateWindowExW(0, TRACKBAR_CLASSW, NULL,
                               WS_CHILD | WS_VISIBLE | TBS_AUTOTICKS,
                               232, Top - 6, Client.right - 248, 30,
                               Window, (HMENU)3, Instance, NULL);
    if (Trackbar)
    {
        SendMessageW(Trackbar, TBM_SETRANGE, TRUE, MAKELONG(0, 10));
        SendMessageW(Trackbar, TBM_SETPOS, TRUE, 7);
    }

    List = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, NULL,
                           WS_CHILD | WS_VISIBLE | LVS_REPORT,
                           16, Top + 30, Client.right / 2 - 24, Bottom - Top - 36,
                           Window, (HMENU)4, Instance, NULL);
    if (List)
    {
        ZeroMemory(&Column, sizeof(Column));
        Column.mask = LVCF_TEXT | LVCF_WIDTH;
        Column.cx = 160;
        Column.pszText = (PWSTR)L"DLL";
        SendMessageW(List, LVM_INSERTCOLUMNW, 0, (LPARAM)&Column);
        Column.cx = 140;
        Column.pszText = (PWSTR)L"File version";
        SendMessageW(List, LVM_INSERTCOLUMNW, 1, (LPARAM)&Column);

        for (i = 0; i < RTL_NUMBER_OF(Files); i++)
        {
            ZeroMemory(&Item, sizeof(Item));
            Item.mask = LVIF_TEXT;
            Item.iItem = i;
            Item.pszText = (PWSTR)Files[i];
            SendMessageW(List, LVM_INSERTITEMW, 0, (LPARAM)&Item);

            DcFileVersion(Version, Files[i], Text, RTL_NUMBER_OF(Text));
            Item.iSubItem = 1;
            Item.pszText = Text;
            SendMessageW(List, LVM_SETITEMTEXTW, i, (LPARAM)&Item);
            DcPrint("dcwin32: %S version %S\r\n", Files[i], Text);
        }
    }

    DcPrint("dcwin32: common controls: status %p, progress %p, trackbar %p, list %p, "
            "%lu KB free\r\n", Status, Progress, Trackbar, List, DcFreeKb());
    SetFocus(Window);
}

/*
 * C++ and ATL (dcatl.dll, explorer's runtime): DcAtlTest creates an ATL
 * window in the right half of the first two color bands and shows its
 * results there
 */
typedef BOOL (WINAPI *PDC_ATL_TEST)(HWND, LONG, LONG, LONG, LONG);

static
VOID
DcTestAtl(
    _In_ HWND Window)
{
    PDC_ATL_TEST DcAtlTest;
    HMODULE Atl;
    RECT Client;

    DcPrint("dcwin32: %lu KB free before dcatl\r\n", DcFreeKb());
    Atl = LoadLibraryW(L"dcatl.dll");
    if (!Atl)
    {
        DcPrint("dcwin32: cannot load dcatl.dll, error %lu\r\n", GetLastError());
        return;
    }
    DcAtlTest = (PDC_ATL_TEST)GetProcAddress(Atl, "DcAtlTest");
    if (!DcAtlTest)
    {
        DcPrint("dcwin32: dcatl.dll has no DcAtlTest\r\n");
        return;
    }

    GetClientRect(Window, &Client);
    if (!DcAtlTest(Window, Client.right / 2 + 8, 6, Client.right - 8, Client.bottom * 2 / 6 - 6))
        DcPrint("dcwin32: DcAtlTest failed, error %lu\r\n", GetLastError());
    DcPrint("dcwin32: dcatl done, %lu KB free\r\n", DcFreeKb());
}

/*
 * COM (dccom.dll: rpcrt4, combase, coml2, ole32, oleaut32): DcComTest
 * shows its results in a list box in the right half of the third color
 * band, the summary first
 */
static
VOID
DcTestCom(
    _In_ HWND Window)
{
    PDC_ATL_TEST DcComTest;
    HMODULE Com;
    RECT Client;

    DcPrint("dcwin32: %lu KB free before dccom (COM)\r\n", DcFreeKb());
    Com = LoadLibraryW(L"dccom.dll");
    if (!Com)
    {
        DcPrint("dcwin32: cannot load dccom.dll, error %lu\r\n", GetLastError());
        return;
    }
    DcPrint("dcwin32: dccom.dll and the COM DLLs loaded, %lu KB free\r\n", DcFreeKb());
    DcComTest = (PDC_ATL_TEST)GetProcAddress(Com, "DcComTest");
    if (!DcComTest)
    {
        DcPrint("dcwin32: dccom.dll has no DcComTest\r\n");
        return;
    }

    GetClientRect(Window, &Client);
    if (!DcComTest(Window, Client.right / 2 + 8, Client.bottom * 2 / 6 + 4,
                   Client.right - 8, Client.bottom * 3 / 6 - 4))
        DcPrint("dcwin32: DcComTest reported failures\r\n");
    DcPrint("dcwin32: dccom done, %lu KB free\r\n", DcFreeKb());
}

/*
 * The shell (dcshell.dll: shlwapi, shcore, kernelbase_ros): DcShellTest
 * shows its results in a list box beside the list view of the common
 * controls, the summary first
 */
static
VOID
DcTestShell(
    _In_ HWND Window)
{
    PDC_ATL_TEST DcShellTest;
    HMODULE Shell;
    HWND List;
    RECT Client, ListRect;

    DcPrint("dcwin32: %lu KB free before dcshell (shlwapi)\r\n", DcFreeKb());
    Shell = LoadLibraryW(L"dcshell.dll");
    if (!Shell)
    {
        DcPrint("dcwin32: cannot load dcshell.dll, error %lu\r\n", GetLastError());
        return;
    }
    DcPrint("dcwin32: dcshell.dll and the shell DLLs loaded, %lu KB free\r\n", DcFreeKb());
    DcShellTest = (PDC_ATL_TEST)GetProcAddress(Shell, "DcShellTest");
    if (!DcShellTest)
    {
        DcPrint("dcwin32: dcshell.dll has no DcShellTest\r\n");
        return;
    }

    /* Beside the list view of DcTestCommonControls (control 4) */
    GetClientRect(Window, &Client);
    ListRect.top = Client.bottom * 3 / 6 + 36;
    ListRect.bottom = Client.bottom - 36;
    List = GetDlgItem(Window, 4);
    if (List && GetWindowRect(List, &ListRect))
        MapWindowPoints(NULL, Window, (LPPOINT)&ListRect, 2);
    if (!DcShellTest(Window, Client.right / 2 + 8, ListRect.top, Client.right - 16, ListRect.bottom))
        DcPrint("dcwin32: DcShellTest reported failures\r\n");
    DcPrint("dcwin32: dcshell done, %lu KB free\r\n", DcFreeKb());
}

/* Start the command processor in a console of its own (consrv), in the
   root of the system drive (dccon.exe, the console test program, is still
   on the card) */
static
VOID
DcStartConsole(VOID)
{
    CHAR CommandLine[] = "C:\\ReactOS\\System32\\cmd.exe";
    STARTUPINFOA StartupInfo;
    PROCESS_INFORMATION ProcessInfo;

    /* The interactive desktop, as winlogon passes it on: without a desktop
       name the console would get a non-interactive (service) window
       station, where consrv keeps the console window hidden */
    CHAR Desktop[] = "WinSta0\\Default";

    DcPrint("dcwin32: %lu KB free before the console\r\n", DcFreeKb());
    ZeroMemory(&StartupInfo, sizeof(StartupInfo));
    StartupInfo.cb = sizeof(StartupInfo);
    StartupInfo.lpDesktop = Desktop;
    if (!CreateProcessA(NULL, CommandLine, NULL, NULL, FALSE, CREATE_NEW_CONSOLE,
                        NULL, "C:\\", &StartupInfo, &ProcessInfo))
    {
        DcPrint("dcwin32: cannot start cmd.exe, error %lu\r\n", GetLastError());
        return;
    }
    DcPrint("dcwin32: started cmd.exe, process %lu\r\n", ProcessInfo.dwProcessId);
    CloseHandle(ProcessInfo.hThread);
    CloseHandle(ProcessInfo.hProcess);
}

/*
 * The shell. dcwin32 stands in for winlogon and userinit: there is no
 * logon and no profile service, so the user is LocalSystem with the
 * Default profile, as on the LiveCD (the ProfileList values of
 * livecd.inf; userenv_sh4.c answers from the same values).
 */
static
VOID
DcSetProfileEnvironment(VOID)
{
    static const struct
    {
        PCWSTR Name;
        PCWSTR Value;
    } Variables[] =
    {
        { L"USERPROFILE",     L"%SystemDrive%\\Users\\Default" },
        { L"ALLUSERSPROFILE", L"%SystemDrive%\\ProgramData" },
        { L"ProgramData",     L"%SystemDrive%\\ProgramData" },
        { L"PUBLIC",          L"%SystemDrive%\\Users\\Public" },
        { L"APPDATA",         L"%SystemDrive%\\Users\\Default\\AppData\\Roaming" },
        { L"LOCALAPPDATA",    L"%SystemDrive%\\Users\\Default\\AppData\\Local" },
        { L"HOMEDRIVE",       L"%SystemDrive%" },
        { L"HOMEPATH",        L"\\Users\\Default" },
        { L"USERNAME",        L"SYSTEM" },
        { L"USERDOMAIN",      L"NT AUTHORITY" },
    };
    WCHAR Drive[MAX_PATH];
    WCHAR Value[MAX_PATH];
    ULONG Index;

    /* The drive of the system directory (smss sets no SystemDrive) */
    if (!GetEnvironmentVariableW(L"SystemDrive", Drive, ARRAYSIZE(Drive)))
    {
        if (GetWindowsDirectoryW(Drive, ARRAYSIZE(Drive)) < 2)
            lstrcpyW(Drive, L"C:\\");
        Drive[2] = L'\0';
        SetEnvironmentVariableW(L"SystemDrive", Drive);
    }

    for (Index = 0; Index < ARRAYSIZE(Variables); Index++)
    {
        if (ExpandEnvironmentStringsW(Variables[Index].Value, Value, ARRAYSIZE(Value)))
            SetEnvironmentVariableW(Variables[Index].Name, Value);
    }
    if (GetEnvironmentVariableW(L"USERPROFILE", Value, ARRAYSIZE(Value)))
        DcPrint("dcwin32: profile %S\r\n", Value);
}

typedef HRESULT (WINAPI *PDC_CO_INITIALIZE)(LPVOID);
typedef HRESULT (WINAPI *PDC_DLL_REGISTER_SERVER)(VOID);

/* The shell DLLs whose COM classes the shell needs registered;
   windowscodecs, whose decoder and encoder lists live in the registry;
   the shell extensions (the Fonts folder, ZIP folders); ole32 and
   oleaut32, whose classes and interface proxies setup registers first
   (syssetup, RegisterDlls), for COM between processes */
static const PCSTR DcShellDlls[] = { "shell32.dll", "shdocvw.dll" /* 1 */, "browseui.dll",
                                     "windowscodecs.dll", "fontext.dll", "zipfldr.dll",
                                     "ole32.dll", "oleaut32.dll", "netshell.dll",
                                     "netcfgx.dll",
                                     /* the Windows Script Host */
                                     "jscript.dll", "vbscript.dll", "scrrun.dll",
                                     "wshom.ocx" };

/* Where dcwin32 notes what the registration was made from */
#define DC_PORT_KEY             "SOFTWARE\\ReactOS-DC"
#define DC_SHELL_STAMP_VALUE    "ShellRegistration"

/* A file's time for a stamp, as the FAT directory keeps it (local time):
   NT reports it converted with the current time zone, so that choosing
   another zone would make every file look new (and redo the network
   registry, the shell registration and the shortcuts in one boot) */
static
VOID
DcStampFileTime(
    _Inout_ FILETIME *Time)
{
    FILETIME Local;

    if (FileTimeToLocalFileTime(Time, &Local))
        *Time = Local;
}

/* The size and time of each shell DLL: a new build of one of them is
   registered again */
static
VOID
DcShellStamp(
    _Out_writes_(Size) PCHAR Stamp,
    _In_ ULONG Size)
{
    WIN32_FILE_ATTRIBUTE_DATA Data;
    CHAR Path[MAX_PATH + 16];
    ULONG Index, Length = 0;
    UINT Directory;
    int Written;

    Stamp[0] = ANSI_NULL;
    Directory = GetSystemDirectoryA(Path, MAX_PATH);
    if (!Directory || Directory >= MAX_PATH)
        return;
    for (Index = 0; Index < ARRAYSIZE(DcShellDlls); Index++)
    {
        ZeroMemory(&Data, sizeof(Data));
        _snprintf(Path + Directory, sizeof(Path) - Directory, "\\%s", DcShellDlls[Index]);
        GetFileAttributesExA(Path, GetFileExInfoStandard, &Data);
        DcStampFileTime(&Data.ftLastWriteTime);
        Written = _snprintf(Stamp + Length, Size - Length, "%s %lu %08lx%08lx;",
                            DcShellDlls[Index], Data.nFileSizeLow,
                            Data.ftLastWriteTime.dwHighDateTime,
                            Data.ftLastWriteTime.dwLowDateTime);
        if (Written < 0 || (ULONG)Written >= Size - Length)
        {
            Stamp[Size - 1] = ANSI_NULL;
            return;
        }
        Length += Written;
    }
}

static
BOOL
DcStampMatches(
    _In_ PCSTR ValueName,
    _In_ PCSTR Stamp)
{
    CHAR Value[1024];
    DWORD Type, Size = sizeof(Value) - 1;
    HKEY Key;
    LONG Error;

    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, DC_PORT_KEY, 0, KEY_QUERY_VALUE, &Key) != ERROR_SUCCESS)
        return FALSE;
    Error = RegQueryValueExA(Key, ValueName, NULL, &Type, (LPBYTE)Value, &Size);
    RegCloseKey(Key);
    if (Error != ERROR_SUCCESS || Type != REG_SZ)
        return FALSE;
    Value[Size] = ANSI_NULL;
    return (lstrcmpA(Value, Stamp) == 0);
}

static
VOID
DcSaveStamp(
    _In_ PCSTR ValueName,
    _In_ PCSTR Stamp)
{
    HKEY Key;
    LONG Error;

    Error = RegCreateKeyExA(HKEY_LOCAL_MACHINE, DC_PORT_KEY, 0, NULL, 0, KEY_SET_VALUE,
                            NULL, &Key, NULL);
    if (Error == ERROR_SUCCESS)
    {
        Error = RegSetValueExA(Key, ValueName, 0, REG_SZ, (const BYTE *)Stamp,
                               lstrlenA(Stamp) + 1);
        RegCloseKey(Key);
    }
    if (Error != ERROR_SUCCESS)
        DcPrint("dcwin32: cannot note %s, error %ld\r\n", ValueName, Error);

    /* To the card now rather than at the next lazy flush (HKLM: all the
       hives; nothing is written when the registry is volatile) */
    Error = RegFlushKey(HKEY_LOCAL_MACHINE);
    DcPrint("dcwin32: registry flushed, error %ld\r\n", Error);
}

/*
 * The "register" child: the COM classes of the shell DLLs, which the
 * LiveCD registers on its first boot (syssetup, RegisterDlls). In a
 * process of its own, which gives back what loading the DLLs takes; its
 * exit code is the number of DLLs that failed.
 */
static
ULONG
DcRegisterServers(VOID)
{
    PDC_CO_INITIALIZE CoInitializeProc = NULL;
    PDC_DLL_REGISTER_SERVER Register;
    HMODULE Ole32, Module;
    DWORD Start;
    HRESULT Result;
    ULONG Index, Failed = 0;

    Ole32 = LoadLibraryW(L"ole32.dll");
    if (Ole32)
        CoInitializeProc = (PDC_CO_INITIALIZE)GetProcAddress(Ole32, "CoInitialize");
    if (CoInitializeProc)
        CoInitializeProc(NULL);

    for (Index = 0; Index < ARRAYSIZE(DcShellDlls); Index++)
    {
        Start = GetTickCount();
        Module = LoadLibraryA(DcShellDlls[Index]);
        if (!Module)
        {
            DcPrint("dcwin32: cannot load %s, error %lu\r\n", DcShellDlls[Index], GetLastError());
            Failed++;
            continue;
        }
        Register = (PDC_DLL_REGISTER_SERVER)GetProcAddress(Module, "DllRegisterServer");
        Result = Register ? Register() : E_NOTIMPL;
        DcPrint("dcwin32: %s DllRegisterServer 0x%08lx, %lu ms, %lu KB free\r\n",
                DcShellDlls[Index], (ULONG)Result, GetTickCount() - Start, DcFreeKb());
        /* shdocvw registers its own classes, then the Wine ones through
           atl100's registrar; without atl100.dll on the card that gives
           E_NOINTERFACE, and the shell still works (windowscodecs does
           not: its codec lists come after the registrar) */
        if (FAILED(Result) &&
            !(Index == 1 && Result == E_NOINTERFACE))
        {
            Failed++;
        }
    }
    return Failed;
}

/* Start a program on the interactive desktop; wait for it when Wait is
   not 0 (milliseconds), and return its exit code then; or hand back the
   process */
static
BOOL
DcRun(
    _In_ PCWSTR CommandLine,
    _In_ DWORD Wait,
    _Out_opt_ PDWORD ExitCode,
    _Out_opt_ PHANDLE Process)
{
    WCHAR Line[MAX_PATH + 32];
    WCHAR Desktop[] = L"WinSta0\\Default";
    STARTUPINFOW StartupInfo;
    PROCESS_INFORMATION ProcessInfo;
    BOOL Result = TRUE;

    lstrcpynW(Line, CommandLine, ARRAYSIZE(Line));
    ZeroMemory(&StartupInfo, sizeof(StartupInfo));
    StartupInfo.cb = sizeof(StartupInfo);
    StartupInfo.lpDesktop = Desktop;
    if (!CreateProcessW(NULL, Line, NULL, NULL, FALSE, 0, NULL, NULL,
                        &StartupInfo, &ProcessInfo))
    {
        DcPrint("dcwin32: cannot start \"%S\", error %lu\r\n", CommandLine, GetLastError());
        return FALSE;
    }
    DcPrint("dcwin32: started \"%S\", process %lu\r\n", CommandLine, ProcessInfo.dwProcessId);
    if (Wait)
    {
        if (WaitForSingleObject(ProcessInfo.hProcess, Wait) != WAIT_OBJECT_0)
        {
            DcPrint("dcwin32: \"%S\" still running after %lu ms\r\n", CommandLine, Wait);
            Result = FALSE;
        }
        else if (ExitCode)
        {
            GetExitCodeProcess(ProcessInfo.hProcess, ExitCode);
        }
    }
    CloseHandle(ProcessInfo.hThread);
    if (Process)
        *Process = ProcessInfo.hProcess;
    else
        CloseHandle(ProcessInfo.hProcess);
    return Result;
}

/* The shell's COM classes: registered once, and again for new shell DLLs
   (or on each boot, when the registry is volatile) */
static
VOID
DcRegisterShell(VOID)
{
    CHAR Stamp[1024];
    WCHAR Line[MAX_PATH + 16];
    DWORD Start, Failed = (DWORD)-1;

    DcShellStamp(Stamp, sizeof(Stamp));
    if (DcStampMatches(DC_SHELL_STAMP_VALUE, Stamp))
    {
        DcPrint("dcwin32: shell already registered\r\n");
        return;
    }

    /* Not GetModuleFileName: smss starts dcwin32 with an NT path (\??\C:\...),
       which CreateProcess does not take */
    Start = GetTickCount();
    if (GetSystemDirectoryW(Line, MAX_PATH))
    {
        lstrcatW(Line, L"\\dcwin32.exe register");
        if (!DcRun(Line, 300000, &Failed, NULL))
            Failed = (DWORD)-1;
    }
    DcPrint("dcwin32: shell registration took %lu ms, %lu KB free, %ld failed\r\n",
            GetTickCount() - Start, DcFreeKb(), (LONG)Failed);
    if (Failed == 0)
        DcSaveStamp(DC_SHELL_STAMP_VALUE, Stamp);
}

/*
 * Start menu, desktop and Quick Launch shortcuts, which the first boot of
 * an installed system makes (syssetup, CreateShortcuts) from the
 * [ShortcutFolders] of \SystemRoot\inf\shortcuts.inf: the same file and
 * the same steps, in the "shortcuts" child (setupapi, ole32 and shell32
 * are loaded there only). Programs not built yet get no shortcut; a
 * program the card keeps in System32 rather than in \SystemRoot
 * (explorer, regedit) is found there. The shortcuts are made again when
 * shortcuts.inf changes or the number of programs does (new programs on
 * the card), and never on a plain boot, which writes nothing.
 */
#define DC_SHORTCUTS_STAMP_VALUE "Shortcuts"

typedef HINF (WINAPI *PDC_SETUP_OPEN_INF_FILE)(PCWSTR, PCWSTR, DWORD, PUINT);
typedef BOOL (WINAPI *PDC_SETUP_FIND_FIRST_LINE)(HINF, PCWSTR, PCWSTR, PINFCONTEXT);
typedef BOOL (WINAPI *PDC_SETUP_FIND_NEXT_LINE)(PINFCONTEXT, PINFCONTEXT);
typedef DWORD (WINAPI *PDC_SETUP_GET_FIELD_COUNT)(PINFCONTEXT);
typedef BOOL (WINAPI *PDC_SETUP_GET_STRING_FIELD)(PINFCONTEXT, DWORD, PWSTR, DWORD, PDWORD);
typedef BOOL (WINAPI *PDC_SETUP_GET_INT_FIELD)(PINFCONTEXT, DWORD, PINT);
typedef VOID (WINAPI *PDC_SETUP_CLOSE_INF_FILE)(HINF);
typedef HRESULT (WINAPI *PDC_SH_GET_FOLDER_PATH_AND_SUB_DIR)(HWND, int, HANDLE, DWORD, PCWSTR, PWSTR);
typedef HRESULT (WINAPI *PDC_CO_CREATE_INSTANCE)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID *);

/* dcwin32 links no uuid library */
static const CLSID DcClsidShellLink =
    { 0x00021401, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const IID DcIidShellLinkW =
    { 0x000214f9, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const IID DcIidPersistFile =
    { 0x0000010b, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };

typedef struct _DC_SHORTCUTS
{
    PDC_SETUP_FIND_FIRST_LINE FindFirstLine;
    PDC_SETUP_FIND_NEXT_LINE FindNextLine;
    PDC_SETUP_GET_FIELD_COUNT GetFieldCount;
    PDC_SETUP_GET_STRING_FIELD GetStringField;
    PDC_SETUP_GET_INT_FIELD GetIntField;
    PDC_SH_GET_FOLDER_PATH_AND_SUB_DIR GetFolderPath;
    PDC_CO_CREATE_INSTANCE CoCreateInstance;
    ULONG Made;
    ULONG Skipped;
    ULONG Failed;
} DC_SHORTCUTS, *PDC_SHORTCUTS;

/* The size and time of shortcuts.inf and the number of programs */
static
VOID
DcShortcutsStamp(
    _Out_writes_(Size) PCHAR Stamp,
    _In_ ULONG Size)
{
    /* The folders of the programs the shortcuts may name, in \SystemRoot
       (System32 apart): the stage 8 applications have folders of their
       own, copied to the card apart from System32 */
    static const PCWSTR Folders[] = { L"", NULL, L"\\Puzzles", L"\\WinBoard" };
    WIN32_FILE_ATTRIBUTE_DATA Data;
    WIN32_FIND_DATAW Find;
    WCHAR Path[MAX_PATH + 16];
    HANDLE Search;
    ULONG Programs = 0, Pass;
    UINT Length;

    Stamp[0] = ANSI_NULL;
    ZeroMemory(&Data, sizeof(Data));
    Length = GetWindowsDirectoryW(Path, MAX_PATH);
    if (!Length || Length >= MAX_PATH)
        return;
    lstrcpyW(Path + Length, L"\\inf\\shortcuts.inf");
    GetFileAttributesExW(Path, GetFileExInfoStandard, &Data);
    DcStampFileTime(&Data.ftLastWriteTime);

    for (Pass = 0; Pass < ARRAYSIZE(Folders); Pass++)
    {
        Length = Folders[Pass] ? GetWindowsDirectoryW(Path, MAX_PATH) : GetSystemDirectoryW(Path, MAX_PATH);
        if (!Length || Length >= MAX_PATH)
            continue;
        if (Folders[Pass])
        {
            lstrcpyW(Path + Length, Folders[Pass]);
            Length += lstrlenW(Folders[Pass]);
        }
        lstrcpyW(Path + Length, L"\\*.exe");
        Search = FindFirstFileW(Path, &Find);
        if (Search == INVALID_HANDLE_VALUE)
            continue;
        do
            Programs++;
        while (FindNextFileW(Search, &Find));
        FindClose(Search);
    }

    _snprintf(Stamp, Size, "shortcuts.inf %lu %08lx%08lx; %lu programs",
              Data.nFileSizeLow, Data.ftLastWriteTime.dwHighDateTime,
              Data.ftLastWriteTime.dwLowDateTime, Programs);
    Stamp[Size - 1] = ANSI_NULL;
}

/* The program of a shortcut, expanded: where shortcuts.inf says, or in
   System32 under the same name */
static
BOOL
DcShortcutTarget(
    _In_ PCWSTR Command,
    _Out_writes_(MAX_PATH) PWSTR Target)
{
    WCHAR Expanded[MAX_PATH];
    PCWSTR Name, Scan;
    UINT Length;

    if (!ExpandEnvironmentStringsW(Command, Expanded, ARRAYSIZE(Expanded)))
        return FALSE;
    if (GetFileAttributesW(Expanded) != INVALID_FILE_ATTRIBUTES)
    {
        lstrcpynW(Target, Expanded, MAX_PATH);
        return TRUE;
    }

    for (Name = Scan = Expanded; *Scan; Scan++)
    {
        if (*Scan == L'\\')
            Name = Scan + 1;
    }
    Length = GetSystemDirectoryW(Target, MAX_PATH);
    if (!Length || Length + 1 + lstrlenW(Name) >= MAX_PATH)
        return FALSE;
    Target[Length] = L'\\';
    lstrcpyW(Target + Length + 1, Name);
    return (GetFileAttributesW(Target) != INVALID_FILE_ATTRIBUTES);
}

static
HRESULT
DcCreateShellLink(
    _In_ PDC_SHORTCUTS Shortcuts,
    _In_ PCWSTR LinkPath,
    _In_ PCWSTR Target,
    _In_ PCWSTR Arguments,
    _In_ PCWSTR WorkingDirectory,
    _In_ INT IconIndex,
    _In_ PCWSTR Description)
{
    IShellLinkW *Link;
    IPersistFile *File;
    HRESULT Result;

    Result = Shortcuts->CoCreateInstance(&DcClsidShellLink, NULL, CLSCTX_INPROC_SERVER,
                                         &DcIidShellLinkW, (LPVOID *)&Link);
    if (FAILED(Result))
        return Result;

    IShellLinkW_SetPath(Link, Target);
    if (Arguments[0])
        IShellLinkW_SetArguments(Link, Arguments);
    if (WorkingDirectory[0])
        IShellLinkW_SetWorkingDirectory(Link, WorkingDirectory);
    if (IconIndex != -1)
        IShellLinkW_SetIconLocation(Link, Target, IconIndex);
    if (Description[0])
        IShellLinkW_SetDescription(Link, Description);

    Result = IShellLinkW_QueryInterface(Link, &DcIidPersistFile, (LPVOID *)&File);
    if (SUCCEEDED(Result))
    {
        Result = IPersistFile_Save(File, LinkPath, TRUE);
        IPersistFile_Release(File);
    }
    IShellLinkW_Release(Link);
    return Result;
}

/* One section of shortcuts.inf: Command, Name, Description[, Icon
   [, Directory[, Arguments]]]. The folder is made with its first
   shortcut, so no empty folder shows in the Start menu. */
static
VOID
DcShortcutsFromSection(
    _In_ PDC_SHORTCUTS Shortcuts,
    _In_ HINF Inf,
    _In_ PCWSTR Section,
    _In_ INT Csidl,
    _In_ PCWSTR SubFolder)
{
    INFCONTEXT Context;
    WCHAR Command[MAX_PATH], Name[MAX_PATH], Description[MAX_PATH];
    WCHAR Directory[MAX_PATH], Arguments[MAX_PATH], Expanded[MAX_PATH];
    WCHAR Target[MAX_PATH], Folder[MAX_PATH], Link[MAX_PATH];
    DWORD Fields;
    INT Icon;
    UINT Length;
    PWSTR Scan, Last;
    HRESULT Result;
    BOOL HaveFolder = FALSE;

    if (!Shortcuts->FindFirstLine(Inf, Section, NULL, &Context))
        return;
    do
    {
        Fields = Shortcuts->GetFieldCount(&Context);
        if (Fields < 3 ||
            !Shortcuts->GetStringField(&Context, 1, Command, ARRAYSIZE(Command), NULL) ||
            !Shortcuts->GetStringField(&Context, 2, Name, ARRAYSIZE(Name), NULL) ||
            !Shortcuts->GetStringField(&Context, 3, Description, ARRAYSIZE(Description), NULL))
        {
            continue;
        }
        if (Fields < 4 || !Shortcuts->GetIntField(&Context, 4, &Icon))
            Icon = -1;
        if (Fields < 5 || !Shortcuts->GetStringField(&Context, 5, Directory, ARRAYSIZE(Directory), NULL))
            Directory[0] = UNICODE_NULL;
        if (Fields < 6 || !Shortcuts->GetStringField(&Context, 6, Arguments, ARRAYSIZE(Arguments), NULL))
            Arguments[0] = UNICODE_NULL;

        if (!DcShortcutTarget(Command, Target))
        {
            Shortcuts->Skipped++;
            continue;
        }

        if (!HaveFolder)
        {
            Result = Shortcuts->GetFolderPath(NULL, Csidl | CSIDL_FLAG_CREATE, NULL,
                                              SHGFP_TYPE_CURRENT,
                                              SubFolder[0] ? SubFolder : NULL, Folder);
            if (FAILED(Result))
            {
                DWORD Error = 0;

                /* shell32 does not say why: try it here, for the error */
                if (SUCCEEDED(Shortcuts->GetFolderPath(NULL, Csidl | CSIDL_FLAG_DONT_VERIFY, NULL,
                                                       SHGFP_TYPE_CURRENT,
                                                       SubFolder[0] ? SubFolder : NULL, Folder)))
                {
                    if (CreateDirectoryW(Folder, NULL))
                        Result = S_OK;
                    else
                        Error = GetLastError();
                    DcPrint("dcwin32: shell32 could not make \"%S\", CreateDirectory %s, error %lu\r\n",
                            Folder, SUCCEEDED(Result) ? "could" : "could not", Error);
                }
            }
            if (FAILED(Result))
            {
                DcPrint("dcwin32: no folder %d \\%S for [%S], 0x%08lx\r\n",
                        Csidl, SubFolder, Section, (ULONG)Result);
                Shortcuts->Failed++;
                return;
            }
            HaveFolder = TRUE;
        }

        /* The working directory: the one given, or the program's (as
           syssetup) */
        if (Directory[0])
        {
            if (!ExpandEnvironmentStringsW(Directory, Expanded, ARRAYSIZE(Expanded)))
                lstrcpyW(Expanded, Directory);
        }
        else
        {
            lstrcpyW(Expanded, Target);
            Last = NULL;
            for (Scan = Expanded; *Scan; Scan++)
            {
                if (*Scan == L'\\')
                    Last = Scan;
            }
            if (Last)
                *(Last == Expanded + 2 ? Last + 1 : Last) = UNICODE_NULL;
        }

        Length = lstrlenW(Folder);
        if (Length + 1 + lstrlenW(Name) + 4 >= MAX_PATH)
        {
            Shortcuts->Failed++;
            continue;
        }
        lstrcpyW(Link, Folder);
        if (Length && Link[Length - 1] != L'\\')
            Link[Length++] = L'\\';
        lstrcpyW(Link + Length, Name);
        lstrcatW(Link, L".lnk");

        Result = DcCreateShellLink(Shortcuts, Link, Target, Arguments, Expanded, Icon, Description);
        if (SUCCEEDED(Result))
        {
            Shortcuts->Made++;
        }
        else
        {
            DcPrint("dcwin32: cannot make %S, 0x%08lx\r\n", Link, (ULONG)Result);
            Shortcuts->Failed++;
        }
    } while (Shortcuts->FindNextLine(&Context, &Context));
}

/* The "shortcuts" child; its exit code is the number of failures */
static
ULONG
DcCreateShortcuts(VOID)
{
    PDC_SETUP_OPEN_INF_FILE OpenInfFile;
    PDC_SETUP_CLOSE_INF_FILE CloseInfFile;
    PDC_CO_INITIALIZE CoInitializeProc;
    DC_SHORTCUTS Shortcuts;
    HMODULE Ole32, SetupApi, Shell32;
    INFCONTEXT Context;
    WCHAR Section[MAX_PATH], SubFolder[MAX_PATH];
    INT Csidl;
    HINF Inf;
    DWORD Start = GetTickCount();

    ZeroMemory(&Shortcuts, sizeof(Shortcuts));
    Ole32 = LoadLibraryW(L"ole32.dll");
    SetupApi = LoadLibraryW(L"setupapi.dll");
    Shell32 = LoadLibraryW(L"shell32.dll");
    if (!Ole32 || !SetupApi || !Shell32)
    {
        DcPrint("dcwin32: shortcuts: cannot load ole32, setupapi or shell32, error %lu\r\n",
                GetLastError());
        return 1;
    }
    CoInitializeProc = (PDC_CO_INITIALIZE)GetProcAddress(Ole32, "CoInitialize");
    Shortcuts.CoCreateInstance = (PDC_CO_CREATE_INSTANCE)GetProcAddress(Ole32, "CoCreateInstance");
    OpenInfFile = (PDC_SETUP_OPEN_INF_FILE)GetProcAddress(SetupApi, "SetupOpenInfFileW");
    CloseInfFile = (PDC_SETUP_CLOSE_INF_FILE)GetProcAddress(SetupApi, "SetupCloseInfFile");
    Shortcuts.FindFirstLine = (PDC_SETUP_FIND_FIRST_LINE)GetProcAddress(SetupApi, "SetupFindFirstLineW");
    Shortcuts.FindNextLine = (PDC_SETUP_FIND_NEXT_LINE)GetProcAddress(SetupApi, "SetupFindNextLine");
    Shortcuts.GetFieldCount = (PDC_SETUP_GET_FIELD_COUNT)GetProcAddress(SetupApi, "SetupGetFieldCount");
    Shortcuts.GetStringField = (PDC_SETUP_GET_STRING_FIELD)GetProcAddress(SetupApi, "SetupGetStringFieldW");
    Shortcuts.GetIntField = (PDC_SETUP_GET_INT_FIELD)GetProcAddress(SetupApi, "SetupGetIntField");
    Shortcuts.GetFolderPath = (PDC_SH_GET_FOLDER_PATH_AND_SUB_DIR)GetProcAddress(Shell32, "SHGetFolderPathAndSubDirW");
    if (!CoInitializeProc || !Shortcuts.CoCreateInstance || !OpenInfFile || !CloseInfFile ||
        !Shortcuts.FindFirstLine || !Shortcuts.FindNextLine || !Shortcuts.GetFieldCount ||
        !Shortcuts.GetStringField || !Shortcuts.GetIntField || !Shortcuts.GetFolderPath)
    {
        DcPrint("dcwin32: shortcuts: a function is missing\r\n");
        return 1;
    }

    /* \SystemRoot\inf, as syssetup */
    Inf = OpenInfFile(L"shortcuts.inf", NULL, INF_STYLE_WIN4, NULL);
    if (Inf == INVALID_HANDLE_VALUE)
    {
        DcPrint("dcwin32: shortcuts: cannot open shortcuts.inf, error %lu\r\n", GetLastError());
        return 1;
    }

    CoInitializeProc(NULL);
    if (Shortcuts.FindFirstLine(Inf, L"ShortcutFolders", NULL, &Context))
    {
        do
        {
            if (Shortcuts.GetFieldCount(&Context) < 2 ||
                !Shortcuts.GetStringField(&Context, 0, Section, ARRAYSIZE(Section), NULL) ||
                !Shortcuts.GetIntField(&Context, 1, &Csidl) ||
                !Shortcuts.GetStringField(&Context, 2, SubFolder, ARRAYSIZE(SubFolder), NULL))
            {
                continue;
            }
            DcShortcutsFromSection(&Shortcuts, Inf, Section, Csidl, SubFolder);
        } while (Shortcuts.FindNextLine(&Context, &Context));
    }
    CloseInfFile(Inf);

    DcPrint("dcwin32: %lu shortcuts made, %lu skipped (programs not built), %lu failed, "
            "%lu ms\r\n", Shortcuts.Made, Shortcuts.Skipped, Shortcuts.Failed,
            GetTickCount() - Start);
    return Shortcuts.Failed;
}

/*
 * The user's temporary folders (TEMP and TMP, AppData\Local\Temp). userenv
 * makes that folder only when it builds a profile from its whole folder
 * list; the profiles here start with a few folders, and shell32 makes the
 * shell folders on demand but not this one. Programs that write a
 * temporary file there failed: Doom's music, the MIDI file it converts
 * each song into, was never heard.
 */
static
VOID
DcMakeTempFolders(VOID)
{
    static const PCWSTR Names[] = { L"TEMP", L"TMP" };
    WCHAR Path[MAX_PATH];
    WCHAR Saved;
    DWORD Length;
    ULONG Index;
    PWSTR Scan;

    for (Index = 0; Index < ARRAYSIZE(Names); Index++)
    {
        Length = GetEnvironmentVariableW(Names[Index], Path, MAX_PATH);
        if (Length < 4 || Length >= MAX_PATH || Path[1] != L':' || Path[2] != L'\\')
            continue;
        if (GetFileAttributesW(Path) != INVALID_FILE_ATTRIBUTES)
            continue;

        /* Each level after the drive's root */
        for (Scan = Path + 3; ; Scan++)
        {
            if (*Scan != L'\\' && *Scan != UNICODE_NULL)
                continue;
            Saved = *Scan;
            *Scan = UNICODE_NULL;
            CreateDirectoryW(Path, NULL);
            *Scan = Saved;
            if (Saved == UNICODE_NULL)
                break;
        }
        DcPrint("dcwin32: %S folder %S %s\r\n", Names[Index], Path,
                GetFileAttributesW(Path) != INVALID_FILE_ATTRIBUTES ? "made" : "could not be made");
    }
}

static
VOID
DcMakeShortcuts(VOID)
{
    CHAR Stamp[256];
    WCHAR Line[MAX_PATH + 16];
    DWORD Failed = (DWORD)-1;

    DcShortcutsStamp(Stamp, sizeof(Stamp));
    if (DcStampMatches(DC_SHORTCUTS_STAMP_VALUE, Stamp))
    {
        DcPrint("dcwin32: shortcuts already made\r\n");
        return;
    }
    if (GetSystemDirectoryW(Line, MAX_PATH))
    {
        lstrcatW(Line, L"\\dcwin32.exe shortcuts");
        if (!DcRun(Line, 300000, &Failed, NULL))
            Failed = (DWORD)-1;
    }
    if (Failed == 0)
        DcSaveStamp(DC_SHORTCUTS_STAMP_VALUE, Stamp);
}

/*
 * The user's settings, as userinit's SetUserSettings applies them at logon
 * on a PC: the per-user system parameters (mouse, keyboard, metrics), the
 * system colors and the wallpaper of HKCU. win32k reads the parameters at
 * its start but neither the colors nor the wallpaper, so without this a
 * background or colors chosen in Display Properties were gone at the next
 * boot.
 */
BOOL WINAPI UpdatePerUserSystemParameters(DWORD dwReserved, BOOL bEnable);

static const WCHAR DcColorNames[][24] = {
    L"Scrollbar", L"Background", L"ActiveTitle", L"InactiveTitle", L"Menu", L"Window",
    L"WindowFrame", L"MenuText", L"WindowText", L"TitleText", L"ActiveBorder",
    L"InactiveBorder", L"AppWorkSpace", L"Hilight", L"HilightText", L"ButtonFace",
    L"ButtonShadow", L"GrayText", L"ButtonText", L"InactiveTitleText", L"ButtonHilight",
    L"ButtonDkShadow", L"ButtonLight", L"InfoText", L"InfoWindow", L"ButtonAlternateFace",
    L"HotTrackingColor", L"GradientActiveTitle", L"GradientInactiveTitle", L"MenuHilight",
    L"MenuBar"
};  /* COLOR_SCROLLBAR (0) to COLOR_MENUBAR (30), as userinit */

/* "R G B" in decimal, as the Colors key holds them */
static
COLORREF
DcParseColor(
    _In_ PCWSTR Text)
{
    BYTE Rgb[3] = { 0, 0, 0 };
    ULONG Index;

    for (Index = 0; Index < 3; Index++)
    {
        ULONG Value = 0;

        while (*Text == L' ')
            Text++;
        while (*Text >= L'0' && *Text <= L'9')
            Value = Value * 10 + (*Text++ - L'0');
        Rgb[Index] = (BYTE)Value;
    }
    return RGB(Rgb[0], Rgb[1], Rgb[2]);
}

static
VOID
DcSetUserSettings(VOID)
{
    WCHAR Text[MAX_PATH + 1], Wallpaper[MAX_PATH + 1];
    DWORD Type, Size;
    ULONG Colors = 0;
    HKEY Key;
    INT Index;

    UpdatePerUserSystemParameters(1, TRUE);

    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Control Panel\\Colors", 0, KEY_QUERY_VALUE,
                      &Key) == ERROR_SUCCESS)
    {
        for (Index = 0; Index < (INT)ARRAYSIZE(DcColorNames); Index++)
        {
            COLORREF Color;

            Size = sizeof(Text) - sizeof(WCHAR);
            if (RegQueryValueExW(Key, DcColorNames[Index], NULL, &Type, (LPBYTE)Text,
                                 &Size) != ERROR_SUCCESS || Type != REG_SZ)
                continue;
            Text[Size / sizeof(WCHAR)] = UNICODE_NULL;
            Color = DcParseColor(Text);
            SetSysColors(1, &Index, &Color);
            Colors++;
        }
        RegCloseKey(Key);
    }

    Wallpaper[0] = UNICODE_NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Control Panel\\Desktop", 0, KEY_QUERY_VALUE,
                      &Key) == ERROR_SUCCESS)
    {
        Size = sizeof(Text) - sizeof(WCHAR);
        if (RegQueryValueExW(Key, L"Wallpaper", NULL, &Type, (LPBYTE)Text,
                             &Size) == ERROR_SUCCESS && (Type == REG_SZ || Type == REG_EXPAND_SZ))
        {
            Text[Size / sizeof(WCHAR)] = UNICODE_NULL;
            if (!ExpandEnvironmentStringsW(Text, Wallpaper, ARRAYSIZE(Wallpaper)))
                Wallpaper[0] = UNICODE_NULL;
        }
        RegCloseKey(Key);
    }

    /* An empty name removes the wallpaper, as userinit does without one */
    SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, Wallpaper, SPIF_SENDCHANGE);
    DcPrint("dcwin32: user settings applied, %lu colors, wallpaper \"%ls\", %lu KB free\r\n",
            Colors, Wallpaper, DcFreeKb());
}

/*
 * The service control manager and the local security authority, started
 * as winlogon's StartServicesManager and StartLsass do: services.exe first
 * (it waits for the LSA before it reads its database), then lsass.exe,
 * then the wait for the LSA's RPC server. services.exe starts the
 * auto-start services (rpcss, eventlog). Without services.exe on the card
 * nothing is started; lsass.exe is a critical process (the system stops
 * if it ends), so it is started only with services.exe. The shell waits
 * until the service control manager answers.
 */
#define DC_SERVICES_PATH        L"C:\\ReactOS\\System32\\services.exe"
#define DC_LSASS_PATH           L"C:\\ReactOS\\System32\\lsass.exe"
#define DC_SCM_START_EVENT      L"SvcctrlStartEvent_A3752DX"
#define DC_LSA_ACTIVE_EVENT     L"LSA_RPC_SERVER_ACTIVE"
#define DC_SERVICES_WAIT        120000  /* ms */

static
BOOL
DcStartDetached(
    _In_ PCWSTR Path)
{
    STARTUPINFOW StartupInfo = { sizeof(StartupInfo) };
    PROCESS_INFORMATION ProcessInformation;

    if (!CreateProcessW(Path, NULL, NULL, NULL, FALSE, DETACHED_PROCESS, NULL,
                        L"C:\\ReactOS\\System32", &StartupInfo, &ProcessInformation))
    {
        DcPrint("dcwin32: cannot start %ls, error %lu\r\n", Path, GetLastError());
        return FALSE;
    }
    DcPrint("dcwin32: started %ls, process %lu\r\n", Path, ProcessInformation.dwProcessId);
    CloseHandle(ProcessInformation.hThread);
    CloseHandle(ProcessInformation.hProcess);
    return TRUE;
}

static
VOID
DcStartServices(VOID)
{
    HANDLE LsaEvent, ScmEvent;
    DWORD Start, Wait;

    if (GetFileAttributesW(DC_SERVICES_PATH) == INVALID_FILE_ATTRIBUTES ||
        GetFileAttributesW(DC_LSASS_PATH) == INVALID_FILE_ATTRIBUTES)
    {
        DcPrint("dcwin32: no services.exe or lsass.exe, services not started\r\n");
        return;
    }

    /* Both events are made here, unsignaled, as winlogon and advapi32 do:
       the processes open them and set them when they are ready */
    LsaEvent = CreateEventW(NULL, TRUE, FALSE, DC_LSA_ACTIVE_EVENT);
    ScmEvent = CreateEventW(NULL, TRUE, FALSE, DC_SCM_START_EVENT);

    Start = GetTickCount();
    if (!DcStartDetached(DC_SERVICES_PATH) || !DcStartDetached(DC_LSASS_PATH))
        goto Done;

    Wait = LsaEvent ? WaitForSingleObject(LsaEvent, DC_SERVICES_WAIT) : WAIT_FAILED;
    DcPrint("dcwin32: LSA %s after %lu ms, %lu KB free\r\n",
            Wait == WAIT_OBJECT_0 ? "running" : "not answering", GetTickCount() - Start,
            DcFreeKb());
    Wait = ScmEvent ? WaitForSingleObject(ScmEvent, DC_SERVICES_WAIT) : WAIT_FAILED;
    DcPrint("dcwin32: service control manager %s after %lu ms, %lu KB free\r\n",
            Wait == WAIT_OBJECT_0 ? "running" : "not answering", GetTickCount() - Start,
            DcFreeKb());

Done:
    if (LsaEvent)
        CloseHandle(LsaEvent);
    if (ScmEvent)
        CloseHandle(ScmEvent);
}

/*
 * The named pipe file system (npfs.sys), which COM between apartments and
 * processes and local RPC need. A card registry made before npfs.sys was
 * built has no Npfs service: add it (system start, so later boots load it
 * by themselves), then load the driver now, before the shell; on a boot
 * that loaded it already, NtLoadDriver reports it as loaded.
 */
#define DC_NPFS_SERVICE_KEY     L"SYSTEM\\CurrentControlSet\\Services\\Npfs"

static
VOID
DcLoadNamedPipes(VOID)
{
    UNICODE_STRING Service =
        RTL_CONSTANT_STRING(L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\Npfs");
    static const WCHAR Group[] = L"File System";
    static const WCHAR ImagePath[] = L"system32\\drivers\\npfs.sys";
    DWORD Disposition, Type = SERVICE_FILE_SYSTEM_DRIVER, Start = SERVICE_SYSTEM_START;
    DWORD ErrorControl = SERVICE_ERROR_NORMAL;
    BOOLEAN WasEnabled;
    NTSTATUS Status;
    HKEY Key;
    LONG Error;

    Error = RegCreateKeyExW(HKEY_LOCAL_MACHINE, DC_NPFS_SERVICE_KEY, 0, NULL, 0,
                            KEY_SET_VALUE, NULL, &Key, &Disposition);
    if (Error != ERROR_SUCCESS)
    {
        DcPrint("dcwin32: cannot open the Npfs service key, error %ld\r\n", Error);
        return;
    }
    if (Disposition == REG_CREATED_NEW_KEY)
    {
        RegSetValueExW(Key, L"Type", 0, REG_DWORD, (const BYTE *)&Type, sizeof(Type));
        RegSetValueExW(Key, L"Start", 0, REG_DWORD, (const BYTE *)&Start, sizeof(Start));
        RegSetValueExW(Key, L"ErrorControl", 0, REG_DWORD, (const BYTE *)&ErrorControl,
                       sizeof(ErrorControl));
        RegSetValueExW(Key, L"Group", 0, REG_SZ, (const BYTE *)Group, sizeof(Group));
        RegSetValueExW(Key, L"ImagePath", 0, REG_EXPAND_SZ, (const BYTE *)ImagePath,
                       sizeof(ImagePath));
        Error = RegFlushKey(HKEY_LOCAL_MACHINE);
        DcPrint("dcwin32: Npfs service added, registry flushed, error %ld\r\n", Error);
    }
    RegCloseKey(Key);

    RtlAdjustPrivilege(SE_LOAD_DRIVER_PRIVILEGE, TRUE, FALSE, &WasEnabled);
    Status = NtLoadDriver(&Service);
    if (Status == STATUS_IMAGE_ALREADY_LOADED)
        DcPrint("dcwin32: npfs.sys loaded at boot\r\n");
    else
        DcPrint("dcwin32: npfs.sys loaded now, status 0x%08lx\r\n", (ULONG)Status);
}

/*
 * The CD file system (cdfs.sys), for the disc in the GD-ROM drive. With no
 * file system recognizer on the card, nothing would load it on demand:
 * load it when the drive is there (its service stays demand-start).
 */
#define DC_CDFS_SERVICE_KEY     L"SYSTEM\\CurrentControlSet\\Services\\Cdfs"

static BOOL DcLinkExists(_In_ PCWSTR Name);

static
VOID
DcLoadCdfs(VOID)
{
    UNICODE_STRING Service =
        RTL_CONSTANT_STRING(L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\Cdfs");
    static const WCHAR Group[] = L"File System";
    static const WCHAR ImagePath[] = L"system32\\drivers\\cdfs.sys";
    DWORD Disposition, Type = SERVICE_FILE_SYSTEM_DRIVER, Start = SERVICE_DEMAND_START;
    DWORD ErrorControl = SERVICE_ERROR_NORMAL;
    WCHAR Path[MAX_PATH];
    BOOLEAN WasEnabled;
    NTSTATUS Status;
    HKEY Key;

    if (!DcLinkExists(L"\\Device\\DcGdRom"))
        return;
    if (!GetSystemDirectoryW(Path, MAX_PATH - 32))
        return;
    lstrcatW(Path, L"\\drivers\\cdfs.sys");
    if (GetFileAttributesW(Path) == INVALID_FILE_ATTRIBUTES)
    {
        DcPrint("dcwin32: GD-ROM drive, but no cdfs.sys on the card\r\n");
        return;
    }

    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, DC_CDFS_SERVICE_KEY, 0, NULL, 0, KEY_SET_VALUE,
                        NULL, &Key, &Disposition) != ERROR_SUCCESS)
    {
        DcPrint("dcwin32: cannot open the Cdfs service key\r\n");
        return;
    }
    if (Disposition == REG_CREATED_NEW_KEY)
    {
        RegSetValueExW(Key, L"Type", 0, REG_DWORD, (const BYTE *)&Type, sizeof(Type));
        RegSetValueExW(Key, L"Start", 0, REG_DWORD, (const BYTE *)&Start, sizeof(Start));
        RegSetValueExW(Key, L"ErrorControl", 0, REG_DWORD, (const BYTE *)&ErrorControl,
                       sizeof(ErrorControl));
        RegSetValueExW(Key, L"Group", 0, REG_SZ, (const BYTE *)Group, sizeof(Group));
        RegSetValueExW(Key, L"ImagePath", 0, REG_EXPAND_SZ, (const BYTE *)ImagePath,
                       sizeof(ImagePath));
        DcPrint("dcwin32: Cdfs service added\r\n");
    }
    RegCloseKey(Key);

    RtlAdjustPrivilege(SE_LOAD_DRIVER_PRIVILEGE, TRUE, FALSE, &WasEnabled);
    Status = NtLoadDriver(&Service);
    DcPrint("dcwin32: cdfs.sys loaded, status 0x%08lx\r\n", (ULONG)Status);
}

#define DC_SHELL_PATH           L"C:\\ReactOS\\System32\\explorer.exe"
#define DC_SHELL_QUICK_EXIT     60000   /* ms: an exit this early counts */
#define DC_SHELL_QUICK_EXITS    3       /* in a row: not started again */
#define DC_REPORT_PERIOD        10000   /* ms */

/*
 * The shell, started again when it exits, as before the logon was ported
 * (InSession FALSE: a report on the debug output every 10 seconds, never
 * returns). In a logon session (InSession TRUE) only a crash (an exit code
 * that is an NTSTATUS error) starts it again: at logoff and shut down csrss
 * ends the user's processes with code 0, and an explorer ended from Task
 * Manager stays ended; the function returns when explorer is not started
 * again.
 */
static
VOID
DcKeepShell(
    _In_ BOOL InSession)
{
    HANDLE Shell = NULL;
    DWORD Started = 0, Ran, ExitCode;
    ULONG QuickExits = 0;

    if (DcRun(DC_SHELL_PATH, 0, NULL, &Shell))
        Started = GetTickCount();

    for (;;)
    {
        if (!Shell)
        {
            if (InSession)
                return;
            Sleep(DC_REPORT_PERIOD);
        }
        else if (WaitForSingleObject(Shell, InSession ? INFINITE : DC_REPORT_PERIOD) ==
                 WAIT_OBJECT_0)
        {
            ExitCode = 0;
            GetExitCodeProcess(Shell, &ExitCode);
            CloseHandle(Shell);
            Shell = NULL;
            Ran = GetTickCount() - Started;
            DcPrint("dcwin32: explorer.exe exited, code 0x%08lx, after %lu s\r\n",
                    ExitCode, Ran / 1000);

            QuickExits = (Ran < DC_SHELL_QUICK_EXIT) ? QuickExits + 1 : 0;
            if (InSession && ExitCode < 0xC0000000)
            {
                DcPrint("dcwin32: not a crash, explorer.exe not started again\r\n");
            }
            else if (QuickExits >= DC_SHELL_QUICK_EXITS)
            {
                DcPrint("dcwin32: explorer.exe exited %lu times in a row within %lu s, "
                        "not started again\r\n", QuickExits, DC_SHELL_QUICK_EXIT / 1000);
            }
            else if (DcRun(DC_SHELL_PATH, 0, NULL, &Shell))
            {
                Started = GetTickCount();
            }
            continue;
        }
        DcPrint("dcwin32: up %lu s, %lu KB free\r\n", GetTickCount() / 1000, DcFreeKb());
    }
}

static BOOL DcPrepareServices(VOID);
static VOID DcSetSystemSounds(_In_ HKEY Root, _In_ PCWSTR Prefix);
static BOOL DcRemoveKbswitch(_In_ HKEY Root, _In_ PCWSTR Prefix);
static VOID DcSetTrayIcons(VOID);
static VOID DcSetShellIconDepth(VOID);

/* The session of dcwin32 alone (no winlogon.exe on the card): dcwin32 is
   the logon process and the user's shell launcher */
static
DECLSPEC_NORETURN
VOID
DcRunShell(VOID)
{
    DcSetProfileEnvironment();
    DcMakeTempFolders();
    DcSetUserSettings();
    DcSetSystemSounds(HKEY_CURRENT_USER, L"");
    DcRemoveKbswitch(HKEY_CURRENT_USER, L"");
    DcSetTrayIcons();
    DcSetShellIconDepth();
    DcLoadNamedPipes();
    DcLoadCdfs();
    if (DcPrepareServices())
        DcPrint("dcwin32: services prepared, flushed, error %ld\r\n", RegFlushKey(HKEY_LOCAL_MACHINE));
    DcStartServices();
    DcRegisterShell();
    DcMakeShortcuts();
    DcKeepShell(FALSE);
    for (;;)
        Sleep(INFINITE);
}

/*
 * The logon. winlogon, as the initial command on a PC: it makes the
 * window station and its desktops, starts services.exe and lsass, logs on
 * the Administrator account (automatic logon; holding Shift while the
 * system starts shows the logon dialog instead), loads the user's profile
 * (made from the Default one at the first logon) and runs userinit, which
 * applies the user's settings and starts the shell, "dcwin32 shell". Start
 * > Shut Down, Ctrl+Alt+Del and Log Off go through winlogon and msgina.
 * Deleting winlogon.exe from the card brings back the session of dcwin32
 * alone.
 */
#define DC_SYSTEM32             L"C:\\ReactOS\\System32"
#define DC_WINLOGON_PATH        DC_SYSTEM32 L"\\winlogon.exe"
#define DC_LOGON_SHELL          DC_SYSTEM32 L"\\dcwin32.exe shell explorer.exe"
#define DC_SETUP_KEY            L"SYSTEM\\Setup"
#define DC_WINLOGON_KEY         L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon"
#define DC_PROFILE_LIST_KEY     L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList"
#define DC_DEFAULT_EXPLORER_KEY L".DEFAULT\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer"
#define DC_DEFAULT_POLICIES_KEY L".DEFAULT\\Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer"

static const PCWSTR DcLogonFiles[] =
{
    DC_WINLOGON_PATH, DC_SYSTEM32 L"\\msgina.dll", DC_SYSTEM32 L"\\userinit.exe",
    DC_SYSTEM32 L"\\secur32.dll", DC_SERVICES_PATH, DC_LSASS_PATH
};

static
BOOL
DcLogonAvailable(VOID)
{
    ULONG Index;

    for (Index = 0; Index < ARRAYSIZE(DcLogonFiles); Index++)
    {
        if (GetFileAttributesW(DcLogonFiles[Index]) == INVALID_FILE_ATTRIBUTES)
        {
            DcPrint("dcwin32: no %ls, no logon: dcwin32 runs the session\r\n",
                    DcLogonFiles[Index]);
            return FALSE;
        }
    }
    return TRUE;
}

/* A DWORD value, written only when it holds something else */
static
BOOL
DcRegSetDword(
    _In_ HKEY Root,
    _In_ PCWSTR KeyName,
    _In_ PCWSTR Name,
    _In_ DWORD Value)
{
    DWORD Current, Type, Size = sizeof(Current);
    BOOL Written = FALSE;
    HKEY Key;

    if (RegCreateKeyExW(Root, KeyName, 0, NULL, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, NULL,
                        &Key, NULL) != ERROR_SUCCESS)
    {
        DcPrint("dcwin32: cannot open %ls\r\n", KeyName);
        return FALSE;
    }
    if (RegQueryValueExW(Key, Name, NULL, &Type, (LPBYTE)&Current, &Size) != ERROR_SUCCESS ||
        Type != REG_DWORD || Size != sizeof(Current) || Current != Value)
    {
        Written = (RegSetValueExW(Key, Name, 0, REG_DWORD, (const BYTE *)&Value,
                                  sizeof(Value)) == ERROR_SUCCESS);
        DcPrint("dcwin32: %ls\\%ls = %lu%s\r\n", KeyName, Name, Value,
                Written ? "" : " FAILED");
    }
    RegCloseKey(Key);
    return Written;
}

/* A string value, written when it holds something else; with IfEmpty,
   only when it is missing or empty (a value the user may change) */
static
BOOL
DcRegSetString(
    _In_ HKEY Root,
    _In_ PCWSTR KeyName,
    _In_ PCWSTR Name,
    _In_ DWORD Type,
    _In_ PCWSTR Value,
    _In_ BOOL IfEmpty)
{
    WCHAR Current[MAX_PATH + 1];
    DWORD CurrentType, Size = sizeof(Current) - sizeof(WCHAR);
    BOOL Written = FALSE;
    HKEY Key;

    if (RegCreateKeyExW(Root, KeyName, 0, NULL, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, NULL,
                        &Key, NULL) != ERROR_SUCCESS)
    {
        DcPrint("dcwin32: cannot open %ls\r\n", KeyName);
        return FALSE;
    }
    if (RegQueryValueExW(Key, Name, NULL, &CurrentType, (LPBYTE)Current, &Size) ==
            ERROR_SUCCESS &&
        (CurrentType == REG_SZ || CurrentType == REG_EXPAND_SZ))
    {
        Current[Size / sizeof(WCHAR)] = UNICODE_NULL;
        if ((CurrentType == Type && lstrcmpW(Current, Value) == 0) ||
            (IfEmpty && Current[0] != UNICODE_NULL))
        {
            RegCloseKey(Key);
            return FALSE;
        }
    }
    Written = (RegSetValueExW(Key, Name, 0, Type, (const BYTE *)Value,
                              (lstrlenW(Value) + 1) * sizeof(WCHAR)) == ERROR_SUCCESS);
    DcPrint("dcwin32: %ls\\%ls = \"%ls\"%s\r\n", KeyName, Name, Value,
            Written ? "" : " FAILED");
    RegCloseKey(Key);
    return Written;
}

/*
 * The system sounds of a user's hive (Root and Prefix: HKEY_CURRENT_USER
 * and "", or HKEY_USERS and ".DEFAULT\\"): hivedef leaves the message box
 * sounds (winlogon plays them for MessageBeep) and the Recycle Bin's
 * silent. Set once, where they are empty, so that a sound the user takes
 * away in the Sounds control panel stays away.
 */
static const struct
{
    PCWSTR Event;
    PCWSTR File;
} DcSystemSounds[] =
{
    { L".Default\\SystemHand", L"ReactOS_Critical_Stop.wav" },
    { L".Default\\SystemAsterisk", L"ReactOS_Notify.wav" },
    { L".Default\\SystemExclamation", L"ReactOS_Notify.wav" },
    { L".Default\\SystemQuestion", L"ReactOS_Notify.wav" },
    { L".Default\\.Default", L"ReactOS_Notify.wav" },
    { L"Explorer\\EmptyRecycleBin", L"ReactOS_Recycle.wav" },
};

/*
 * The lines the volume control (sndvol32) shows, where it keeps them
 * (Applets\Volume Control\<mixer>\<destination line>, LineStates: a flag,
 * 0 shown or 4 hidden, and the line's name, per line): with none it shows
 * no line at all until its Properties dialog is confirmed. Written when
 * missing: master volume and wave, the lines of dcaica.drv's mixer.
 */
typedef struct _DC_LINE_STATE
{
    DWORD Flags;
    WCHAR LineName[64];     /* MIXER_LONG_NAME_CHARS */
} DC_LINE_STATE;

static
VOID
DcSetVolumeControlLines(
    _In_ HKEY Root,
    _In_ PCWSTR Prefix)
{
    static const PCWSTR Lines[] = { L"Volume Control", L"Wave" };
    DC_LINE_STATE States[ARRAYSIZE(Lines)];
    WCHAR KeyName[200];
    DWORD Size = 0;
    ULONG Index;
    HKEY Key;

    lstrcpyW(KeyName, Prefix);
    lstrcatW(KeyName, L"Software\\Microsoft\\Windows\\CurrentVersion\\Applets\\Volume Control"
                      L"\\Dreamcast AICA Mixer\\Volume Control");
    if (RegCreateKeyExW(Root, KeyName, 0, NULL, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, NULL, &Key,
                        NULL) != ERROR_SUCCESS)
    {
        return;
    }
    if (RegQueryValueExW(Key, L"LineStates", NULL, NULL, NULL, &Size) != ERROR_SUCCESS || !Size)
    {
        ZeroMemory(States, sizeof(States));
        for (Index = 0; Index < ARRAYSIZE(Lines); Index++)
            lstrcpyW(States[Index].LineName, Lines[Index]);
        DcPrint("dcwin32: volume control lines of %ls set, error %ld\r\n",
                Prefix[0] ? Prefix : L"the user",
                RegSetValueExW(Key, L"LineStates", 0, REG_BINARY, (const BYTE *)States,
                               sizeof(States)));
    }
    RegCloseKey(Key);
}

static
VOID
DcSetSystemSounds(
    _In_ HKEY Root,
    _In_ PCWSTR Prefix)
{
    WCHAR Marker[64], KeyName[160], Value[MAX_PATH];
    DWORD Done = 0, Type, Size = sizeof(Done);
    ULONG Index, Set = 0;
    HKEY Key;

    DcSetVolumeControlLines(Root, Prefix);
    lstrcpyW(Marker, Prefix);
    lstrcatW(Marker, L"Software\\ReactOS-DC");
    if (RegOpenKeyExW(Root, Marker, 0, KEY_QUERY_VALUE, &Key) == ERROR_SUCCESS)
    {
        if (RegQueryValueExW(Key, L"SystemSounds", NULL, &Type, (LPBYTE)&Done, &Size) !=
                ERROR_SUCCESS || Type != REG_DWORD)
        {
            Done = 0;
        }
        RegCloseKey(Key);
        if (Done == 1)
            return;
    }

    for (Index = 0; Index < ARRAYSIZE(DcSystemSounds); Index++)
    {
        lstrcpyW(Value, L"%SystemRoot%\\media\\");
        lstrcatW(Value, DcSystemSounds[Index].File);

        lstrcpyW(KeyName, Prefix);
        lstrcatW(KeyName, L"AppEvents\\Schemes\\Apps\\");
        lstrcatW(KeyName, DcSystemSounds[Index].Event);
        lstrcatW(KeyName, L"\\.Current");
        Set += DcRegSetString(Root, KeyName, L"", REG_EXPAND_SZ, Value, TRUE);
        lstrcpyW(KeyName + lstrlenW(KeyName) - lstrlenW(L".Current"), L".Default");
        Set += DcRegSetString(Root, KeyName, L"", REG_EXPAND_SZ, Value, TRUE);
    }
    DcRegSetDword(Root, Marker, L"SystemSounds", 1);
    DcPrint("dcwin32: system sounds of %ls: %lu value(s) set, flushed, error %ld\r\n",
            Prefix[0] ? Prefix : L"the user", Set, RegFlushKey(Root));
}

/* Delete a value; with Only, only when it holds that string */
static
BOOL
DcRegDeleteValue(
    _In_ HKEY Root,
    _In_ PCWSTR KeyName,
    _In_ PCWSTR Name,
    _In_opt_ PCWSTR Only)
{
    WCHAR Current[MAX_PATH + 1];
    DWORD Type, Size = sizeof(Current) - sizeof(WCHAR);
    BOOL Deleted = FALSE;
    HKEY Key;

    if (RegOpenKeyExW(Root, KeyName, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &Key) != ERROR_SUCCESS)
        return FALSE;
    if (Only)
    {
        if (RegQueryValueExW(Key, Name, NULL, &Type, (LPBYTE)Current, &Size) != ERROR_SUCCESS ||
            (Type != REG_SZ && Type != REG_EXPAND_SZ))
        {
            RegCloseKey(Key);
            return FALSE;
        }
        Current[Size / sizeof(WCHAR)] = UNICODE_NULL;
        if (lstrcmpiW(Current, Only) != 0)
        {
            RegCloseKey(Key);
            return FALSE;
        }
    }
    if (RegDeleteValueW(Key, Name) == ERROR_SUCCESS)
    {
        DcPrint("dcwin32: %ls\\%ls deleted\r\n", KeyName, Name);
        Deleted = TRUE;
    }
    RegCloseKey(Key);
    return Deleted;
}

/*
 * hivedef starts kbswitch.exe at logon (the Run key of each user): the
 * keyboard layout switcher, not on the card. With one layout it has
 * nothing to switch, and it would stay resident with a hook DLL (kbsdll)
 * in every program with a window; explorer's Run only failed to start it.
 * The value is taken away where it still holds hivedef's command, in the
 * user's hive and in the template of a new user (Root and Prefix as for
 * DcSetSystemSounds).
 */
static
BOOL
DcRemoveKbswitch(
    _In_ HKEY Root,
    _In_ PCWSTR Prefix)
{
    WCHAR KeyName[MAX_PATH];

    lstrcpyW(KeyName, Prefix);
    lstrcatW(KeyName, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run");
    return DcRegDeleteValue(Root, KeyName, L"kbswitch.exe",
                            L"%SystemRoot%\\system32\\kbswitch.exe");
}

/*
 * The notification area icons of stobject.dll (SysTray, a shell service
 * object that explorer creates with the taskbar and keeps loaded):
 * switched by HKLM\SOFTWARE\ReactOS-DC TrayIcons (DWORD, 1 on, 0 off;
 * written as 1 when missing), which registers the class and lists it in
 * ShellServiceObjectDelayLoad, or takes it off the list. Only the volume
 * icon: the Services of the user's Applets\SysTray (4 when missing) keep
 * power and hotplug off, as they have no use on the Dreamcast.
 */
#define DC_SYSTRAY_CLSID        L"{35CEC8A3-2BE6-11D2-8773-92E220524153}"
#define DC_SYSTRAY_CLASS_KEY    L"SOFTWARE\\Classes\\CLSID\\" DC_SYSTRAY_CLSID
#define DC_SSODL_KEY            L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\ShellServiceObjectDelayLoad"
#define DC_SYSTRAY_POWER        0x00000001
#define DC_SYSTRAY_HOTPLUG      0x00000002
#define DC_SYSTRAY_VOLUME       0x00000004

/*
 * The shell's icon lists at 32 bits per pixel whatever the display depth
 * (Shell Icon BPP, as Windows XP has it): shell32 makes them at the depth
 * of the screen otherwise, and at 16 bits the icons lose their alpha
 * channel, which leaves a black outline where their soft shadow was.
 * Only when the user has no value of their own.
 */
static
VOID
DcSetShellIconDepth(VOID)
{
    DcRegSetString(HKEY_CURRENT_USER, L"Control Panel\\Desktop\\WindowMetrics",
                   L"Shell Icon BPP", REG_SZ, L"32", TRUE);
}

static
VOID
DcSetTrayIcons(VOID)
{
    WCHAR Path[MAX_PATH + 16];
    DWORD Enabled = 1, Services, Type, Size = sizeof(Enabled);
    UINT Length;
    HKEY Key;

    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\ReactOS-DC", 0, NULL, 0,
                        KEY_QUERY_VALUE | KEY_SET_VALUE, NULL, &Key, NULL) == ERROR_SUCCESS)
    {
        if (RegQueryValueExW(Key, L"TrayIcons", NULL, &Type, (LPBYTE)&Enabled, &Size) !=
                ERROR_SUCCESS || Type != REG_DWORD || Size != sizeof(Enabled))
        {
            Enabled = 1;
            RegSetValueExW(Key, L"TrayIcons", 0, REG_DWORD, (const BYTE *)&Enabled,
                           sizeof(Enabled));
        }
        RegCloseKey(Key);
    }

    if (!Enabled)
    {
        DcRegDeleteValue(HKEY_LOCAL_MACHINE, DC_SSODL_KEY, L"SysTray", NULL);
        DcPrint("dcwin32: tray icons (stobject) off\r\n");
        return;
    }

    Length = GetSystemDirectoryW(Path, MAX_PATH);
    if (!Length || Length >= MAX_PATH)
        return;
    lstrcatW(Path, L"\\stobject.dll");
    DcRegSetString(HKEY_LOCAL_MACHINE, DC_SYSTRAY_CLASS_KEY, L"", REG_SZ, L"SysTray", FALSE);
    DcRegSetString(HKEY_LOCAL_MACHINE, DC_SYSTRAY_CLASS_KEY L"\\InprocServer32", L"", REG_SZ,
                   Path, FALSE);
    DcRegSetString(HKEY_LOCAL_MACHINE, DC_SYSTRAY_CLASS_KEY L"\\InprocServer32",
                   L"ThreadingModel", REG_SZ, L"Both", FALSE);
    DcRegSetString(HKEY_LOCAL_MACHINE, DC_SSODL_KEY, L"SysTray", REG_SZ, DC_SYSTRAY_CLSID,
                   FALSE);

    /* The volume icon as the user left it (mmsys.cpl switches it), the
       others off */
    if (RegCreateKeyExW(HKEY_CURRENT_USER,
                        L"Software\\Microsoft\\Windows\\CurrentVersion\\Applets\\SysTray", 0,
                        NULL, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, NULL, &Key, NULL) ==
            ERROR_SUCCESS)
    {
        Size = sizeof(Services);
        if (RegQueryValueExW(Key, L"Services", NULL, &Type, (LPBYTE)&Services, &Size) !=
                ERROR_SUCCESS || Type != REG_DWORD || Size != sizeof(Services))
        {
            Services = DC_SYSTRAY_VOLUME;
        }
        else if (!(Services & (DC_SYSTRAY_POWER | DC_SYSTRAY_HOTPLUG)))
        {
            RegCloseKey(Key);
            return;
        }
        Services &= ~(DC_SYSTRAY_POWER | DC_SYSTRAY_HOTPLUG);
        DcPrint("dcwin32: tray icons (stobject) services %lu, error %ld\r\n", Services,
                RegSetValueExW(Key, L"Services", 0, REG_DWORD, (const BYTE *)&Services,
                               sizeof(Services)));
        RegCloseKey(Key);
    }
}

/* SystemDrive and SystemRoot, which smss leaves out of the environment
   it gives the initial command; userenv and winlogon expand the profile
   paths (%SystemDrive%\Users) with them */
static
VOID
DcSetSystemEnvironment(VOID)
{
    WCHAR Directory[MAX_PATH];

    if (!GetEnvironmentVariableW(L"SystemRoot", Directory, ARRAYSIZE(Directory)) &&
        GetWindowsDirectoryW(Directory, ARRAYSIZE(Directory)))
    {
        SetEnvironmentVariableW(L"SystemRoot", Directory);
    }
    if (!GetEnvironmentVariableW(L"SystemDrive", Directory, ARRAYSIZE(Directory)))
    {
        if (GetWindowsDirectoryW(Directory, ARRAYSIZE(Directory)) < 2)
            lstrcpyW(Directory, L"C:\\");
        Directory[2] = UNICODE_NULL;
        SetEnvironmentVariableW(L"SystemDrive", Directory);
    }
}

/*
 * The LocalSystem profile (ProfileList\S-1-5-18, which userenv reads for
 * the profile directory of a token) is the Default one, as on the LiveCD
 * and as the userenv stand-in of the port answered before the logon was
 * ported: the processes of the system, and the session of dcwin32 alone,
 * keep their folders. TRUE when the registry was changed.
 */
static
BOOL
DcSetSystemProfile(VOID)
{
    static const BYTE LocalSystemSid[] = { 1, 1, 0, 0, 0, 0, 0, 5, 18, 0, 0, 0 };
    BOOL Changed = FALSE;
    HKEY Key;

    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, DC_PROFILE_LIST_KEY L"\\S-1-5-18", 0, NULL, 0,
                        KEY_QUERY_VALUE | KEY_SET_VALUE, NULL, &Key, NULL) == ERROR_SUCCESS)
    {
        if (RegQueryValueExW(Key, L"Sid", NULL, NULL, NULL, NULL) != ERROR_SUCCESS)
        {
            RegSetValueExW(Key, L"Sid", 0, REG_BINARY, LocalSystemSid, sizeof(LocalSystemSid));
            Changed = TRUE;
        }
        RegCloseKey(Key);
    }
    Changed |= DcRegSetString(HKEY_LOCAL_MACHINE, DC_PROFILE_LIST_KEY L"\\S-1-5-18",
                              L"ProfileImagePath", REG_EXPAND_SZ,
                              L"%SystemDrive%\\Users\\Default", TRUE);
    return Changed;
}

/*
 * The Default profile's hive, Users\Default\ntuser.dat, which a new user's
 * profile starts from: ReactOS setup saves HKEY_USERS\.DEFAULT there
 * (syssetup, SaveDefaultUserHive). userenv copies the Default profile into
 * the new one, loads the copy and fills it from .DEFAULT, so the user
 * starts with the settings made so far (wallpaper, colors).
 */
static
VOID
DcSaveDefaultUserHive(VOID)
{
    WCHAR Raw[MAX_PATH], Path[MAX_PATH + 16];
    DWORD Type, Size = sizeof(Raw) - sizeof(WCHAR), Start;
    BOOLEAN WasEnabled;
    HKEY Key;
    LONG Error;

    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, DC_PROFILE_LIST_KEY, 0, KEY_QUERY_VALUE,
                      &Key) != ERROR_SUCCESS)
    {
        return;
    }
    Error = RegQueryValueExW(Key, L"Default", NULL, &Type, (LPBYTE)Raw, &Size);
    RegCloseKey(Key);
    if (Error != ERROR_SUCCESS || (Type != REG_SZ && Type != REG_EXPAND_SZ))
    {
        DcPrint("dcwin32: no Default profile in the profile list\r\n");
        return;
    }
    Raw[Size / sizeof(WCHAR)] = UNICODE_NULL;
    if (!ExpandEnvironmentStringsW(Raw, Path, MAX_PATH))
        return;
    CreateDirectoryW(Path, NULL);
    lstrcatW(Path, L"\\ntuser.dat");
    if (GetFileAttributesW(Path) != INVALID_FILE_ATTRIBUTES)
        return;

    Start = GetTickCount();
    RtlAdjustPrivilege(SE_BACKUP_PRIVILEGE, TRUE, FALSE, &WasEnabled);
    Error = RegOpenKeyExW(HKEY_USERS, L".DEFAULT", 0, KEY_READ, &Key);
    if (Error == ERROR_SUCCESS)
    {
        Error = RegSaveKeyW(Key, Path, NULL);
        RegCloseKey(Key);
    }
    DcPrint("dcwin32: default user hive saved to %ls, error %ld, %lu ms\r\n", Path, Error,
            GetTickCount() - Start);
}

/*
 * The user's locale (Control Panel\International, Locale: the LCID in
 * eight hexadecimal digits), which text-mode setup writes into .DEFAULT
 * (base/setup/lib/settings.c, ProcessLocaleRegistry) and the LiveCD hive
 * leaves out. winlogon sets it as the default locale of a new session and
 * gives the logon up without it (SetDefaultLanguage): the system's
 * language (Nls\Language, Default) here. TRUE when it was missing.
 */
#define DC_INTERNATIONAL_KEY    L"Control Panel\\International"

static
BOOL
DcSetDefaultLocale(
    _Out_writes_(16) PWSTR Locale)
{
    WCHAR Language[16];
    DWORD Type, Size = sizeof(Language) - sizeof(WCHAR);
    LCID Lcid = 0;
    HKEY Key;

    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Nls\\Language",
                      0, KEY_QUERY_VALUE, &Key) == ERROR_SUCCESS)
    {
        if (RegQueryValueExW(Key, L"Default", NULL, &Type, (LPBYTE)Language, &Size) ==
                ERROR_SUCCESS &&
            Type == REG_SZ)
        {
            Language[Size / sizeof(WCHAR)] = UNICODE_NULL;
            Lcid = wcstoul(Language, NULL, 16);
        }
        RegCloseKey(Key);
    }
    if (!Lcid)
        Lcid = GetSystemDefaultLCID();
    if (!Lcid)
        Lcid = MAKELCID(MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US), SORT_DEFAULT);
    wsprintfW(Locale, L"%08lX", (ULONG)Lcid);

    return DcRegSetString(HKEY_USERS, L".DEFAULT\\" DC_INTERNATIONAL_KEY, L"Locale", REG_SZ,
                          Locale, TRUE);
}

/*
 * The computer's name: ReactOS's placeholder (hivesys.inf: COMPUTERNAME)
 * becomes DREAMCAST, the NetBIOS form of the TCP/IP host name (dcnet.inf:
 * Dreamcast); a name the user gave (System Properties) stays. The name of
 * this boot (ActiveComputerName, volatile: kernel32 copies it there at the
 * first GetComputerName) follows when it is there. TRUE when written.
 */
#define DC_COMPUTERNAME_KEY     L"SYSTEM\\CurrentControlSet\\Control\\ComputerName"
#define DC_COMPUTERNAME         L"DREAMCAST"

static
BOOL
DcSetComputerName(VOID)
{
    WCHAR Current[MAX_COMPUTERNAME_LENGTH + 1];
    DWORD Type, Size = sizeof(Current) - sizeof(WCHAR);
    BOOL Written = FALSE;
    HKEY Key;

    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, DC_COMPUTERNAME_KEY L"\\ComputerName", 0,
                      KEY_QUERY_VALUE | KEY_SET_VALUE, &Key) != ERROR_SUCCESS)
    {
        return FALSE;
    }
    if (RegQueryValueExW(Key, L"ComputerName", NULL, &Type, (LPBYTE)Current, &Size) ==
            ERROR_SUCCESS &&
        Type == REG_SZ)
    {
        Current[Size / sizeof(WCHAR)] = UNICODE_NULL;
        if (lstrcmpiW(Current, L"COMPUTERNAME") == 0)
        {
            Written = (RegSetValueExW(Key, L"ComputerName", 0, REG_SZ,
                                      (const BYTE *)DC_COMPUTERNAME,
                                      sizeof(DC_COMPUTERNAME)) == ERROR_SUCCESS);
            DcPrint("dcwin32: computer name %ls%s\r\n", DC_COMPUTERNAME,
                    Written ? "" : " FAILED");
        }
    }
    RegCloseKey(Key);
    if (Written &&
        RegOpenKeyExW(HKEY_LOCAL_MACHINE, DC_COMPUTERNAME_KEY L"\\ActiveComputerName", 0,
                      KEY_SET_VALUE, &Key) == ERROR_SUCCESS)
    {
        RegSetValueExW(Key, L"ComputerName", 0, REG_SZ, (const BYTE *)DC_COMPUTERNAME,
                       sizeof(DC_COMPUTERNAME));
        RegCloseKey(Key);
    }
    return Written;
}

/* A profile's hive (ntuser.dat) made from a .DEFAULT without the locale:
   loaded under HKEY_USERS for a moment and given it */
#define DC_REPAIR_HIVE          L"DcProfileRepair"

static
VOID
DcRepairProfileHive(
    _In_ PCWSTR RawDirectory,
    _In_ PCWSTR Locale)
{
    WCHAR Path[MAX_PATH + 16];
    BOOLEAN WasEnabled;
    LONG Error;
    BOOL Written = FALSE;

    if (!ExpandEnvironmentStringsW(RawDirectory, Path, MAX_PATH))
        return;
    lstrcatW(Path, L"\\ntuser.dat");
    if (GetFileAttributesW(Path) == INVALID_FILE_ATTRIBUTES)
        return;

    RtlAdjustPrivilege(SE_RESTORE_PRIVILEGE, TRUE, FALSE, &WasEnabled);
    RtlAdjustPrivilege(SE_BACKUP_PRIVILEGE, TRUE, FALSE, &WasEnabled);
    Error = RegLoadKeyW(HKEY_USERS, DC_REPAIR_HIVE, Path);
    if (Error == ERROR_SUCCESS)
    {
        Written = DcRegSetString(HKEY_USERS, DC_REPAIR_HIVE L"\\" DC_INTERNATIONAL_KEY,
                                 L"Locale", REG_SZ, Locale, TRUE);
        Error = RegUnLoadKeyW(HKEY_USERS, DC_REPAIR_HIVE);
    }
    DcPrint("dcwin32: profile hive %ls: locale %s, error %ld\r\n", Path,
            Written ? "added" : "unchanged", Error);
}

/* The Default profile's hive and those of the profiles made from it (the
   users' SIDs, S-1-5-21-...) */
static
VOID
DcRepairProfileHives(
    _In_ PCWSTR Locale)
{
    WCHAR Name[128], Raw[MAX_PATH];
    DWORD Index, Length, Type, Size;
    HKEY List, Profile;

    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, DC_PROFILE_LIST_KEY, 0,
                      KEY_QUERY_VALUE | KEY_ENUMERATE_SUB_KEYS, &List) != ERROR_SUCCESS)
    {
        return;
    }
    Size = sizeof(Raw) - sizeof(WCHAR);
    if (RegQueryValueExW(List, L"Default", NULL, &Type, (LPBYTE)Raw, &Size) == ERROR_SUCCESS &&
        (Type == REG_SZ || Type == REG_EXPAND_SZ))
    {
        Raw[Size / sizeof(WCHAR)] = UNICODE_NULL;
        DcRepairProfileHive(Raw, Locale);
    }
    for (Index = 0; ; Index++)
    {
        Length = ARRAYSIZE(Name);
        if (RegEnumKeyExW(List, Index, Name, &Length, NULL, NULL, NULL, NULL) != ERROR_SUCCESS)
            break;
        if (_wcsnicmp(Name, L"S-1-5-21-", 9) != 0 ||
            RegOpenKeyExW(List, Name, 0, KEY_QUERY_VALUE, &Profile) != ERROR_SUCCESS)
        {
            continue;
        }
        Size = sizeof(Raw) - sizeof(WCHAR);
        if (RegQueryValueExW(Profile, L"ProfileImagePath", NULL, &Type, (LPBYTE)Raw, &Size) ==
                ERROR_SUCCESS &&
            (Type == REG_SZ || Type == REG_EXPAND_SZ))
        {
            Raw[Size / sizeof(WCHAR)] = UNICODE_NULL;
            DcRepairProfileHive(Raw, Locale);
        }
        RegCloseKey(Profile);
    }
    RegCloseKey(List);
}

/*
 * The services, before services.exe starts them. The user-mode Plug and
 * Play manager (PlugPlay, in svchost) starts with the system, as setup
 * makes it (syssetup, EnableUserModePnpManager), once its files are on the
 * card. An automatic service whose program, or whose DLL for one svchost
 * hosts, is not on the card (the LiveCD's network and update services)
 * would cost a failed start, and an svchost process for nothing, on each
 * boot: it is made a demand-start one, marked DcDemoted, and made
 * automatic again when its file is there. A service set to run under
 * another account than LocalSystem (RpcSs makes itself a NetworkService
 * one while the hives say setup is running) would load the user profile
 * of that account, one more hive in memory: it runs under LocalSystem, as
 * on the LiveCD, and the account it had is kept in DcAccount. TRUE when
 * the registry was changed.
 */
#define DC_SERVICES_KEY         L"SYSTEM\\CurrentControlSet\\Services"
#define DC_DEMOTED_VALUE        L"DcDemoted"

/* A path of the registry as a file path: environment variables expanded,
   \SystemRoot\ and a relative path made full */
static
BOOL
DcExpandServicePath(
    _In_ PCWSTR Raw,
    _Out_writes_(MAX_PATH) PWSTR Path)
{
    WCHAR Expanded[MAX_PATH], Windows[MAX_PATH];
    PCWSTR Rest = Expanded;

    if (!ExpandEnvironmentStringsW(Raw, Expanded, ARRAYSIZE(Expanded)) ||
        !GetWindowsDirectoryW(Windows, ARRAYSIZE(Windows)))
    {
        return FALSE;
    }
    if (_wcsnicmp(Expanded, L"\\SystemRoot\\", 12) == 0)
        Rest = Expanded + 12;
    else if (Expanded[0] && Expanded[1] == L':')
        return (lstrcpynW(Path, Expanded, MAX_PATH) != NULL);
    if (lstrlenW(Windows) + 1 + lstrlenW(Rest) >= MAX_PATH)
        return FALSE;
    lstrcpyW(Path, Windows);
    lstrcatW(Path, L"\\");
    lstrcatW(Path, Rest);
    return TRUE;
}

/* Whether the file a service runs is on the card: its program (the
   ImagePath value, without the arguments), and for svchost its DLL (the
   ServiceDll value of its Parameters key) */
static
BOOL
DcServiceFilePresent(
    _In_ HKEY Service)
{
    WCHAR Raw[MAX_PATH + 1], Path[MAX_PATH];
    PWSTR Program, End, FileName;
    DWORD Type, Size = sizeof(Raw) - sizeof(WCHAR);
    HKEY Parameters;
    LONG Error;

    /* No ImagePath: the service control manager's default, not checked */
    if (RegQueryValueExW(Service, L"ImagePath", NULL, &Type, (LPBYTE)Raw, &Size) !=
            ERROR_SUCCESS ||
        (Type != REG_SZ && Type != REG_EXPAND_SZ))
    {
        return TRUE;
    }
    Raw[Size / sizeof(WCHAR)] = UNICODE_NULL;

    Program = Raw;
    if (*Program == L'"')
    {
        Program++;
        End = wcschr(Program, L'"');
    }
    else
    {
        End = wcschr(Program, L' ');
    }
    if (End)
        *End = UNICODE_NULL;
    if (!DcExpandServicePath(Program, Path))
        return TRUE;
    if (GetFileAttributesW(Path) == INVALID_FILE_ATTRIBUTES)
        return FALSE;

    FileName = wcsrchr(Path, L'\\');
    if (_wcsicmp(FileName ? FileName + 1 : Path, L"svchost.exe") != 0)
        return TRUE;
    if (RegOpenKeyExW(Service, L"Parameters", 0, KEY_QUERY_VALUE, &Parameters) != ERROR_SUCCESS)
        return TRUE;
    Size = sizeof(Raw) - sizeof(WCHAR);
    Error = RegQueryValueExW(Parameters, L"ServiceDll", NULL, &Type, (LPBYTE)Raw, &Size);
    RegCloseKey(Parameters);
    if (Error != ERROR_SUCCESS || (Type != REG_SZ && Type != REG_EXPAND_SZ))
        return TRUE;
    Raw[Size / sizeof(WCHAR)] = UNICODE_NULL;
    if (!DcExpandServicePath(Raw, Path))
        return TRUE;
    return (GetFileAttributesW(Path) != INVALID_FILE_ATTRIBUTES);
}

static
BOOL
DcPrepareServices(VOID)
{
    WCHAR Name[256], Account[128];
    DWORD Index, Length, Value, Size, Start, Type, Tick = GetTickCount();
    ULONG Services = 0, Demoted = 0, Restored = 0, Accounts = 0;
    BOOL Changed = FALSE, Marked;
    HKEY Key, Service;

    DcSetSystemEnvironment();

    if (GetFileAttributesW(DC_SYSTEM32 L"\\svchost.exe") != INVALID_FILE_ATTRIBUTES &&
        GetFileAttributesW(DC_SYSTEM32 L"\\umpnpmgr.dll") != INVALID_FILE_ATTRIBUTES)
    {
        Changed |= DcRegSetDword(HKEY_LOCAL_MACHINE, DC_SERVICES_KEY L"\\PlugPlay", L"Start",
                                 SERVICE_AUTO_START);
    }

    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, DC_SERVICES_KEY, 0, KEY_ENUMERATE_SUB_KEYS,
                      &Key) != ERROR_SUCCESS)
    {
        DcPrint("dcwin32: cannot open the services key\r\n");
        return Changed;
    }
    for (Index = 0; ; Index++)
    {
        Length = ARRAYSIZE(Name);
        if (RegEnumKeyExW(Key, Index, Name, &Length, NULL, NULL, NULL, NULL) != ERROR_SUCCESS)
            break;
        if (RegOpenKeyExW(Key, Name, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &Service) !=
                ERROR_SUCCESS)
        {
            continue;
        }
        Size = sizeof(Value);
        if (RegQueryValueExW(Service, L"Type", NULL, NULL, (LPBYTE)&Value, &Size) !=
                ERROR_SUCCESS ||
            !(Value & SERVICE_WIN32))
        {
            RegCloseKey(Service);
            continue;
        }
        Services++;

        Size = sizeof(Account) - sizeof(WCHAR);
        if (RegQueryValueExW(Service, L"ObjectName", NULL, &Type, (LPBYTE)Account, &Size) ==
                ERROR_SUCCESS &&
            Type == REG_SZ)
        {
            Account[Size / sizeof(WCHAR)] = UNICODE_NULL;
            if (_wcsnicmp(Account, L"NT AUTHORITY\\", 13) == 0)
            {
                RegSetValueExW(Service, L"DcAccount", 0, REG_SZ, (const BYTE *)Account,
                               (lstrlenW(Account) + 1) * sizeof(WCHAR));
                RegSetValueExW(Service, L"ObjectName", 0, REG_SZ, (const BYTE *)L"LocalSystem",
                               sizeof(L"LocalSystem"));
                DcPrint("dcwin32: service %ls: account %ls, LocalSystem now\r\n", Name, Account);
                Accounts++;
            }
        }

        Size = sizeof(Start);
        if (RegQueryValueExW(Service, L"Start", NULL, NULL, (LPBYTE)&Start, &Size) !=
                ERROR_SUCCESS)
        {
            RegCloseKey(Service);
            continue;
        }
        Size = sizeof(Value);
        Marked = (RegQueryValueExW(Service, DC_DEMOTED_VALUE, NULL, NULL, (LPBYTE)&Value,
                                   &Size) == ERROR_SUCCESS);

        if (Start == SERVICE_AUTO_START && !DcServiceFilePresent(Service))
        {
            Value = SERVICE_DEMAND_START;
            RegSetValueExW(Service, L"Start", 0, REG_DWORD, (const BYTE *)&Value, sizeof(Value));
            Value = 1;
            RegSetValueExW(Service, DC_DEMOTED_VALUE, 0, REG_DWORD, (const BYTE *)&Value,
                           sizeof(Value));
            DcPrint("dcwin32: service %ls: file not on the card, demand start\r\n", Name);
            Demoted++;
        }
        else if (Marked && Start == SERVICE_DEMAND_START && DcServiceFilePresent(Service))
        {
            Value = SERVICE_AUTO_START;
            RegSetValueExW(Service, L"Start", 0, REG_DWORD, (const BYTE *)&Value, sizeof(Value));
            RegDeleteValueW(Service, DC_DEMOTED_VALUE);
            DcPrint("dcwin32: service %ls: file on the card, automatic start again\r\n", Name);
            Restored++;
        }
        RegCloseKey(Service);
    }
    RegCloseKey(Key);

    DcPrint("dcwin32: %lu services checked in %lu ms, %lu made demand start, %lu automatic again, "
            "%lu made LocalSystem\r\n",
            Services, GetTickCount() - Tick, Demoted, Restored, Accounts);
    return (Changed || Demoted || Restored || Accounts);
}

/*
 * The folder of all users (shortcuts, settings): %SystemDrive%\ProgramData.
 * A file of that name (one was left on a card by an early build of the
 * port) makes every folder under it fail, with the shortcuts made again on
 * each logon: it is renamed ProgramData.dcfile, kept, and the folder made.
 */
static
VOID
DcPrepareProgramData(VOID)
{
    WCHAR Path[MAX_PATH], Moved[MAX_PATH];
    DWORD Attributes;

    if (!GetWindowsDirectoryW(Path, ARRAYSIZE(Path)) || Path[1] != L':')
        return;
    lstrcpyW(Path + 2, L"\\ProgramData");
    Attributes = GetFileAttributesW(Path);
    if (Attributes == INVALID_FILE_ATTRIBUTES || (Attributes & FILE_ATTRIBUTE_DIRECTORY))
        return;

    lstrcpyW(Moved, Path);
    lstrcatW(Moved, L".dcfile");
    if (!MoveFileW(Path, Moved))
    {
        DcPrint("dcwin32: %S is a file, not a folder, and cannot be renamed, error %lu\r\n",
                Path, GetLastError());
        return;
    }
    if (!CreateDirectoryW(Path, NULL))
    {
        DcPrint("dcwin32: %S was a file, renamed %S; the folder cannot be made, error %lu\r\n",
                Path, Moved, GetLastError());
        return;
    }
    DcPrint("dcwin32: %S was a file, renamed %S, and the folder made\r\n", Path, Moved);
}

/*
 * The Dreamcast's devices in the device tree (Device Manager, the Hardware
 * pages): a root-enumerated node for each one, installed (Class set, so
 * umpnpmgr does not look for an INF), whose service is the driver that
 * runs it; the drivers add a device on each node
 * (sdk/include/reactos/drivers/sh4/dcpnp.h). The root of the tree is the
 * computer. The kernel enumerates the root at boot, before the drivers of
 * the system start: the tree is enumerated again here, which starts the
 * nodes (and adds the ones written by the first boot).
 */
#define DC_ENUM_KEY     L"SYSTEM\\CurrentControlSet\\Enum"
#define DC_DRIVERS32_KEY L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Drivers32"

typedef struct _DC_DEVICE_NODE
{
    PCWSTR Instance;        /* under Enum */
    PCWSTR HardwareId;
    PCWSTR Service;         /* NULL for the computer */
    PCWSTR Class;
    PCWSTR ClassGuid;
    PCWSTR Description;
    PCWSTR Link;            /* The device is there when this link is; NULL: always */
    PCWSTR Driver;          /* ... and when System32\drivers holds this file; NULL: always */
    PCWSTR DriverKey;       /* Its driver (software) key under Control\Class; NULL: none */
} DC_DEVICE_NODE;

static const DC_DEVICE_NODE DcDeviceNodes[] =
{
    { L"HTREE\\ROOT\\0", NULL, NULL, L"Computer",
      L"{4D36E966-E325-11CE-BFC1-08002BE10318}", L"Sega Dreamcast (Hitachi SH-4)", NULL },
    { L"Root\\DC_VIDEO\\0000", L"DREAMCAST\\PowerVR2", L"dcvideo", L"Display",
      L"{4D36E968-E325-11CE-BFC1-08002BE10318}", L"Dreamcast PowerVR2 frame buffer", NULL },
    { L"Root\\DC_KEYBOARD\\0000", L"DREAMCAST\\MapleKeyboard", L"dcmaple", L"Keyboard",
      L"{4D36E96B-E325-11CE-BFC1-08002BE10318}", L"Dreamcast keyboard (Maple bus)", NULL },
    { L"Root\\DC_MOUSE\\0000", L"DREAMCAST\\MapleMouse", L"dcmaple", L"Mouse",
      L"{4D36E96F-E325-11CE-BFC1-08002BE10318}", L"Dreamcast mouse (Maple bus)", NULL },
    { L"Root\\DC_CONTROLLER\\0000", L"DREAMCAST\\MapleController", L"dcmaple", L"HIDClass",
      L"{745A17A0-74D3-11D0-B6FE-00A0C90F57DA}", L"Dreamcast controller (Maple bus)", NULL },
    { L"Root\\DC_SDCARD\\0000", L"DREAMCAST\\SdCard", L"DcSd", L"DiskDrive",
      L"{4D36E967-E325-11CE-BFC1-08002BE10318}", L"SD card on the serial port (SPI mode)", NULL },
    /* The G1 bus driver links these names when it finds the devices */
    { L"Root\\DC_G1DISK\\0000", L"DREAMCAST\\G1AtaDisk", L"DcG1", L"DiskDrive",
      L"{4D36E967-E325-11CE-BFC1-08002BE10318}", L"Disk on the G1 ATA bus",
      L"\\Device\\DcG1Disk" },
    { L"Root\\DC_GDROM\\0000", L"DREAMCAST\\GdRom", L"DcG1", L"CDROM",
      L"{4D36E965-E325-11CE-BFC1-08002BE10318}", L"GD-ROM drive (G1 ATA bus)",
      L"\\Device\\DcGdRom" },
    /* Loaded by its node (Plug and Play) when the card has it */
    { L"Root\\DC_AICA\\0000", L"DREAMCAST\\Aica", L"dcaica", L"MEDIA",
      L"{4D36E96C-E325-11CE-BFC1-08002BE10318}", L"Dreamcast AICA sound processor",
      NULL, L"dcaica.sys" },
    /* The Broadband Adapter: NDIS finds the adapter's name (Linkage\Export)
       in the driver key that dcnet.inf writes */
    { L"Root\\DC_BBA\\0000", L"DREAMCAST\\BBA", L"dcbba", L"Net",
      L"{4D36E972-E325-11CE-BFC1-08002BE10318}", L"Dreamcast Broadband Adapter (RTL8139C)",
      NULL, L"dcbba.sys", L"{4D36E972-E325-11CE-BFC1-08002BE10318}\\0000" },
};

/* Whether System32\drivers holds a driver file */
static
BOOL
DcDriverPresent(
    _In_ PCWSTR File)
{
    WCHAR Path[MAX_PATH];

    if (!GetSystemDirectoryW(Path, ARRAYSIZE(Path) - 64) || lstrlenW(File) > 40)
        return FALSE;
    lstrcatW(Path, L"\\drivers\\");
    lstrcatW(Path, File);
    return GetFileAttributesW(Path) != INVALID_FILE_ATTRIBUTES;
}

/* Deletes a key with all its subkeys (RegDeleteTreeW is 0x600+, this build
   is 0x502). TRUE if the key was there and is gone. */
static BOOL
DcRegDeleteTree(HKEY Root, PCWSTR KeyName)
{
    WCHAR Child[MAX_PATH];
    HKEY Key;

    if (RegOpenKeyExW(Root, KeyName, 0, KEY_ENUMERATE_SUB_KEYS | DELETE, &Key) != ERROR_SUCCESS)
        return FALSE;
    for (;;)
    {
        DWORD Length = ARRAYSIZE(Child);

        /* Always index 0: each pass deletes the first subkey */
        if (RegEnumKeyExW(Key, 0, Child, &Length, NULL, NULL, NULL, NULL) != ERROR_SUCCESS)
            break;
        if (!DcRegDeleteTree(Key, Child))
            break;
    }
    RegCloseKey(Key);
    return RegDeleteKeyW(Root, KeyName) == ERROR_SUCCESS;
}

/* Whether a kernel object directory entry (a symbolic link) exists */
static
BOOL
DcLinkExists(
    _In_ PCWSTR Name)
{
    UNICODE_STRING String;
    OBJECT_ATTRIBUTES Attributes;
    HANDLE Handle;

    RtlInitUnicodeString(&String, Name);
    InitializeObjectAttributes(&Attributes, &String, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (!NT_SUCCESS(NtOpenSymbolicLinkObject(&Handle, SYMBOLIC_LINK_QUERY, &Attributes)))
        return FALSE;
    NtClose(Handle);
    return TRUE;
}

/* A REG_MULTI_SZ of one string, written when it is missing */
static
BOOL
DcRegSetMultiString(
    _In_ HKEY Root,
    _In_ PCWSTR KeyName,
    _In_ PCWSTR Name,
    _In_ PCWSTR Value)
{
    WCHAR Data[MAX_PATH + 2];
    DWORD Length = lstrlenW(Value);
    BOOL Written = FALSE;
    HKEY Key;

    if (Length >= MAX_PATH ||
        RegCreateKeyExW(Root, KeyName, 0, NULL, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, NULL,
                        &Key, NULL) != ERROR_SUCCESS)
    {
        DcPrint("dcwin32: cannot open %ls\r\n", KeyName);
        return FALSE;
    }
    if (RegQueryValueExW(Key, Name, NULL, NULL, NULL, NULL) != ERROR_SUCCESS)
    {
        lstrcpyW(Data, Value);
        Data[Length + 1] = UNICODE_NULL;
        Written = (RegSetValueExW(Key, Name, 0, REG_MULTI_SZ, (const BYTE *)Data,
                                  (Length + 2) * sizeof(WCHAR)) == ERROR_SUCCESS);
        DcPrint("dcwin32: %ls\\%ls = \"%ls\"%s\r\n", KeyName, Name, Value,
                Written ? "" : " FAILED");
    }
    RegCloseKey(Key);
    return Written;
}

/* The drive letter of the G1 ATA disk's first partition with one (its
   partitions are \Device\HarddiskN\PartitionM, the disk \Device\DcG1Disk
   -> \Device\HarddiskN\DRN); 0 when there is none */
static
WCHAR
DcG1DiskLetter(VOID)
{
    WCHAR Prefix[64], Target[MAX_PATH], Drive[3] = L"C:";
    UNICODE_STRING String;
    OBJECT_ATTRIBUTES Attributes;
    HANDLE Handle;
    NTSTATUS Status;
    int Length, i;

    RtlInitUnicodeString(&String, L"\\Device\\DcG1Disk");
    InitializeObjectAttributes(&Attributes, &String, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (!NT_SUCCESS(NtOpenSymbolicLinkObject(&Handle, SYMBOLIC_LINK_QUERY, &Attributes)))
        return 0;
    String.Buffer = Prefix;
    String.Length = 0;
    String.MaximumLength = sizeof(Prefix) - 16 * sizeof(WCHAR);
    Status = NtQuerySymbolicLinkObject(Handle, &String, NULL);
    NtClose(Handle);
    if (!NT_SUCCESS(Status))
        return 0;

    /* \Device\HarddiskN\DRN -> \Device\HarddiskN\Partition */
    Length = String.Length / sizeof(WCHAR);
    while (Length > 0 && Prefix[Length - 1] != L'\\')
        Length--;
    if (!Length)
        return 0;
    Prefix[Length] = UNICODE_NULL;
    lstrcatW(Prefix, L"Partition");
    Length = lstrlenW(Prefix);

    for (; Drive[0] <= L'Z'; Drive[0]++)
    {
        if (!QueryDosDeviceW(Drive, Target, ARRAYSIZE(Target)))
            continue;
        for (i = 0; i < Length && Target[i] == Prefix[i]; i++)
            ;
        if (i == Length)
            return Drive[0];
    }
    return 0;
}

/*
 * Where smss makes the paging file at the next boot (Session Manager,
 * Memory Management, PagingFiles): C:, the boot partition (the SD card, or
 * the G1 ATA disk once the system lives there), unless Services\DcG1 has
 * PagingFile = 1 and WriteEnabled = 1: then the G1 ATA disk's partition (a
 * system that boots from the SD card pages to the faster disk). smss reads
 * the value before dcwin32 runs, so a change counts from the next boot.
 */
#define DC_MEMORY_KEY   L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management"

static
BOOL
DcPreparePagingFile(VOID)
{
    WCHAR Wanted[MAX_PATH], Current[MAX_PATH + 2];
    DWORD WriteEnabled = 0, PagingFile = 0, Size, Type;
    WCHAR Letter = L'C', G1Letter;
    BOOL Written = FALSE;
    HKEY Key;

    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, DC_SERVICES_KEY L"\\DcG1", 0,
                      KEY_QUERY_VALUE | KEY_SET_VALUE, &Key) == ERROR_SUCCESS)
    {
        Size = sizeof(WriteEnabled);
        RegQueryValueExW(Key, L"WriteEnabled", NULL, NULL, (LPBYTE)&WriteEnabled, &Size);
        Size = sizeof(PagingFile);
        if (RegQueryValueExW(Key, L"PagingFile", NULL, NULL, (LPBYTE)&PagingFile, &Size) !=
            ERROR_SUCCESS)
        {
            PagingFile = 0;
            RegSetValueExW(Key, L"PagingFile", 0, REG_DWORD, (const BYTE *)&PagingFile,
                           sizeof(PagingFile));
            Written = TRUE;
        }
        RegCloseKey(Key);
    }

    if (PagingFile)
    {
        G1Letter = DcG1DiskLetter();
        if (!WriteEnabled)
            DcPrint("dcwin32: paging file on the G1 ATA disk asked, but its writes are off "
                    "(Services\\DcG1 WriteEnabled = 0)\r\n");
        else if (!G1Letter)
            DcPrint("dcwin32: paging file on the G1 ATA disk asked, but it has no drive letter\r\n");
        else
            Letter = G1Letter;
    }

    Wanted[0] = Letter;
    lstrcpyW(Wanted + 1, L":\\pagefile.sys 16 32");

    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, DC_MEMORY_KEY, 0, NULL, 0,
                        KEY_QUERY_VALUE | KEY_SET_VALUE, NULL, &Key, NULL) != ERROR_SUCCESS)
    {
        return Written;
    }
    Size = sizeof(Current) - 2 * sizeof(WCHAR);
    ZeroMemory(Current, sizeof(Current));
    if (RegQueryValueExW(Key, L"PagingFiles", NULL, &Type, (LPBYTE)Current, &Size) !=
            ERROR_SUCCESS ||
        Type != REG_MULTI_SZ || lstrcmpiW(Current, Wanted) != 0)
    {
        Size = lstrlenW(Wanted);
        Wanted[Size + 1] = UNICODE_NULL;
        if (RegSetValueExW(Key, L"PagingFiles", 0, REG_MULTI_SZ, (const BYTE *)Wanted,
                           (Size + 2) * sizeof(WCHAR)) == ERROR_SUCCESS)
        {
            DcPrint("dcwin32: paging file from the next boot on: %ls%s\r\n", Wanted,
                    (Letter == L'C') ? "" : " (G1 ATA disk)");
            Written = TRUE;
        }
    }
    else
    {
        DcPrint("dcwin32: paging file %ls%s\r\n", Current,
                (Letter == L'C') ? "" : " (G1 ATA disk)");
    }
    RegCloseKey(Key);
    return Written;
}

/*
 * The filters of a device class (UpperFilters, LowerFilters of its class
 * key) are loaded on every device of the class, and a filter that cannot be
 * loaded fails the device. The LiveCD's keyboard, mouse and disk classes
 * name kbdclass, mouclass and partmgr, which are not on the card (dcmaple
 * is the keyboard and mouse class device itself): a value naming a driver
 * that is not in System32\drivers moves to DcUpperFilters/DcLowerFilters.
 */
static
BOOL
DcPrepareClassFilters(
    _In_ PCWSTR ClassGuid)
{
    static const PCWSTR Names[] = { L"UpperFilters", L"LowerFilters" };
    WCHAR Key[MAX_PATH], Data[256], Path[MAX_PATH], Kept[32];
    DWORD Type, Size, Index;
    PCWSTR Filter;
    BOOL Missing, Changed = FALSE;
    HKEY Class;

    lstrcpyW(Key, L"SYSTEM\\CurrentControlSet\\Control\\Class\\");
    lstrcatW(Key, ClassGuid);
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, Key, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &Class) !=
            ERROR_SUCCESS)
    {
        return FALSE;
    }
    for (Index = 0; Index < ARRAYSIZE(Names); Index++)
    {
        Size = sizeof(Data) - 2 * sizeof(WCHAR);
        ZeroMemory(Data, sizeof(Data));
        if (RegQueryValueExW(Class, Names[Index], NULL, &Type, (LPBYTE)Data, &Size) !=
                ERROR_SUCCESS ||
            (Type != REG_MULTI_SZ && Type != REG_SZ))
        {
            continue;
        }

        Missing = FALSE;
        for (Filter = Data; *Filter; Filter += lstrlenW(Filter) + 1)
        {
            if (!GetSystemDirectoryW(Path, ARRAYSIZE(Path) - 64) ||
                lstrlenW(Filter) > 40)
            {
                continue;
            }
            lstrcatW(Path, L"\\drivers\\");
            lstrcatW(Path, Filter);
            lstrcatW(Path, L".sys");
            if (GetFileAttributesW(Path) == INVALID_FILE_ATTRIBUTES)
            {
                DcPrint("dcwin32: class %ls: filter %ls not on the card\r\n", ClassGuid, Filter);
                Missing = TRUE;
            }
        }
        if (!Missing)
            continue;

        lstrcpyW(Kept, L"Dc");
        lstrcatW(Kept, Names[Index]);
        RegSetValueExW(Class, Kept, 0, Type, (const BYTE *)Data, Size);
        if (RegDeleteValueW(Class, Names[Index]) == ERROR_SUCCESS)
        {
            DcPrint("dcwin32: class %ls: %ls moved to %ls\r\n", ClassGuid, Names[Index], Kept);
            Changed = TRUE;
        }
    }
    RegCloseKey(Class);
    return Changed;
}

static
BOOL
DcPrepareDevices(VOID)
{
    PLUGPLAY_CONTROL_ENUMERATE_DEVICE_DATA Enumerate;
    WCHAR Key[MAX_PATH];
    ULONG Index;
    BOOL Changed = FALSE;
    NTSTATUS Status;
    DWORD Tick;

    /* The built-in SD card driver (\Driver\DcSd) has no service key of its
       own: the node's service needs one (a boot driver, which nothing
       loads from a file) */
    Changed |= DcRegSetDword(HKEY_LOCAL_MACHINE, DC_SERVICES_KEY L"\\DcSd", L"Type",
                             SERVICE_KERNEL_DRIVER);
    Changed |= DcRegSetDword(HKEY_LOCAL_MACHINE, DC_SERVICES_KEY L"\\DcSd", L"Start",
                             SERVICE_BOOT_START);
    Changed |= DcRegSetDword(HKEY_LOCAL_MACHINE, DC_SERVICES_KEY L"\\DcSd", L"ErrorControl",
                             SERVICE_ERROR_IGNORE);

    /* The same for the built-in G1 bus driver (\Driver\DcG1). Writing to
       the G1 ATA disk stays off until WriteEnabled is set to 1 */
    Changed |= DcRegSetDword(HKEY_LOCAL_MACHINE, DC_SERVICES_KEY L"\\DcG1", L"Type",
                             SERVICE_KERNEL_DRIVER);
    Changed |= DcRegSetDword(HKEY_LOCAL_MACHINE, DC_SERVICES_KEY L"\\DcG1", L"Start",
                             SERVICE_BOOT_START);
    Changed |= DcRegSetDword(HKEY_LOCAL_MACHINE, DC_SERVICES_KEY L"\\DcG1", L"ErrorControl",
                             SERVICE_ERROR_IGNORE);
    {
        DWORD WriteEnabled = 0;
        HKEY Service;

        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, DC_SERVICES_KEY L"\\DcG1", 0,
                          KEY_QUERY_VALUE | KEY_SET_VALUE, &Service) == ERROR_SUCCESS)
        {
            if (RegQueryValueExW(Service, L"WriteEnabled", NULL, NULL, NULL, NULL) != ERROR_SUCCESS)
            {
                RegSetValueExW(Service, L"WriteEnabled", 0, REG_DWORD, (const BYTE *)&WriteEnabled,
                               sizeof(WriteEnabled));
                DcPrint("dcwin32: G1 ATA disk writes off (Services\\DcG1 WriteEnabled = 0)\r\n");
                Changed = TRUE;
            }
            RegCloseKey(Service);
        }
    }

    for (Index = 0; Index < ARRAYSIZE(DcDeviceNodes); Index++)
    {
        const DC_DEVICE_NODE *Node = &DcDeviceNodes[Index];

        lstrcpyW(Key, DC_ENUM_KEY L"\\");
        lstrcatW(Key, Node->Instance);

        /* A device that is not there (any more): no node */
        if ((Node->Link && !DcLinkExists(Node->Link)) ||
            (Node->Driver && !DcDriverPresent(Node->Driver)))
        {
            PWSTR Last = Key + lstrlenW(Key);

            while (Last > Key && *Last != L'\\')
                Last--;
            *Last = UNICODE_NULL;
            if (DcRegDeleteTree(HKEY_LOCAL_MACHINE, Key))
            {
                DcPrint("dcwin32: %ls removed (no device)\r\n", Key);
                Changed = TRUE;
            }
            continue;
        }
        if (Node->HardwareId)
            Changed |= DcRegSetMultiString(HKEY_LOCAL_MACHINE, Key, L"HardwareID", Node->HardwareId);
        if (Node->Service)
        {
            Changed |= DcRegSetString(HKEY_LOCAL_MACHINE, Key, L"Service", REG_SZ, Node->Service,
                                      FALSE);
            Changed |= DcRegSetDword(HKEY_LOCAL_MACHINE, Key, L"ConfigFlags", 0);
        }
        Changed |= DcRegSetString(HKEY_LOCAL_MACHINE, Key, L"Class", REG_SZ, Node->Class, FALSE);
        Changed |= DcRegSetString(HKEY_LOCAL_MACHINE, Key, L"ClassGUID", REG_SZ, Node->ClassGuid,
                                  FALSE);
        Changed |= DcRegSetString(HKEY_LOCAL_MACHINE, Key, L"DeviceDesc", REG_SZ,
                                  Node->Description, FALSE);
        Changed |= DcRegSetString(HKEY_LOCAL_MACHINE, Key, L"Mfg", REG_SZ, L"Sega", FALSE);
        if (Node->DriverKey)
            Changed |= DcRegSetString(HKEY_LOCAL_MACHINE, Key, L"Driver", REG_SZ, Node->DriverKey,
                                      FALSE);
        if (Node->Service)
            Changed |= DcPrepareClassFilters(Node->ClassGuid);
    }

    /* The sound: dcaica.sys, a demand-start driver its node loads, and
       winmm's wave driver dcaica.drv (the LiveCD names none); PlaySound
       goes through the wave mapper, msacm32.drv */
    if (DcDriverPresent(L"dcaica.sys"))
    {
        Changed |= DcRegSetDword(HKEY_LOCAL_MACHINE, DC_SERVICES_KEY L"\\dcaica", L"Type",
                                 SERVICE_KERNEL_DRIVER);
        Changed |= DcRegSetDword(HKEY_LOCAL_MACHINE, DC_SERVICES_KEY L"\\dcaica", L"Start",
                                 SERVICE_DEMAND_START);
        Changed |= DcRegSetDword(HKEY_LOCAL_MACHINE, DC_SERVICES_KEY L"\\dcaica", L"ErrorControl",
                                 SERVICE_ERROR_NORMAL);
        Changed |= DcRegSetString(HKEY_LOCAL_MACHINE, DC_SERVICES_KEY L"\\dcaica", L"ImagePath",
                                  REG_EXPAND_SZ, L"system32\\drivers\\dcaica.sys", FALSE);
        Changed |= DcRegSetString(HKEY_LOCAL_MACHINE, DC_DRIVERS32_KEY, L"wave", REG_SZ,
                                  L"dcaica.drv", FALSE);
        Changed |= DcRegSetString(HKEY_LOCAL_MACHINE, DC_DRIVERS32_KEY, L"wavemapper", REG_SZ,
                                  L"msacm32.drv", TRUE);
    }

    Tick = GetTickCount();
    RtlInitUnicodeString(&Enumerate.DeviceInstance, L"HTREE\\ROOT\\0");
    Enumerate.Flags = 0;
    Status = NtPlugPlayControl(PlugPlayControlEnumerateDevice, &Enumerate, sizeof(Enumerate));
    DcPrint("dcwin32: device tree enumerated, status 0x%08lx, %lu ms\r\n", Status,
            GetTickCount() - Tick);
    return Changed;
}

/*
 * The network (boot/sh4/network/dcnet.inf): the services of dcbba.sys,
 * tcpip.sys, afd.sys and of the DHCP and DNS clients, the adapter's driver
 * key, the binding of TCP/IP and the Winsock catalogs, which ReactOS setup
 * and the network class installer write on a PC. The "network" child
 * applies it (setupapi is loaded there only), before winlogon starts the
 * services, once, and again when dcnet.inf changes. tcpip.sys and afd.sys
 * are loaded then; later boots load them by themselves (system start).
 */
#define DC_NETWORK_STAMP_VALUE  "Network"
#define DC_NETWORK_INF          L"dcnet.inf"
#define DC_NETWORK_SECTION      L"DcNetwork"

typedef BOOL (WINAPI *PDC_SETUP_INSTALL_FROM_INF_SECTION)(HWND, HINF, PCWSTR, UINT, HKEY,
                                                          PCWSTR, UINT, PVOID, PVOID, PVOID,
                                                          PVOID);

/* The "network" child; its exit code is 0 when dcnet.inf was applied */
static
ULONG
DcApplyNetworkInf(VOID)
{
    PDC_SETUP_OPEN_INF_FILE OpenInfFile;
    PDC_SETUP_CLOSE_INF_FILE CloseInfFile;
    PDC_SETUP_INSTALL_FROM_INF_SECTION InstallFromInfSection;
    HMODULE SetupApi;
    HINF Inf;
    BOOL Result;
    DWORD Error, Start = GetTickCount();

    SetupApi = LoadLibraryW(L"setupapi.dll");
    if (!SetupApi)
    {
        DcPrint("dcwin32: network: cannot load setupapi, error %lu\r\n", GetLastError());
        return 1;
    }
    OpenInfFile = (PDC_SETUP_OPEN_INF_FILE)GetProcAddress(SetupApi, "SetupOpenInfFileW");
    CloseInfFile = (PDC_SETUP_CLOSE_INF_FILE)GetProcAddress(SetupApi, "SetupCloseInfFile");
    InstallFromInfSection = (PDC_SETUP_INSTALL_FROM_INF_SECTION)GetProcAddress(SetupApi,
                                "SetupInstallFromInfSectionW");
    if (!OpenInfFile || !CloseInfFile || !InstallFromInfSection)
    {
        DcPrint("dcwin32: network: a setupapi function is missing\r\n");
        return 1;
    }

    /* \SystemRoot\inf */
    Inf = OpenInfFile(DC_NETWORK_INF, NULL, INF_STYLE_WIN4, NULL);
    if (Inf == INVALID_HANDLE_VALUE)
    {
        DcPrint("dcwin32: network: cannot open dcnet.inf, error %lu\r\n", GetLastError());
        return 1;
    }
    Result = InstallFromInfSection(NULL, Inf, DC_NETWORK_SECTION, SPINST_REGISTRY, NULL, NULL,
                                   0, NULL, NULL, NULL, NULL);
    Error = Result ? ERROR_SUCCESS : GetLastError();
    CloseInfFile(Inf);
    DcPrint("dcwin32: network: [DcNetwork] of dcnet.inf %s, error %lu, %lu ms\r\n",
            Result ? "applied" : "FAILED", Error, GetTickCount() - Start);
    return Result ? 0 : 1;
}

/* Load a driver by its service name; a driver loaded already says so */
static
VOID
DcLoadServiceDriver(
    _In_ PCWSTR Name)
{
    WCHAR Path[MAX_PATH];
    UNICODE_STRING Service;
    BOOLEAN WasEnabled;
    NTSTATUS Status;

    lstrcpyW(Path, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\");
    lstrcatW(Path, Name);
    RtlInitUnicodeString(&Service, Path);
    RtlAdjustPrivilege(SE_LOAD_DRIVER_PRIVILEGE, TRUE, FALSE, &WasEnabled);
    Status = NtLoadDriver(&Service);
    DcPrint("dcwin32: %ls %s, status 0x%08lx\r\n", Name,
            Status == STATUS_IMAGE_ALREADY_LOADED ? "loaded at boot" : "loaded now",
            (ULONG)Status);
}

static
VOID
DcPrepareNetwork(VOID)
{
    STARTUPINFOW StartupInfo = { sizeof(StartupInfo) };
    PROCESS_INFORMATION Info;
    WIN32_FILE_ATTRIBUTE_DATA Data;
    WCHAR Path[MAX_PATH + 32];
    CHAR Stamp[128];
    DWORD ExitCode = (DWORD)-1, Start;
    UINT Length;

    if (!DcDriverPresent(L"dcbba.sys") || !DcDriverPresent(L"tcpip.sys") ||
        !DcDriverPresent(L"afd.sys"))
    {
        return;
    }
    Length = GetWindowsDirectoryW(Path, MAX_PATH);
    if (!Length || Length >= MAX_PATH)
        return;
    lstrcpyW(Path + Length, L"\\inf\\" DC_NETWORK_INF);
    ZeroMemory(&Data, sizeof(Data));
    if (!GetFileAttributesExW(Path, GetFileExInfoStandard, &Data))
    {
        DcPrint("dcwin32: network drivers on the card, but no inf\\dcnet.inf\r\n");
        return;
    }
    DcStampFileTime(&Data.ftLastWriteTime);
    _snprintf(Stamp, sizeof(Stamp), "dcnet.inf %lu %08lx%08lx", Data.nFileSizeLow,
              Data.ftLastWriteTime.dwHighDateTime, Data.ftLastWriteTime.dwLowDateTime);
    Stamp[sizeof(Stamp) - 1] = ANSI_NULL;

    if (DcStampMatches(DC_NETWORK_STAMP_VALUE, Stamp))
    {
        DcPrint("dcwin32: network registry already applied\r\n");
    }
    else if (GetSystemDirectoryW(Path, MAX_PATH))
    {
        /* Not DcRun: there is no window station before winlogon, so the
           child gets no desktop, as dcwin32 itself */
        Start = GetTickCount();
        lstrcatW(Path, L"\\dcwin32.exe network");
        if (CreateProcessW(NULL, Path, NULL, NULL, FALSE, 0, NULL, NULL, &StartupInfo, &Info))
        {
            if (WaitForSingleObject(Info.hProcess, 120000) == WAIT_OBJECT_0)
                GetExitCodeProcess(Info.hProcess, &ExitCode);
            CloseHandle(Info.hThread);
            CloseHandle(Info.hProcess);
        }
        else
        {
            DcPrint("dcwin32: cannot start \"%ls\", error %lu\r\n", Path, GetLastError());
        }
        DcPrint("dcwin32: network registry: child exit code %ld, %lu ms, %lu KB free\r\n",
                (LONG)ExitCode, GetTickCount() - Start, DcFreeKb());
        if (ExitCode == 0)
            DcSaveStamp(DC_NETWORK_STAMP_VALUE, Stamp);
    }

    DcLoadServiceDriver(L"Tcpip");
    DcLoadServiceDriver(L"Afd");
}

/*
 * The card's registry, made from the LiveCD hives, as ReactOS setup leaves
 * an installed one. Nothing is written when it is done already.
 */
static
VOID
DcPrepareLogon(VOID)
{
    WCHAR Locale[16];
    BOOL Changed = FALSE, LocaleAdded;
    LONG Error;
    HKEY Key;

    DcPrepareProgramData();

    /* Setup is over: winlogon runs the setup command line (the LiveCD's
       "setup -mini") instead of a logon while SetupType is set */
    Changed |= DcRegSetDword(HKEY_LOCAL_MACHINE, DC_SETUP_KEY, L"SetupType", 0);
    Changed |= DcRegSetDword(HKEY_LOCAL_MACHINE, DC_SETUP_KEY, L"SystemSetupInProgress", 0);

    /* Automatic logon of the Administrator account (no password: the SAM
       made by samsrv sets none); no Ctrl+Alt+Del to log on, which the
       controller cannot press; the shell, as the shell key of an installed
       system names it, through dcwin32 (the name holds "explorer.exe",
       which explorer looks for to know it is the shell) */
    Changed |= DcRegSetString(HKEY_LOCAL_MACHINE, DC_WINLOGON_KEY, L"AutoAdminLogon", REG_SZ,
                              L"1", FALSE);
    Changed |= DcRegSetString(HKEY_LOCAL_MACHINE, DC_WINLOGON_KEY, L"DefaultUserName", REG_SZ,
                              L"Administrator", TRUE);
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, DC_WINLOGON_KEY, 0, KEY_QUERY_VALUE,
                      &Key) == ERROR_SUCCESS)
    {
        Error = RegQueryValueExW(Key, L"DefaultPassword", NULL, NULL, NULL, NULL);
        RegCloseKey(Key);
        if (Error == ERROR_FILE_NOT_FOUND)
        {
            Changed |= DcRegSetString(HKEY_LOCAL_MACHINE, DC_WINLOGON_KEY, L"DefaultPassword",
                                      REG_SZ, L"", FALSE);
        }
    }
    Changed |= DcRegSetDword(HKEY_LOCAL_MACHINE, DC_WINLOGON_KEY, L"DisableCAD", 1);
    Changed |= DcRegSetString(HKEY_LOCAL_MACHINE, DC_WINLOGON_KEY, L"Shell", REG_SZ,
                              DC_LOGON_SHELL, FALSE);

    Changed |= DcSetSystemProfile();

    /* The template of a new user (HKEY_USERS\.DEFAULT): the LiveCD's
       policies hide Log Off; its Desktop and Documents folders are the
       Default profile's, which the shell's defaults (%USERPROFILE%) give
       for each user; userenv writes a new user's folders into its
       "Shell Folders" key, which must exist */
    Changed |= DcRegDeleteValue(HKEY_USERS, DC_DEFAULT_POLICIES_KEY, L"NoLogoff", NULL);
    Changed |= DcRegDeleteValue(HKEY_USERS, DC_DEFAULT_POLICIES_KEY, L"StartMenuLogoff", NULL);
    Changed |= DcRegDeleteValue(HKEY_USERS, DC_DEFAULT_EXPLORER_KEY L"\\User Shell Folders",
                                L"Desktop", L"%SystemDrive%\\Users\\Default\\Desktop");
    Changed |= DcRegDeleteValue(HKEY_USERS, DC_DEFAULT_EXPLORER_KEY L"\\User Shell Folders",
                                L"Personal", L"%SystemDrive%\\Users\\Default\\Documents");
    if (RegCreateKeyExW(HKEY_USERS, DC_DEFAULT_EXPLORER_KEY L"\\Shell Folders", 0, NULL, 0,
                        KEY_QUERY_VALUE, NULL, &Key, NULL) == ERROR_SUCCESS)
    {
        RegCloseKey(Key);
    }
    DcSetSystemSounds(HKEY_USERS, L".DEFAULT\\");
    Changed |= DcRemoveKbswitch(HKEY_USERS, L".DEFAULT\\");

    /* The user's locale, which winlogon needs; the profiles made before it
       was there get it too */
    LocaleAdded = DcSetDefaultLocale(Locale);
    Changed |= LocaleAdded;

    DcSaveDefaultUserHive();
    if (LocaleAdded)
        DcRepairProfileHives(Locale);

    Changed |= DcSetComputerName();

    /* winlogon starts services.exe */
    Changed |= DcPrepareServices();
    DcPrepareNetwork();
    Changed |= DcPrepareDevices();
    Changed |= DcPreparePagingFile();

    if (Changed)
    {
        Error = RegFlushKey(HKEY_LOCAL_MACHINE);
        DcPrint("dcwin32: registry prepared for the logon, flushed, error %ld\r\n", Error);
    }
}

/*
 * Phase marks (diagnosis of the registry's persistence once winlogon runs):
 * the boot number and the last phase reached, written into the SOFTWARE and
 * SYSTEM hives and flushed at each phase; the next boot reports what the
 * card kept.
 */
static const PCSTR DcPhaseKeys[] = { "SOFTWARE\\ReactOS-DC", "SYSTEM\\ReactOS-DC" };
static DWORD DcBootNumber;

static
VOID
DcReportPhases(VOID)
{
    CHAR Value[128];
    DWORD Size, Type, Number;
    ULONG Index;
    HKEY Key;

    for (Index = 0; Index < ARRAYSIZE(DcPhaseKeys); Index++)
    {
        Value[0] = ANSI_NULL;
        Number = 0;
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, DcPhaseKeys[Index], 0, KEY_QUERY_VALUE,
                          &Key) == ERROR_SUCCESS)
        {
            Size = sizeof(Value) - 1;
            if (RegQueryValueExA(Key, "BootPhase", NULL, &Type, (LPBYTE)Value, &Size) ==
                    ERROR_SUCCESS &&
                Type == REG_SZ)
            {
                Value[Size] = ANSI_NULL;
            }
            else
            {
                Value[0] = ANSI_NULL;
            }
            Size = sizeof(Number);
            RegQueryValueExA(Key, "BootNumber", NULL, NULL, (LPBYTE)&Number, &Size);
            RegCloseKey(Key);
        }
        DcPrint("dcwin32: last phase kept in %s: \"%s\"\r\n", DcPhaseKeys[Index], Value);
        if (Number > DcBootNumber)
            DcBootNumber = Number;
    }
    DcBootNumber++;
}

static
VOID
DcMarkPhase(
    _In_ PCSTR Phase)
{
    CHAR Value[128];
    ULONG Index;
    HKEY Key;
    LONG Error = ERROR_SUCCESS;
    DWORD Size = sizeof(DcBootNumber);

    /* Another dcwin32 process (the session's shell): this boot's number */
    if (!DcBootNumber &&
        RegOpenKeyExA(HKEY_LOCAL_MACHINE, DcPhaseKeys[0], 0, KEY_QUERY_VALUE, &Key) ==
            ERROR_SUCCESS)
    {
        RegQueryValueExA(Key, "BootNumber", NULL, NULL, (LPBYTE)&DcBootNumber, &Size);
        RegCloseKey(Key);
    }

    _snprintf(Value, sizeof(Value), "boot %lu: %s, up %lu s", DcBootNumber, Phase,
              GetTickCount() / 1000);
    for (Index = 0; Index < ARRAYSIZE(DcPhaseKeys); Index++)
    {
        if (RegCreateKeyExA(HKEY_LOCAL_MACHINE, DcPhaseKeys[Index], 0, NULL, 0, KEY_SET_VALUE,
                            NULL, &Key, NULL) != ERROR_SUCCESS)
        {
            continue;
        }
        RegSetValueExA(Key, "BootPhase", 0, REG_SZ, (const BYTE *)Value, lstrlenA(Value) + 1);
        if (DcBootNumber)
        {
            RegSetValueExA(Key, "BootNumber", 0, REG_DWORD, (const BYTE *)&DcBootNumber,
                           sizeof(DcBootNumber));
        }
        RegCloseKey(Key);
    }
    Error = RegFlushKey(HKEY_LOCAL_MACHINE);
    DcPrint("dcwin32: phase \"%s\" marked, flush error %ld\r\n", Value, Error);
}

/*
 * The account rights and privileges of a workstation (who may log on, shut
 * down, back up, bypass traverse checking, ...), which setup gives from
 * the [Privilege Rights] of inf\defltwk.inf (syssetup, InstallPrivileges):
 * without them the LSA's policy database has no accounts and a user's
 * token has no privilege at all (no shut down, no traverse). Through the
 * LSA once it runs, once for each version of the file (stamp
 * AccountRights); the entries naming an account instead of a SID (the
 * Guest's deny rights) are left out, as their lookup needs the SAM names.
 */
#define DC_RIGHTS_INF           L"\\inf\\defltwk.inf"
#define DC_RIGHTS_STAMP_VALUE   "AccountRights"

static
VOID
DcGrantAccountRights(VOID)
{
    WCHAR Path[MAX_PATH + 32], Right[64], Account[128];
    WIN32_FILE_ATTRIBUTE_DATA Data;
    LSA_OBJECT_ATTRIBUTES Attributes;
    LSA_UNICODE_STRING RightString;
    LSA_HANDLE Policy = NULL;
    PDC_SETUP_OPEN_INF_FILE OpenInfFile;
    PDC_SETUP_FIND_FIRST_LINE FindFirstLine;
    PDC_SETUP_FIND_NEXT_LINE FindNextLine;
    PDC_SETUP_GET_FIELD_COUNT GetFieldCount;
    PDC_SETUP_GET_STRING_FIELD GetStringField;
    PDC_SETUP_CLOSE_INF_FILE CloseInfFile;
    INFCONTEXT Context;
    HMODULE SetupApi;
    HINF Inf;
    PSID Sid;
    CHAR Stamp[64];
    DWORD Field, Fields, Start = GetTickCount();
    ULONG Granted = 0, Failed = 0;
    NTSTATUS Status;

    if (!GetWindowsDirectoryW(Path, MAX_PATH))
        return;
    lstrcatW(Path, DC_RIGHTS_INF);
    if (!GetFileAttributesExW(Path, GetFileExInfoStandard, &Data))
    {
        DcPrint("dcwin32: no %ls, account rights not given\r\n", Path);
        return;
    }
    _snprintf(Stamp, sizeof(Stamp), "defltwk.inf %lu", Data.nFileSizeLow);
    if (DcStampMatches(DC_RIGHTS_STAMP_VALUE, Stamp))
        return;

    SetupApi = LoadLibraryW(L"setupapi.dll");
    if (!SetupApi)
        return;
    OpenInfFile = (PDC_SETUP_OPEN_INF_FILE)GetProcAddress(SetupApi, "SetupOpenInfFileW");
    FindFirstLine = (PDC_SETUP_FIND_FIRST_LINE)GetProcAddress(SetupApi, "SetupFindFirstLineW");
    FindNextLine = (PDC_SETUP_FIND_NEXT_LINE)GetProcAddress(SetupApi, "SetupFindNextLine");
    GetFieldCount = (PDC_SETUP_GET_FIELD_COUNT)GetProcAddress(SetupApi, "SetupGetFieldCount");
    GetStringField = (PDC_SETUP_GET_STRING_FIELD)GetProcAddress(SetupApi, "SetupGetStringFieldW");
    CloseInfFile = (PDC_SETUP_CLOSE_INF_FILE)GetProcAddress(SetupApi, "SetupCloseInfFile");
    if (!OpenInfFile || !FindFirstLine || !FindNextLine || !GetFieldCount || !GetStringField ||
        !CloseInfFile)
    {
        FreeLibrary(SetupApi);
        return;
    }

    Inf = OpenInfFile(Path, NULL, INF_STYLE_WIN4, NULL);
    ZeroMemory(&Attributes, sizeof(Attributes));
    Status = LsaOpenPolicy(NULL, &Attributes, POLICY_CREATE_ACCOUNT | POLICY_LOOKUP_NAMES,
                           &Policy);
    if (Inf == INVALID_HANDLE_VALUE || !NT_SUCCESS(Status))
    {
        DcPrint("dcwin32: account rights: inf %s, LsaOpenPolicy 0x%08lx\r\n",
                Inf == INVALID_HANDLE_VALUE ? "not opened" : "opened", Status);
        goto Done;
    }

    if (FindFirstLine(Inf, L"Privilege Rights", NULL, &Context))
    {
        do
        {
            if (!GetStringField(&Context, 0, Right, ARRAYSIZE(Right), NULL))
                continue;
            Fields = GetFieldCount(&Context);
            for (Field = 1; Field <= Fields; Field++)
            {
                if (!GetStringField(&Context, Field, Account, ARRAYSIZE(Account), NULL) ||
                    Account[0] != L'*' ||
                    !ConvertStringSidToSidW(Account + 1, &Sid))
                {
                    continue;
                }
                RtlInitUnicodeString((PUNICODE_STRING)&RightString, Right);
                Status = LsaAddAccountRights(Policy, Sid, &RightString, 1);
                LocalFree(Sid);
                if (NT_SUCCESS(Status))
                {
                    Granted++;
                }
                else
                {
                    DcPrint("dcwin32: %ls to %ls: 0x%08lx\r\n", Right, Account, Status);
                    Failed++;
                }
            }
        } while (FindNextLine(&Context, &Context));
    }

    DcPrint("dcwin32: account rights given from %ls: %lu, %lu failed, %lu ms\r\n", Path,
            Granted, Failed, GetTickCount() - Start);
    if (Granted && !Failed)
        DcSaveStamp(DC_RIGHTS_STAMP_VALUE, Stamp);

Done:
    if (Policy)
        LsaClose(Policy);
    if (Inf != INVALID_HANDLE_VALUE)
        CloseInfFile(Inf);
    FreeLibrary(SetupApi);
}

/* Start winlogon and wait on it (it never exits: it is a critical
   process); a report on the debug output every 10 seconds. FALSE if it
   cannot be started. */
static
BOOL
DcRunLogon(VOID)
{
    STARTUPINFOW StartupInfo = { sizeof(StartupInfo) };
    PROCESS_INFORMATION Info;
    DWORD ExitCode = 0;

    HANDLE LsaEvent;
    ULONG Reports = 0;

    DcReportPhases();
    DcSetSystemEnvironment();
    DcPrepareLogon();
    DcLoadNamedPipes();
    DcLoadCdfs();
    DcMarkPhase("registry prepared");

    /* Made here, unsignaled, as for the session of dcwin32 alone: winlogon
       opens it and lsass sets it */
    LsaEvent = CreateEventW(NULL, TRUE, FALSE, DC_LSA_ACTIVE_EVENT);

    if (!CreateProcessW(DC_WINLOGON_PATH, NULL, NULL, NULL, FALSE, 0, NULL, DC_SYSTEM32,
                        &StartupInfo, &Info))
    {
        DcPrint("dcwin32: cannot start winlogon.exe, error %lu\r\n", GetLastError());
        if (LsaEvent)
            CloseHandle(LsaEvent);
        return FALSE;
    }
    DcPrint("dcwin32: started winlogon.exe, process %lu, %lu KB free\r\n",
            Info.dwProcessId, DcFreeKb());
    CloseHandle(Info.hThread);

    if (LsaEvent)
    {
        if (WaitForSingleObject(LsaEvent, DC_SERVICES_WAIT) == WAIT_OBJECT_0)
            DcGrantAccountRights();
        else
            DcPrint("dcwin32: LSA not answering, account rights not checked\r\n");
        CloseHandle(LsaEvent);
    }

    DcMarkPhase("account rights checked");

    while (WaitForSingleObject(Info.hProcess, DC_REPORT_PERIOD) != WAIT_OBJECT_0)
    {
        DcPrint("dcwin32: up %lu s, %lu KB free\r\n", GetTickCount() / 1000, DcFreeKb());
        /* Where the memory goes once the desktop is up */
        if (++Reports == 12)
            DcCensus("2 minutes after the start of winlogon");
    }

    GetExitCodeProcess(Info.hProcess, &ExitCode);
    DcPrint("dcwin32: winlogon.exe exited, code 0x%08lx\r\n", ExitCode);
    for (;;)
    {
        Sleep(60000);
        DcPrint("dcwin32: up %lu s, %lu KB free\r\n", GetTickCount() / 1000, DcFreeKb());
    }
}

/* "dcwin32 shell": the shell of a logon session, which userinit starts
   (the Shell value of the Winlogon key) */
static
VOID
DcRunSessionShell(VOID)
{
    DcPrint("dcwin32: shell of the logon session, process %lu, %lu KB free\r\n",
            GetCurrentProcessId(), DcFreeKb());
    DcMakeTempFolders();
    DcSetSystemSounds(HKEY_CURRENT_USER, L"");
    DcRemoveKbswitch(HKEY_CURRENT_USER, L"");
    DcSetTrayIcons();
    DcSetShellIconDepth();
    DcRegisterShell();
    DcMarkPhase("session shell registered");
    DcMakeShortcuts();
    DcKeepShell(TRUE);
}

/*
 * "dcwin32 sound": the wave output through winmm (dcaica.drv on
 * dcaica.sys, through the wave mapper as programs open it): a 440 Hz tone
 * on the left, the right and both sides (22050 Hz 16-bit stereo), the same
 * as 11025 Hz 8-bit mono, then the system sounds with PlaySound. The
 * results go to the serial port.
 */
typedef UINT (WINAPI *PDC_WAVE_OUT_GET_NUM_DEVS)(VOID);
typedef MMRESULT (WINAPI *PDC_WAVE_OUT_GET_DEV_CAPS_W)(UINT_PTR, LPWAVEOUTCAPSW, UINT);
typedef MMRESULT (WINAPI *PDC_WAVE_OUT_OPEN)(LPHWAVEOUT, UINT, LPCWAVEFORMATEX, DWORD_PTR,
                                             DWORD_PTR, DWORD);
typedef MMRESULT (WINAPI *PDC_WAVE_OUT_HEADER)(HWAVEOUT, LPWAVEHDR, UINT);
typedef MMRESULT (WINAPI *PDC_WAVE_OUT_CLOSE)(HWAVEOUT);
typedef MMRESULT (WINAPI *PDC_WAVE_OUT_GET_POSITION)(HWAVEOUT, LPMMTIME, UINT);
typedef BOOL (WINAPI *PDC_PLAY_SOUND_W)(LPCWSTR, HMODULE, DWORD);

typedef struct _DC_WINMM
{
    PDC_WAVE_OUT_GET_NUM_DEVS GetNumDevs;
    PDC_WAVE_OUT_GET_DEV_CAPS_W GetDevCaps;
    PDC_WAVE_OUT_OPEN Open;
    PDC_WAVE_OUT_HEADER Prepare;
    PDC_WAVE_OUT_HEADER Write;
    PDC_WAVE_OUT_HEADER Unprepare;
    PDC_WAVE_OUT_CLOSE Close;
    PDC_WAVE_OUT_GET_POSITION GetPosition;
    PDC_PLAY_SOUND_W PlaySound;
} DC_WINMM;

#define DC_TONE_PARTS   3

/* A triangle wave at a quarter of full scale on the sides in Mask (bit 0
   left, bit 1 right) */
static
VOID
DcToneFill(
    _Out_ PBYTE Buffer,
    _In_ ULONG Frames,
    _In_ ULONG Rate,
    _In_ ULONG Channels,
    _In_ ULONG Bits,
    _In_ ULONG Mask)
{
    ULONG Period = Rate / 440, Frame, Channel, Phase;
    LONG Value, Sample;

    for (Frame = 0; Frame < Frames; Frame++)
    {
        Phase = Frame % Period;
        if (Phase < Period / 2)
            Value = -8000 + (LONG)(Phase * 32000 / Period);
        else
            Value = 8000 - (LONG)((Phase - Period / 2) * 32000 / Period);
        for (Channel = 0; Channel < Channels; Channel++)
        {
            Sample = (Channels == 1 || (Mask & (1 << Channel))) ? Value : 0;
            if (Bits == 16)
            {
                *(PSHORT)Buffer = (SHORT)Sample;
                Buffer += 2;
            }
            else
            {
                *Buffer++ = (BYTE)((Sample >> 8) + 128);
            }
        }
    }
}

static
VOID
DcPlayTone(
    _In_ const DC_WINMM *Mm,
    _In_ ULONG Rate,
    _In_ ULONG Channels,
    _In_ ULONG Bits)
{
    static const ULONG Masks[DC_TONE_PARTS] = { 1, 2, 3 };
    ULONG FrameBytes = Channels * Bits / 8, Frames = Rate / 2, Part, Done, Start;
    WAVEHDR Headers[DC_TONE_PARTS];
    WAVEFORMATEX Format;
    HWAVEOUT Wave;
    MMRESULT Result;
    MMTIME Time;
    HANDLE Event;
    PBYTE Buffer;

    Format.wFormatTag = WAVE_FORMAT_PCM;
    Format.nChannels = (WORD)Channels;
    Format.nSamplesPerSec = Rate;
    Format.nAvgBytesPerSec = Rate * FrameBytes;
    Format.nBlockAlign = (WORD)FrameBytes;
    Format.wBitsPerSample = (WORD)Bits;
    Format.cbSize = 0;

    Event = CreateEventW(NULL, FALSE, FALSE, NULL);
    Buffer = HeapAlloc(GetProcessHeap(), 0, Frames * FrameBytes * DC_TONE_PARTS);
    if (!Event || !Buffer)
    {
        DcPrint("dcwin32: sound: no memory for the tone\r\n");
        goto Cleanup;
    }

    Result = Mm->Open(&Wave, WAVE_MAPPER, &Format, (DWORD_PTR)Event, 0, CALLBACK_EVENT);
    DcPrint("dcwin32: sound: %lu Hz %lu-bit %s: waveOutOpen %u\r\n", Rate, Bits,
            (Channels == 2) ? "stereo" : "mono", Result);
    if (Result != MMSYSERR_NOERROR)
        goto Cleanup;

    Start = GetTickCount();
    for (Part = 0; Part < DC_TONE_PARTS; Part++)
    {
        ZeroMemory(&Headers[Part], sizeof(Headers[Part]));
        Headers[Part].lpData = (LPSTR)(Buffer + Part * Frames * FrameBytes);
        Headers[Part].dwBufferLength = Frames * FrameBytes;
        DcToneFill((PBYTE)Headers[Part].lpData, Frames, Rate, Channels, Bits, Masks[Part]);
        Result = Mm->Prepare(Wave, &Headers[Part], sizeof(WAVEHDR));
        if (Result == MMSYSERR_NOERROR)
            Result = Mm->Write(Wave, &Headers[Part], sizeof(WAVEHDR));
        if (Result != MMSYSERR_NOERROR)
            DcPrint("dcwin32: sound: part %lu: error %u\r\n", Part, Result);
    }

    /* The headers come back as the driver takes their data */
    do
    {
        WaitForSingleObject(Event, 200);
        for (Part = 0, Done = 0; Part < DC_TONE_PARTS; Part++)
        {
            if (Headers[Part].dwFlags & WHDR_DONE)
                Done++;
        }
    } while (Done < DC_TONE_PARTS && GetTickCount() - Start < 10000);

    Time.wType = TIME_BYTES;
    Time.u.cb = 0;
    Result = Mm->GetPosition(Wave, &Time, sizeof(Time));
    DcPrint("dcwin32: sound: %lu of %u parts back after %lu ms, position %u (%lu bytes), "
            "%lu bytes sent\r\n", Done, DC_TONE_PARTS, GetTickCount() - Start, Result,
            Time.u.cb, Frames * FrameBytes * DC_TONE_PARTS);

    /* What the driver holds plays out after the close */
    Sleep(400);
    for (Part = 0; Part < DC_TONE_PARTS; Part++)
        Mm->Unprepare(Wave, &Headers[Part], sizeof(WAVEHDR));
    Result = Mm->Close(Wave);
    DcPrint("dcwin32: sound: waveOutClose %u\r\n", Result);
    Sleep(500);

Cleanup:
    if (Buffer)
        HeapFree(GetProcessHeap(), 0, Buffer);
    if (Event)
        CloseHandle(Event);
}

static
VOID
DcRunSoundTest(VOID)
{
    static const PCWSTR Sounds[] = { L"ReactOS_Notify.wav", L"ReactOS_Startup.wav" };
    WCHAR Path[MAX_PATH];
    WAVEOUTCAPSW Caps;
    MMRESULT Result;
    DC_WINMM Mm;
    HMODULE Winmm;
    ULONG Index, Start;
    BOOL Played;

    DcPrint("dcwin32: sound test, process %lu\r\n", GetCurrentProcessId());
    Winmm = LoadLibraryW(L"winmm.dll");
    if (!Winmm)
    {
        DcPrint("dcwin32: sound: no winmm.dll, error %lu\r\n", GetLastError());
        return;
    }
    Mm.GetNumDevs = (PDC_WAVE_OUT_GET_NUM_DEVS)GetProcAddress(Winmm, "waveOutGetNumDevs");
    Mm.GetDevCaps = (PDC_WAVE_OUT_GET_DEV_CAPS_W)GetProcAddress(Winmm, "waveOutGetDevCapsW");
    Mm.Open = (PDC_WAVE_OUT_OPEN)GetProcAddress(Winmm, "waveOutOpen");
    Mm.Prepare = (PDC_WAVE_OUT_HEADER)GetProcAddress(Winmm, "waveOutPrepareHeader");
    Mm.Write = (PDC_WAVE_OUT_HEADER)GetProcAddress(Winmm, "waveOutWrite");
    Mm.Unprepare = (PDC_WAVE_OUT_HEADER)GetProcAddress(Winmm, "waveOutUnprepareHeader");
    Mm.Close = (PDC_WAVE_OUT_CLOSE)GetProcAddress(Winmm, "waveOutClose");
    Mm.GetPosition = (PDC_WAVE_OUT_GET_POSITION)GetProcAddress(Winmm, "waveOutGetPosition");
    Mm.PlaySound = (PDC_PLAY_SOUND_W)GetProcAddress(Winmm, "PlaySoundW");
    if (!Mm.GetNumDevs || !Mm.GetDevCaps || !Mm.Open || !Mm.Prepare || !Mm.Write ||
        !Mm.Unprepare || !Mm.Close || !Mm.GetPosition || !Mm.PlaySound)
    {
        DcPrint("dcwin32: sound: winmm functions missing\r\n");
        FreeLibrary(Winmm);
        return;
    }

    DcPrint("dcwin32: sound: %u wave output device(s)\r\n", Mm.GetNumDevs());
    ZeroMemory(&Caps, sizeof(Caps));
    Result = Mm.GetDevCaps(0, &Caps, sizeof(Caps));
    DcPrint("dcwin32: sound: device 0 \"%ls\", formats 0x%lx, channels %u, support 0x%lx, "
            "error %u\r\n", Caps.szPname, Caps.dwFormats, Caps.wChannels, Caps.dwSupport,
            Result);

    DcPlayTone(&Mm, 22050, 2, 16);
    DcPlayTone(&Mm, 11025, 1, 8);

    for (Index = 0; Index < ARRAYSIZE(Sounds); Index++)
    {
        if (!GetWindowsDirectoryW(Path, ARRAYSIZE(Path) - 64))
            break;
        lstrcatW(Path, L"\\Media\\");
        lstrcatW(Path, Sounds[Index]);
        Start = GetTickCount();
        Played = Mm.PlaySound(Path, NULL, SND_FILENAME | SND_SYNC | SND_NODEFAULT);
        DcPrint("dcwin32: sound: PlaySound %ls: %s, %lu ms\r\n", Sounds[Index],
                Played ? "played" : "failed", GetTickCount() - Start);
    }

    FreeLibrary(Winmm);
    DcPrint("dcwin32: sound test done\r\n");
}

/* "dcwin32 tests": the bring-up tests, and the test window until it is
   closed */
static
VOID
DcRunTests(VOID)
{
    HWND Window;
    MSG Message;

    DcPrint("dcwin32: tests, process %lu\r\n", GetCurrentProcessId());
    DcCensus("at the start of the tests");
    DcTestSystem();
    DcTestFiles();
    /* DcTestWrite (boot counter, 64 KB file) and the DLL tests (comctl32
       to shlwapi) passed on the console */
    (void)DcTestWrite;
    (void)DcTestCommonControls;
    (void)DcTestAtl;
    (void)DcTestCom;
    (void)DcTestShell;
    (void)DcStartConsole;
    DcTestResources();
    DcTestThread();
    DcTestProcess();
    DcTestGuiDlls();
    DcPrint("dcwin32: tests done\r\n");

    /* Input: the window shows what is typed and clicked; a timer reports
       every 10 seconds */
    Window = DcTestWindow();
    if (!Window)
        return;
    SetTimer(Window, 1, DC_REPORT_PERIOD, NULL);
    DcPrint("dcwin32: waiting for input\r\n");
    while (GetMessageW(&Message, NULL, 0, 0) > 0)
    {
        TranslateMessage(&Message);
        DispatchMessageW(&Message);
    }
    DcPrint("dcwin32: test window closed\r\n");
}

/*
 * The display at 16 bits per pixel by default (Stage 6b): set once, by the
 * first start of a build that has the mode, on a registry that already
 * holds 32 (dreamcast.inf only fills a new one). From then on the user
 * picks the depth in Display Properties, or DefaultSettings.BitsPerPel.
 */
static
VOID
DcSetDisplayDepth(VOID)
{
    DWORD Done = 0, Type, Size = sizeof(Done);
    HKEY Key;

    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\ReactOS-DC", 0, NULL, 0,
                        KEY_QUERY_VALUE | KEY_SET_VALUE, NULL, &Key, NULL) != ERROR_SUCCESS)
        return;
    if (RegQueryValueExW(Key, L"DisplayDepthSet", NULL, &Type, (LPBYTE)&Done, &Size) !=
            ERROR_SUCCESS || Type != REG_DWORD || Size != sizeof(Done) || Done < 1)
    {
        DcRegSetDword(HKEY_LOCAL_MACHINE,
                      L"SYSTEM\\CurrentControlSet\\Services\\dcvideo\\Device0",
                      L"DefaultSettings.BitsPerPel", 16);
        Done = 1;
        RegSetValueExW(Key, L"DisplayDepthSet", 0, REG_DWORD, (const BYTE *)&Done,
                       sizeof(Done));
        DcPrint("dcwin32: display set to 16 bits per pixel (once)\r\n");
    }
    RegCloseKey(Key);
}

/*
 * "dcwin32 gdibench", started by hand on the desktop: times the drawing
 * operations the desktop is made of, on the screen DC, and writes them to
 * the debug output. Draws over the screen, then has it all repainted.
 */
static LARGE_INTEGER DcBenchFrequency;

/* Processor time of this thread (kernel and user), 100 ns units */
static ULONGLONG DcBenchCpuStart, DcBenchCpu;

static
ULONGLONG
DcBenchThreadTime(VOID)
{
    FILETIME Creation, Exit, Kernel, User;

    if (!GetThreadTimes(GetCurrentThread(), &Creation, &Exit, &Kernel, &User))
        return 0;
    return (((ULONGLONG)Kernel.dwHighDateTime << 32) | Kernel.dwLowDateTime) +
           (((ULONGLONG)User.dwHighDateTime << 32) | User.dwLowDateTime);
}

static
ULONGLONG
DcBenchStart(VOID)
{
    LARGE_INTEGER Now;

    GdiFlush();
    DcBenchCpuStart = DcBenchThreadTime();
    QueryPerformanceCounter(&Now);
    return Now.QuadPart;
}

/* Microseconds since Start, after the batched calls are done */
static
ULONG
DcBenchUs(
    _In_ ULONGLONG Start)
{
    LARGE_INTEGER Now;

    GdiFlush();
    QueryPerformanceCounter(&Now);
    DcBenchCpu = DcBenchThreadTime() - DcBenchCpuStart;
    return (ULONG)(((ULONGLONG)Now.QuadPart - Start) * 1000000 / DcBenchFrequency.QuadPart);
}

static
VOID
DcBenchReport(
    _In_ PCSTR Name,
    _In_ ULONG Count,
    _In_ ULONG Us,
    _In_ ULONG BytesEach)
{
    ULONG Each = Count ? Us / Count : 0;
    ULONG KbPerS = 0, Cpu = 0;

    if (Us)
    {
        KbPerS = (ULONG)((ULONGLONG)BytesEach * Count * 1000000 / 1024 / Us);
        /* Thread times advance by clock ticks (10 ms) */
        Cpu = (ULONG)(DcBenchCpu / 10 * 100 / Us);
    }
    DcPrint("dcwin32: gdibench %-28s %5lu x %7lu us = %8lu us (%lu KB/s), this thread %lu%%\r\n",
            Name, Count, Each, Us, KbPerS, Cpu);
}

/*
 * The profile of a gdibench run: where the processor was, every half
 * millisecond, in any thread (NtCreateProfile, system wide; the HAL
 * samples with TMU2). One profile per module of interest, 256-byte
 * buckets, and one of the whole address space for the totals.
 */
#define DC_PROFILE_MAX          12
#define DC_PROFILE_SHIFT        8
#define DC_PROFILE_TOP          32

/* Buckets listed per test: 12, or 30 in the fine profiles */
static ULONG DcProfileTop = 12;

typedef struct _DC_PROFILE
{
    CHAR Name[16];
    ULONG_PTR Base;
    ULONG Size;
    ULONG Shift;
    ULONG Buckets;
    PULONG Buffer;
    HANDLE Handle;
} DC_PROFILE;

static DC_PROFILE DcProfiles[DC_PROFILE_MAX];
static ULONG DcProfileCount;

static
VOID
DcProfileAdd(
    _In_ PCSTR Name,
    _In_ ULONG_PTR Base,
    _In_ ULONG Size,
    _In_ ULONG Shift)
{
    DC_PROFILE *Profile;
    ULONG Buckets, i;
    NTSTATUS Status;

    if (DcProfileCount >= DC_PROFILE_MAX || !Size)
        return;
    /* hal.dll is in the kernel's image */
    for (i = 0; Base && i < DcProfileCount; i++)
    {
        if (DcProfiles[i].Base == Base)
            return;
    }
    Profile = &DcProfiles[DcProfileCount];
    Buckets = (ULONG)((((ULONGLONG)Size) + (1ULL << Shift) - 1) >> Shift);
    Profile->Buffer = VirtualAlloc(NULL, Buckets * sizeof(ULONG), MEM_COMMIT | MEM_RESERVE,
                                   PAGE_READWRITE);
    if (!Profile->Buffer)
        return;
    Status = NtCreateProfile(&Profile->Handle, NULL, (PVOID)Base, Size, Shift,
                             Profile->Buffer, Buckets * sizeof(ULONG), ProfileTime, 1);
    if (!NT_SUCCESS(Status))
    {
        DcPrint("dcwin32: gdibench: no profile of %s (%08lx, %lu bytes), status %08lx\r\n",
                Name, (ULONG)Base, Size, Status);
        VirtualFree(Profile->Buffer, 0, MEM_RELEASE);
        Profile->Buffer = NULL;
        return;
    }
    lstrcpynA(Profile->Name, Name, sizeof(Profile->Name));
    Profile->Base = Base;
    Profile->Size = Size;
    Profile->Shift = Shift;
    Profile->Buckets = Buckets;
    DcProfileCount++;
}

/*
 * The bucket size of a module, as a shift; 0 leaves it out. The fine
 * profiles keep to the modules of a GDI call: win32k and gdi32 in 64-byte
 * buckets, ntoskrnl and ntdll in 128-byte ones (about 170 KB of buffers,
 * locked while the profile runs).
 */
static
ULONG
DcProfileShift(
    _In_ PCSTR Name,
    _In_ BOOLEAN Fine)
{
    if (!Fine)
        return DC_PROFILE_SHIFT;
    if (lstrcmpiA(Name, "win32k.sys") == 0 || lstrcmpiA(Name, "gdi32.dll") == 0)
        return 6;
    if (lstrcmpiA(Name, "ntoskrnl.exe") == 0 || lstrcmpiA(Name, "ntdll.dll") == 0)
        return 7;
    return 0;
}

static
VOID
DcProfileBegin(
    _In_ BOOLEAN Fine)
{
    static const PCSTR KernelModules[] =
        { "ntoskrnl.exe", "hal.dll", "win32k.sys", "framebuf.dll", "ftfd.dll" };
    static const PCSTR UserModules[] =
        { "ntdll.dll", "kernel32.dll", "gdi32.dll", "user32.dll", "comctl32.dll" };
    PRTL_PROCESS_MODULES Modules;
    BOOLEAN Enabled;
    NTSTATUS Status;
    ULONG i, j;

    Status = RtlAdjustPrivilege(SE_SYSTEM_PROFILE_PRIVILEGE, TRUE, FALSE, &Enabled);
    if (!NT_SUCCESS(Status))
    {
        DcPrint("dcwin32: gdibench: no profile privilege, status %08lx\r\n", Status);
        return;
    }

    /* The totals: user space, and the kernel's P1 and P3 areas */
    DcProfileAdd("(everything)", 0, 0xFFFFFFFF, 28);

    Modules = VirtualAlloc(NULL, 0x10000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (Modules &&
        NT_SUCCESS(NtQuerySystemInformation(SystemModuleInformation, Modules, 0x10000, NULL)))
    {
        for (i = 0; i < Modules->NumberOfModules; i++)
        {
            PRTL_PROCESS_MODULE_INFORMATION Module = &Modules->Modules[i];
            PCSTR File = (PCSTR)Module->FullPathName + Module->OffsetToFileName;

            for (j = 0; j < ARRAYSIZE(KernelModules); j++)
            {
                if (lstrcmpiA(File, KernelModules[j]) == 0 &&
                    DcProfileShift(KernelModules[j], Fine))
                    DcProfileAdd(KernelModules[j], (ULONG_PTR)Module->ImageBase,
                                 Module->ImageSize, DcProfileShift(KernelModules[j], Fine));
            }
        }
    }
    if (Modules)
        VirtualFree(Modules, 0, MEM_RELEASE);

    for (j = 0; j < ARRAYSIZE(UserModules); j++)
    {
        HMODULE Module = GetModuleHandleA(UserModules[j]);
        PIMAGE_NT_HEADERS Headers;

        if (!Module || !DcProfileShift(UserModules[j], Fine))
            continue;
        Headers = (PIMAGE_NT_HEADERS)((PUCHAR)Module + ((PIMAGE_DOS_HEADER)Module)->e_lfanew);
        DcProfileAdd(UserModules[j], (ULONG_PTR)Module, Headers->OptionalHeader.SizeOfImage,
                     DcProfileShift(UserModules[j], Fine));
    }

    /* Every half millisecond, or every 0.1 ms for the fine profiles; each
       test starts and stops them */
    NtSetIntervalProfile(Fine ? 1000 : 5000, ProfileTime);
    DcProfileTop = Fine ? 30 : 12;
    DcPrint("dcwin32: gdibench: %lu profiles, %lu KB free\r\n", DcProfileCount, DcFreeKb());
}

static
VOID
DcProfileStart(VOID)
{
    NTSTATUS Status;
    ULONG i;

    for (i = 0; i < DcProfileCount; i++)
    {
        RtlZeroMemory(DcProfiles[i].Buffer, DcProfiles[i].Buckets * sizeof(ULONG));
        Status = NtStartProfile(DcProfiles[i].Handle);
        if (!NT_SUCCESS(Status))
            DcPrint("dcwin32: gdibench: profile of %s not started, status %08lx\r\n",
                    DcProfiles[i].Name, Status);
    }
}

/* The profile of one test: its samples by module, and its busiest buckets */
/* win32k's report of its font work since the last one (freetype.c,
   FtSh4TextEscape): 0 report, 1 realization cache on, 2 off, 3 start again */
#define DC_TEXT_ESCAPE 0x53480001
static
VOID
DcTextReport(
    _In_ INT Command)
{
    ExtEscape(NULL, DC_TEXT_ESCAPE, Command, NULL, 0, NULL);
}

static
VOID
DcProfileStop(
    _In_ PCSTR Test)
{
    static const PCSTR Areas[16] =
        { "user", "user", "user", "user", "user", "user", "user", "user",
          "P1", "P1", "P2", "P2", "P3", "P3", "P4", "P4" };
    struct
    {
        ULONG Count;
        ULONG Profile;
        ULONG Bucket;
    } Top[DC_PROFILE_TOP];
    CHAR Line[256];
    ULONG i, j, k, Total = 0, User = 0, Covered = 0, Sum, Length;

    if (!DcProfileCount)
        return;
    for (i = 0; i < DcProfileCount; i++)
        NtStopProfile(DcProfiles[i].Handle);

    /* Totals from the whole address space */
    if (lstrcmpA(DcProfiles[0].Name, "(everything)") == 0)
    {
        for (i = 0; i < DcProfiles[0].Buckets; i++)
        {
            Total += DcProfiles[0].Buffer[i];
            if (Areas[i][0] == 'u')
                User += DcProfiles[0].Buffer[i];
        }
    }
    if (!Total)
        Total = 1;

    /* Per module, on one line */
    Length = wsprintfA(Line, "dcwin32: profile %s: %lu samples, user %lu", Test, Total, User);
    for (i = 1; i < DcProfileCount; i++)
    {
        Sum = 0;
        for (j = 0; j < DcProfiles[i].Buckets; j++)
            Sum += DcProfiles[i].Buffer[j];
        Covered += Sum;
        if (Sum && Length < sizeof(Line) - 40)
            Length += wsprintfA(Line + Length, ", %s %lu", DcProfiles[i].Name, Sum);
    }
    if (Length < sizeof(Line) - 40)
        wsprintfA(Line + Length, ", elsewhere %lu", Total > Covered ? Total - Covered : 0);
    DcPrint("%s\r\n", Line);

    /* The busiest buckets */
    RtlZeroMemory(Top, sizeof(Top));
    for (i = 1; i < DcProfileCount; i++)
    {
        for (j = 0; j < DcProfiles[i].Buckets; j++)
        {
            ULONG Count = DcProfiles[i].Buffer[j];

            if (Count <= Top[DcProfileTop - 1].Count)
                continue;
            for (k = DcProfileTop - 1; k > 0 && Top[k - 1].Count < Count; k--)
                Top[k] = Top[k - 1];
            Top[k].Count = Count;
            Top[k].Profile = i;
            Top[k].Bucket = j;
        }
    }
    for (k = 0; k < DcProfileTop && Top[k].Count; k++)
    {
        DC_PROFILE *Profile = &DcProfiles[Top[k].Profile];

        DcPrint("dcwin32: profile %s %2lu %-12s +%06lx %5lu %3lu%%\r\n",
                Test, k + 1, Profile->Name, Top[k].Bucket << Profile->Shift,
                Top[k].Count, Top[k].Count * 100 / Total);
    }
}

static
VOID
DcProfileEnd(VOID)
{
    ULONG i;

    for (i = 0; i < DcProfileCount; i++)
    {
        NtClose(DcProfiles[i].Handle);
        VirtualFree(DcProfiles[i].Buffer, 0, MEM_RELEASE);
    }
    DcProfileCount = 0;
}

/* A 32x32 icon with an alpha channel: a disc with soft edges */
static
HICON
DcBenchAlphaIcon(VOID)
{
    BITMAPINFO Info;
    ICONINFO IconInfo;
    HBITMAP Color, Mask;
    PULONG Bits;
    HICON Icon;
    LONG x, y;

    ZeroMemory(&Info, sizeof(Info));
    Info.bmiHeader.biSize = sizeof(Info.bmiHeader);
    Info.bmiHeader.biWidth = 32;
    Info.bmiHeader.biHeight = 32;
    Info.bmiHeader.biPlanes = 1;
    Info.bmiHeader.biBitCount = 32;
    Info.bmiHeader.biCompression = BI_RGB;
    Color = CreateDIBSection(NULL, &Info, DIB_RGB_COLORS, (PVOID *)&Bits, NULL, 0);
    if (!Color)
        return NULL;
    for (y = 0; y < 32; y++)
    {
        for (x = 0; x < 32; x++)
        {
            LONG d2 = (x - 16) * (x - 16) + (y - 16) * (y - 16);
            ULONG Alpha = (d2 < 144) ? 255 : (d2 < 256) ? (ULONG)(255 * (256 - d2) / 112) : 0;

            Bits[y * 32 + x] = (Alpha << 24) | ((0x30 * Alpha / 255) << 16) |
                               ((0x90 * Alpha / 255) << 8) | (0xE0 * Alpha / 255);
        }
    }
    Mask = CreateBitmap(32, 32, 1, 1, NULL);
    ZeroMemory(&IconInfo, sizeof(IconInfo));
    IconInfo.fIcon = TRUE;
    IconInfo.hbmColor = Color;
    IconInfo.hbmMask = Mask;
    Icon = CreateIconIndirect(&IconInfo);
    DeleteObject(Color);
    if (Mask)
        DeleteObject(Mask);
    return Icon;
}

/*
 * "dcwin32 sdtest", started by hand: the SD card speed, measured the way
 * DreamShell's speed test does it: 512 KB read raw from the start of the
 * first partition, then a 2 MB file written and read back 256 KB at a time
 * on the card's volume, unbuffered so that every byte goes to the card.
 * Each test runs with the driver's earlier transfers, then with the fast
 * ones, with a profile and the driver's counters. The results also come up
 * in a message box: with the card on the serial port there is no serial
 * output.
 */
#define DC_SD_RAW_BYTES     (512 * 1024)
#define DC_SD_FILE_BYTES    (2 * 1024 * 1024)
#define DC_SD_FILE_BUFFER   (256 * 1024)

static HANDLE DcSdDisk;
static CHAR DcSdSummary[1024];

static
BOOLEAN
DcSdTestControl(
    _In_ ULONG Command,
    _Out_ PDCSD_STATISTICS Statistics)
{
    IO_STATUS_BLOCK Io;

    return NT_SUCCESS(NtDeviceIoControlFile(DcSdDisk, NULL, NULL, NULL, &Io, IOCTL_DCSD_CONTROL,
                                            &Command, sizeof(Command),
                                            Statistics, sizeof(*Statistics)));
}

static
VOID
DcSdTestReport(
    _In_ PCSTR Test,
    _In_ ULONG Bytes,
    _In_ ULONG Us,
    _In_ BOOL Ok,
    _In_ ULONG Error)
{
    DCSD_STATISTICS Statistics;
    ULONG Rate = Us ? (ULONG)(((ULONGLONG)Bytes * 1000000 / 1024) / Us) : 0;
    SIZE_T Used = lstrlenA(DcSdSummary);

    DcProfileStop(Test);
    if (!Ok)
    {
        DcPrint("dcwin32: sdtest %-28s failed, error %lu (0x%08lx)\r\n", Test, Error, Error);
        if (Used + 64 < sizeof(DcSdSummary))
            wsprintfA(DcSdSummary + Used, "%s: failed (%lu)\n", Test, Error);
        return;
    }

    DcPrint("dcwin32: sdtest %-28s %5lu KB in %5lu ms = %5lu KB/s, this thread %lu%%\r\n",
            Test, Bytes / 1024, Us / 1000, Rate,
            Us ? (ULONG)((DcBenchCpu / 10) * 100 / Us) : 0);
    if (DcSdTestControl(DCSD_CONTROL_QUERY, &Statistics))
    {
        DcPrint("dcwin32: sdtest driver: %lu reads (%lu sectors) %lu ms, %lu writes (%lu sectors) "
                "%lu ms, %lu commands, %lu retries, DMA %s\r\n",
                Statistics.Reads, Statistics.ReadSectors, Statistics.ReadUs / 1000,
                Statistics.Writes, Statistics.WriteSectors, Statistics.WriteUs / 1000,
                Statistics.Commands, Statistics.Retries, Statistics.Dma ? "on" : "off");
    }
    if (Used + 64 < sizeof(DcSdSummary))
        wsprintfA(DcSdSummary + Used, "%s: %lu KB/s (%lu ms)\n", Test, Rate, Us / 1000);
}

static
VOID
DcRunSdTest(VOID)
{
    static const PCSTR Modes[2] = { "earlier", "fast" };
    UNICODE_STRING Name = RTL_CONSTANT_STRING(L"\\Device\\Harddisk0\\Partition0");
    OBJECT_ATTRIBUTES Attributes;
    IO_STATUS_BLOCK Io;
    DCSD_STATISTICS Statistics;
    LARGE_INTEGER Offset;
    PUCHAR Buffer;
    ULONG Pass, Done, Us, PartitionStart = 0, WasFast;
    ULONGLONG Begin;
    CHAR Drive[3] = "C:", Target[MAX_PATH], Path[MAX_PATH] = "", Test[64];
    HANDLE File;
    NTSTATUS Status;
    DWORD Moved, Error;
    BOOL Ok;

    QueryPerformanceFrequency(&DcBenchFrequency);
    DcSdSummary[0] = 0;

    InitializeObjectAttributes(&Attributes, &Name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    Status = NtOpenFile(&DcSdDisk, FILE_READ_DATA | SYNCHRONIZE, &Attributes, &Io,
                        FILE_SHARE_READ | FILE_SHARE_WRITE,
                        FILE_SYNCHRONOUS_IO_NONALERT | FILE_NO_INTERMEDIATE_BUFFERING);
    if (!NT_SUCCESS(Status))
    {
        DcPrint("dcwin32: sdtest: disk 0 not opened, status %08lx\r\n", Status);
        MessageBoxA(NULL, "No disk 0 (no SD card?)", "dcwin32 sdtest", MB_OK | MB_ICONERROR);
        return;
    }
    if (!DcSdTestControl(DCSD_CONTROL_QUERY, &Statistics))
    {
        DcPrint("dcwin32: sdtest: disk 0 is not the SD card\r\n");
        MessageBoxA(NULL, "Disk 0 is not the SD card", "dcwin32 sdtest", MB_OK | MB_ICONERROR);
        NtClose(DcSdDisk);
        return;
    }
    WasFast = Statistics.Fast;

    Buffer = VirtualAlloc(NULL, DC_SD_RAW_BYTES, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!Buffer)
    {
        DcPrint("dcwin32: sdtest: no 512 KB buffer, %lu KB free\r\n", DcFreeKb());
        NtClose(DcSdDisk);
        return;
    }

    /* The first partition, from the partition table */
    Offset.QuadPart = 0;
    Status = NtReadFile(DcSdDisk, NULL, NULL, NULL, &Io, Buffer, 512, &Offset, NULL);
    if (NT_SUCCESS(Status) && Buffer[510] == 0x55 && Buffer[511] == 0xAA)
    {
        PartitionStart = Buffer[454] | (Buffer[455] << 8) | (Buffer[456] << 16) |
                         ((ULONG)Buffer[457] << 24);
    }

    /* The card's volume: the drive letter of its first partition */
    for (Drive[0] = 'C'; Drive[0] <= 'Z'; Drive[0]++)
    {
        if (QueryDosDeviceA(Drive, Target, sizeof(Target)) &&
            lstrcmpiA(Target, "\\Device\\Harddisk0\\Partition1") == 0)
        {
            wsprintfA(Path, "%s\\dcsdtest.tmp", Drive);
            break;
        }
    }

    DcPrint("dcwin32: sdtest: SD card on the %s, DMA %s, CRC %s, partition 1 at sector %lu, "
            "test file %s, %lu KB free\r\n",
            Statistics.Port ? "SCIF" : "SCI", Statistics.Dma ? "on" : "off",
            Statistics.Crc ? "checked" : "unchecked", PartitionStart,
            Path[0] ? Path : "none (no drive letter)", DcFreeKb());
    wsprintfA(DcSdSummary, "SD card on the %s\n\n", Statistics.Port ? "SCIF" : "SCI");

    DcProfileBegin(FALSE);

    for (Pass = 0; Pass < 2; Pass++)
    {
        DcSdTestControl(Pass ? DCSD_CONTROL_FAST_ON : DCSD_CONTROL_FAST_OFF, &Statistics);

        /* SD IO read: 512 KB in one request */
        DcSdTestControl(DCSD_CONTROL_RESET, &Statistics);
        wsprintfA(Test, "SD IO read, %s", Modes[Pass]);
        DcProfileStart();
        Begin = DcBenchStart();
        Offset.QuadPart = (ULONGLONG)PartitionStart * 512;
        Status = NtReadFile(DcSdDisk, NULL, NULL, NULL, &Io, Buffer, DC_SD_RAW_BYTES, &Offset, NULL);
        Us = DcBenchUs(Begin);
        DcSdTestReport(Test, DC_SD_RAW_BYTES, Us, NT_SUCCESS(Status), (ULONG)Status);

        if (!Path[0])
            continue;

        /* File system write: 2 MB, 256 KB a call */
        File = CreateFileA(Path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_FLAG_NO_BUFFERING, NULL);
        Error = GetLastError();
        DcSdTestControl(DCSD_CONTROL_RESET, &Statistics);
        wsprintfA(Test, "File system write, %s", Modes[Pass]);
        DcProfileStart();
        Begin = DcBenchStart();
        Ok = (File != INVALID_HANDLE_VALUE);
        for (Done = 0; Ok && Done < DC_SD_FILE_BYTES; Done += DC_SD_FILE_BUFFER)
        {
            Ok = WriteFile(File, Buffer, DC_SD_FILE_BUFFER, &Moved, NULL) &&
                 Moved == DC_SD_FILE_BUFFER;
            if (!Ok)
                Error = GetLastError();
        }
        Us = DcBenchUs(Begin);
        if (File != INVALID_HANDLE_VALUE)
            CloseHandle(File);
        DcSdTestReport(Test, DC_SD_FILE_BYTES, Us, Ok, Error);

        /* File system read: the same 2 MB back */
        File = CreateFileA(Path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                           FILE_FLAG_NO_BUFFERING, NULL);
        Error = GetLastError();
        DcSdTestControl(DCSD_CONTROL_RESET, &Statistics);
        wsprintfA(Test, "File system read, %s", Modes[Pass]);
        DcProfileStart();
        Begin = DcBenchStart();
        Ok = (File != INVALID_HANDLE_VALUE);
        for (Done = 0; Ok && Done < DC_SD_FILE_BYTES; Done += DC_SD_FILE_BUFFER)
        {
            Ok = ReadFile(File, Buffer, DC_SD_FILE_BUFFER, &Moved, NULL) &&
                 Moved == DC_SD_FILE_BUFFER;
            if (!Ok)
                Error = GetLastError();
        }
        Us = DcBenchUs(Begin);
        if (File != INVALID_HANDLE_VALUE)
            CloseHandle(File);
        DcSdTestReport(Test, DC_SD_FILE_BYTES, Us, Ok, Error);
        DeleteFileA(Path);
    }

    DcProfileEnd();
    DcSdTestControl(WasFast ? DCSD_CONTROL_FAST_ON : DCSD_CONTROL_FAST_OFF, &Statistics);
    VirtualFree(Buffer, 0, MEM_RELEASE);
    NtClose(DcSdDisk);
    DcPrint("dcwin32: sdtest done\r\n");
    MessageBoxA(NULL, DcSdSummary, "dcwin32 sdtest", MB_OK | MB_ICONINFORMATION);
}

static
VOID
DcRunGdiBench(VOID)
{
    static const CHAR Text[] = "The quick brown fox jumps over the lazy dog 0123456789";
    HDC Dc, MemDc = NULL;
    HBITMAP Bitmap = NULL, OldBitmap = NULL;
    HBRUSH Brushes[2];
    HICON Icon;
    HMODULE ComCtl;
    ULONGLONG Start;
    ULONG Bpp, Pixel, Frame, Width, Height, i, Total = 0, Us;
    int OldMode;

    QueryPerformanceFrequency(&DcBenchFrequency);
    Dc = GetDC(NULL);
    if (!Dc || !DcBenchFrequency.QuadPart)
    {
        DcPrint("dcwin32: gdibench: no screen DC, error %lu\r\n", GetLastError());
        return;
    }
    Bpp = GetDeviceCaps(Dc, BITSPIXEL) * GetDeviceCaps(Dc, PLANES);
    Width = GetDeviceCaps(Dc, HORZRES);
    Height = GetDeviceCaps(Dc, VERTRES);
    Pixel = (Bpp + 7) / 8;
    Frame = Width * Height * Pixel;
    DcPrint("dcwin32: gdibench on %lux%lu, %lu bits per pixel, %lu KB free\r\n",
            Width, Height, Bpp, DcFreeKb());

    Brushes[0] = CreateSolidBrush(RGB(0x20, 0x40, 0xA0));
    Brushes[1] = CreateSolidBrush(RGB(0xC0, 0x80, 0x20));
    Icon = DcBenchAlphaIcon();
    ComCtl = LoadLibraryA("comctl32.dll");
    MemDc = CreateCompatibleDC(Dc);
    Bitmap = CreateCompatibleBitmap(Dc, Width, Height);
    if (MemDc && Bitmap)
        OldBitmap = SelectObject(MemDc, Bitmap);

    DcProfileBegin(FALSE);

    /* Full screen fills: the bandwidth of writes to the video RAM */
    DcProfileStart();
    Start = DcBenchStart();
    for (i = 0; i < 20; i++)
    {
        SelectObject(Dc, Brushes[i & 1]);
        PatBlt(Dc, 0, 0, Width, Height, PATCOPY);
    }
    Us = DcBenchUs(Start);
    Total += Us;
    DcBenchReport("fill, full screen", 20, Us, Frame);
    DcProfileStop("fill, full screen");

    /* Small fills: the cost of a call (menus, buttons, list items) */
    DcProfileStart();
    Start = DcBenchStart();
    for (i = 0; i < 1000; i++)
    {
        SelectObject(Dc, Brushes[i & 1]);
        PatBlt(Dc, (i * 37) % (Width - 16), (i * 23) % (Height - 16), 16, 16, PATCOPY);
    }
    Us = DcBenchUs(Start);
    Total += Us;
    DcBenchReport("fill, 16x16", 1000, Us, 16 * 16 * Pixel);
    DcProfileStop("fill, 16x16");

    /* Scrolling: screen to screen, reads and writes of the video RAM */
    DcProfileStart();
    Start = DcBenchStart();
    for (i = 0; i < 20; i++)
        BitBlt(Dc, 0, 0, Width, Height - 16, Dc, 0, 16, SRCCOPY);
    Us = DcBenchUs(Start);
    Total += Us;
    DcBenchReport("scroll, screen to screen", 20, Us, (Height - 16) * Width * Pixel);
    DcProfileStop("scroll, screen to screen");

    /* Moving a window: screen to screen, sideways */
    DcProfileStart();
    Start = DcBenchStart();
    for (i = 0; i < 20; i++)
        BitBlt(Dc, (i & 1) ? 8 : 0, 40, 400, 300, Dc, (i & 1) ? 0 : 8, 40, SRCCOPY);
    Us = DcBenchUs(Start);
    Total += Us;
    DcBenchReport("move 400x300, screen", 20, Us, 400 * 300 * Pixel);
    DcProfileStop("move 400x300, screen");

    if (OldBitmap)
    {
        /* Saving what a menu covers: screen to memory, reads the video RAM */
        DcProfileStart();
        Start = DcBenchStart();
        for (i = 0; i < 10; i++)
            BitBlt(MemDc, 0, 0, Width, Height, Dc, 0, 0, SRCCOPY);
        Us = DcBenchUs(Start);
        Total += Us;
        DcBenchReport("screen to memory", 10, Us, Frame);
        DcProfileStop("screen to memory");

        /* Painting from a back buffer: memory to screen */
        DcProfileStart();
        Start = DcBenchStart();
        for (i = 0; i < 10; i++)
            BitBlt(Dc, 0, 0, Width, Height, MemDc, 0, 0, SRCCOPY);
        Us = DcBenchUs(Start);
        Total += Us;
        DcBenchReport("memory to screen", 10, Us, Frame);
        DcProfileStop("memory to screen");

        /* Icons and small bitmaps */
        DcProfileStart();
        Start = DcBenchStart();
        for (i = 0; i < 1000; i++)
            BitBlt(Dc, (i * 41) % (Width - 32), (i * 29) % (Height - 32), 32, 32,
                   MemDc, (i * 7) % (Width - 32), (i * 11) % (Height - 32), SRCCOPY);
        Us = DcBenchUs(Start);
        Total += Us;
        DcBenchReport("32x32, memory to screen", 1000, Us, 32 * 32 * Pixel);
        DcProfileStop("32x32, memory to screen");

        /* Inverting a selection: read, change and write the video RAM */
        DcProfileStart();
        Start = DcBenchStart();
        for (i = 0; i < 20; i++)
            PatBlt(Dc, 0, 0, Width, Height, DSTINVERT);
        Us = DcBenchUs(Start);
        Total += Us;
        DcBenchReport("invert, full screen", 20, Us, Frame);
        DcProfileStop("invert, full screen");
    }

    /* Icons with an alpha channel (the desktop, menus, the taskbar), not
       in the total */
    if (Icon)
    {
        typedef HIMAGELIST (WINAPI *PFN_CREATE)(int, int, UINT, int, int);
        typedef int (WINAPI *PFN_REPLACE)(HIMAGELIST, int, HICON);
        typedef BOOL (WINAPI *PFN_DRAW)(HIMAGELIST, int, HDC, int, int, UINT);
        typedef BOOL (WINAPI *PFN_DESTROY)(HIMAGELIST);
        PFN_CREATE pCreate = ComCtl ? (PFN_CREATE)GetProcAddress(ComCtl, "ImageList_Create") : NULL;
        PFN_REPLACE pReplace = ComCtl ? (PFN_REPLACE)GetProcAddress(ComCtl, "ImageList_ReplaceIcon") : NULL;
        PFN_DRAW pDraw = ComCtl ? (PFN_DRAW)GetProcAddress(ComCtl, "ImageList_Draw") : NULL;
        PFN_DESTROY pDestroy = ComCtl ? (PFN_DESTROY)GetProcAddress(ComCtl, "ImageList_Destroy") : NULL;
        HIMAGELIST List = NULL;

        DcProfileStart();
        Start = DcBenchStart();
        for (i = 0; i < 300; i++)
            DrawIconEx(Dc, (i * 41) % (Width - 32), (i * 29) % (Height - 32), Icon, 32, 32, 0, NULL, DI_NORMAL);
        Us = DcBenchUs(Start);
        DcBenchReport("icon 32x32 alpha, DrawIconEx", 300, Us, 32 * 32 * Pixel);
        DcProfileStop("icon 32x32 alpha, DrawIconEx");

        if (pCreate && pReplace && pDraw && pDestroy)
            List = pCreate(32, 32, ILC_COLOR32 | ILC_MASK, 1, 1);
        if (List && pReplace(List, -1, Icon) == 0)
        {
            DcProfileStart();
            Start = DcBenchStart();
            for (i = 0; i < 300; i++)
                pDraw(List, 0, Dc, (i * 37) % (Width - 32), (i * 31) % (Height - 32), ILD_NORMAL);
            Us = DcBenchUs(Start);
            DcBenchReport("icon 32x32 alpha, ImageList_Draw", 300, Us, 32 * 32 * Pixel);
            DcProfileStop("icon 32x32 alpha, ImageList_Draw");
        }
        else
        {
            DcPrint("dcwin32: gdibench: no image list (comctl32 %p)\r\n", ComCtl);
        }
        if (List)
            pDestroy(List);
    }

    /* Text: the system font, transparent and opaque */
    SetTextColor(Dc, RGB(0xFF, 0xFF, 0xFF));
    SetBkColor(Dc, RGB(0x00, 0x00, 0x80));
    OldMode = SetBkMode(Dc, TRANSPARENT);
    DcProfileStart();
    Start = DcBenchStart();
    for (i = 0; i < 300; i++)
        TextOutA(Dc, (i * 13) % (Width / 2), (i * 17) % (Height - 20), Text, sizeof(Text) - 1);
    Us = DcBenchUs(Start);
    Total += Us;
    DcBenchReport("text, transparent (54 ch)", 300, Us, 0);
    DcProfileStop("text, transparent (54 ch)");
    SetBkMode(Dc, OPAQUE);
    DcProfileStart();
    Start = DcBenchStart();
    for (i = 0; i < 300; i++)
        TextOutA(Dc, (i * 13) % (Width / 2), (i * 17) % (Height - 20), Text, sizeof(Text) - 1);
    Us = DcBenchUs(Start);
    Total += Us;
    DcBenchReport("text, opaque (54 ch)", 300, Us, 0);
    DcProfileStop("text, opaque (54 ch)");
    SetBkMode(Dc, OldMode);

    if (OldBitmap)
    {
        /* The same text into a bitmap in memory: the cost of text without
           the video RAM (not in the total, which stays comparable) */
        SetTextColor(MemDc, RGB(0xFF, 0xFF, 0xFF));
        OldMode = SetBkMode(MemDc, TRANSPARENT);
        DcProfileStart();
        Start = DcBenchStart();
        for (i = 0; i < 300; i++)
            TextOutA(MemDc, (i * 13) % (Width / 2), (i * 17) % (Height - 20), Text, sizeof(Text) - 1);
        Us = DcBenchUs(Start);
        DcBenchReport("text, memory (54 ch)", 300, Us, 0);
        DcProfileStop("text, memory (54 ch)");
        SetBkMode(MemDc, OldMode);
    }

    /* A new font object for each line, as many programs do when they
       paint (not in the total): first with win32k's realization cache
       off, then on, each with its font work report */
    {
        static const PCSTR Names[2] = { "font, new each time (cache off)",
                                        "font, new each time (cache on)" };
        ULONG Pass;

        for (Pass = 0; Pass < 2; Pass++)
        {
            DcTextReport(Pass ? 1 : 2);
            DcTextReport(3);
            DcProfileStart();
            Start = DcBenchStart();
            for (i = 0; i < 100; i++)
            {
                HFONT Font = CreateFontA(-11 - (LONG)(i % 3), 0, 0, 0, (i & 1) ? FW_BOLD : FW_NORMAL,
                                         0, 0, 0, DEFAULT_CHARSET, 0, 0, 0, 0, "Tahoma");
                HFONT Old = (HFONT)SelectObject(Dc, Font);

                TextOutA(Dc, (i * 13) % (Width / 2), (i * 17) % (Height - 20), "Font", 4);
                SelectObject(Dc, Old);
                DeleteObject(Font);
            }
            Us = DcBenchUs(Start);
            DcBenchReport(Names[Pass], 100, Us, 0);
            DcProfileStop(Names[Pass]);
            DcTextReport(0);
        }
    }

    DcProfileEnd();

    /* Fine profiles of the small calls, where the time is the call itself
       and a 1000-call test gets a sample every four calls: five times the
       calls, a sample every 0.1 ms, small buckets (not in the total) */
    DcProfileBegin(TRUE);
    DcProfileStart();
    Start = DcBenchStart();
    for (i = 0; i < 5000; i++)
    {
        SelectObject(Dc, Brushes[i & 1]);
        PatBlt(Dc, (i * 37) % (Width - 16), (i * 23) % (Height - 16), 16, 16, PATCOPY);
    }
    DcBenchReport("fine: fill, 16x16", 5000, DcBenchUs(Start), 16 * 16 * Pixel);
    DcProfileStop("fine fill 16x16");
    if (OldBitmap)
    {
        DcProfileStart();
        Start = DcBenchStart();
        for (i = 0; i < 5000; i++)
            BitBlt(Dc, (i * 41) % (Width - 32), (i * 29) % (Height - 32), 32, 32,
                   MemDc, (i * 7) % (Width - 32), (i * 11) % (Height - 32), SRCCOPY);
        DcBenchReport("fine: 32x32, memory to screen", 5000, DcBenchUs(Start), 32 * 32 * Pixel);
        DcProfileStop("fine 32x32");
    }
    OldMode = SetBkMode(Dc, TRANSPARENT);
    DcProfileStart();
    Start = DcBenchStart();
    for (i = 0; i < 300; i++)
        TextOutA(Dc, (i * 13) % (Width / 2), (i * 17) % (Height - 20), Text, sizeof(Text) - 1);
    DcBenchReport("fine: text, transparent", 300, DcBenchUs(Start), 0);
    DcProfileStop("fine text");
    SetBkMode(Dc, OldMode);
    DcProfileEnd();

    DcPrint("dcwin32: gdibench done, %lu bits per pixel, %lu ms in all\r\n", Bpp, Total / 1000);

    if (OldBitmap)
        SelectObject(MemDc, OldBitmap);
    if (Bitmap)
        DeleteObject(Bitmap);
    if (MemDc)
        DeleteDC(MemDc);
    SelectObject(Dc, GetStockObject(WHITE_BRUSH));
    DeleteObject(Brushes[0]);
    DeleteObject(Brushes[1]);
    if (Icon)
        DestroyIcon(Icon);
    ReleaseDC(NULL, Dc);

    /* Have the desktop and every window paint again */
    RedrawWindow(NULL, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

/*
 * "dcwin32 drag", started by hand on the desktop: drags a window by its
 * title bar through the real move loop (DefWndDoSizeMove), with mouse
 * input injected by a second thread, right, left, down, up and in a
 * circle, first in the middle of the screen, then over the desktop icons
 * (top left), whose repainting the uncovered strips need. For each: how
 * many of the steps moved the window, how much of it was repainted, how
 * long it took to catch up with the last step, and a profile. The mouse
 * must not be touched meanwhile. "dcwin32 drag explorer" drags an open
 * folder window instead (its repaints are not counted then).
 */
#define DC_DRAG_PHASES      10
#define DC_DRAG_STEPS       8
#define DC_DRAG_STEP        16
#define DC_DRAG_STEP_MS     20

static const PCSTR DcDragNames[DC_DRAG_PHASES] =
    { "right", "left", "down", "up", "circle",
      "icons right", "icons left", "icons down", "icons up", "icons circle" };
static volatile LONG DcDragPhase = -1;
static ULONG DcDragMoves[DC_DRAG_PHASES], DcDragPaints[DC_DRAG_PHASES];
static ULONG DcDragPixels[DC_DRAG_PHASES], DcDragErases[DC_DRAG_PHASES];
static LONG DcDragScreenX, DcDragScreenY;
static HWND DcDragWindow;
static BOOL DcDragOwnWindow;

/* The test moves windows with their contents, whatever the user's setting
   ("show window contents while dragging"): set for the test only */
static BOOL DcDragFullBefore;

static
VOID
DcDragFullWindows(
    _In_ BOOL Start)
{
    if (Start)
    {
        DcDragFullBefore = TRUE;
        SystemParametersInfoA(SPI_GETDRAGFULLWINDOWS, 0, &DcDragFullBefore, 0);
        SystemParametersInfoA(SPI_SETDRAGFULLWINDOWS, TRUE, NULL, 0);
    }
    else
    {
        SystemParametersInfoA(SPI_SETDRAGFULLWINDOWS, DcDragFullBefore, NULL, 0);
    }
}

static
LRESULT
CALLBACK
DcDragWndProc(
    _In_ HWND Wnd,
    _In_ UINT Msg,
    _In_ WPARAM wParam,
    _In_ LPARAM lParam)
{
    LONG Phase = DcDragPhase;

    switch (Msg)
    {
        case WM_MOVE:
            if (Phase >= 0)
                DcDragMoves[Phase]++;
            break;

        case WM_ERASEBKGND:
            if (Phase >= 0)
                DcDragErases[Phase]++;
            break;

        case WM_PAINT:
        {
            PAINTSTRUCT Paint;
            RECT Client;
            HDC Dc = BeginPaint(Wnd, &Paint);
            int y;

            if (Phase >= 0)
            {
                DcDragPaints[Phase]++;
                DcDragPixels[Phase] += (Paint.rcPaint.right - Paint.rcPaint.left) *
                                       (Paint.rcPaint.bottom - Paint.rcPaint.top);
            }
            GetClientRect(Wnd, &Client);
            for (y = 0; y < Client.bottom; y += 16)
                TextOutA(Dc, 4, y, "drag test 0123456789 ABCDEFGHIJ", 31);
            EndPaint(Wnd, &Paint);
            return 0;
        }

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcA(Wnd, Msg, wParam, lParam);
}

static
VOID
DcDragMouse(
    _In_ LONG x,
    _In_ LONG y,
    _In_ DWORD Flags)
{
    INPUT Input;

    ZeroMemory(&Input, sizeof(Input));
    Input.type = INPUT_MOUSE;
    Input.mi.dx = (LONG)((((LONGLONG)x << 16) + DcDragScreenX / 2) / DcDragScreenX);
    Input.mi.dy = (LONG)((((LONGLONG)y << 16) + DcDragScreenY / 2) / DcDragScreenY);
    Input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | Flags;
    SendInput(1, &Input, sizeof(Input));
}

/* The offset of step Step of a phase, from where it started */
static
VOID
DcDragOffset(
    _In_ ULONG Phase,
    _In_ ULONG Step,
    _Out_ PLONG dx,
    _Out_ PLONG dy)
{
    /* A circle of 24 points (sines of 15 degree steps, times 1000) */
    static const SHORT Sin[24] =
        { 0, 259, 500, 707, 866, 966, 1000, 966, 866, 707, 500, 259,
          0, -259, -500, -707, -866, -966, -1000, -966, -866, -707, -500, -259 };
    LONG Distance = (LONG)Step * DC_DRAG_STEP;

    *dx = *dy = 0;
    switch (Phase % 5)
    {
        case 0: *dx = Distance; break;
        case 1: *dx = -Distance; break;
        case 2: *dy = Distance; break;
        case 3: *dy = -Distance; break;
        default:
            /* Radius 60, starting at the left of the centre, a whole
               turn in the steps */
            Step = (Step * 24) / DC_DRAG_STEPS;
            *dx = 60 - (60 * Sin[(Step + 6) % 24]) / 1000;
            *dy = -(60 * Sin[Step % 24]) / 1000;
            break;
    }
}

static
DWORD
WINAPI
DcDragThread(
    _In_ PVOID Context)
{
    ULONG Phase, Step;
    RECT Start, Now;
    LONG GrabX, GrabY, dx, dy;
    ULONGLONG Begin;
    ULONG Us, SettleMs, LastMoves, Quiet;

    UNREFERENCED_PARAMETER(Context);
    Sleep(1000);
    DcProfileBegin(FALSE);

    for (Phase = 0; Phase < DC_DRAG_PHASES; Phase++)
    {
        /* The second half over the icons, at the top left */
        if (Phase == 5)
        {
            SetWindowPos(DcDragWindow, NULL, 8, 70, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
            Sleep(1000);
        }
        GetWindowRect(DcDragWindow, &Start);
        GrabX = Start.left + 60;
        GrabY = Start.top + GetSystemMetrics(SM_CYFRAME) + GetSystemMetrics(SM_CYCAPTION) / 2;

        /* Over the title bar, press, then the steps */
        DcDragMouse(GrabX, GrabY, 0);
        Sleep(200);
        DcDragPhase = (LONG)Phase;
        DcTextReport(3);
        DcProfileStart();
        Begin = DcBenchStart();
        DcDragMouse(GrabX, GrabY, MOUSEEVENTF_LEFTDOWN);
        Sleep(DC_DRAG_STEP_MS);
        for (Step = 1; Step <= DC_DRAG_STEPS; Step++)
        {
            DcDragOffset(Phase, Step, &dx, &dy);
            DcDragMouse(GrabX + dx, GrabY + dy, 0);
            Sleep(DC_DRAG_STEP_MS);
        }

        /* Until the window is where the last step put it and has stopped
           (the circle ends where it started) */
        DcDragOffset(Phase, DC_DRAG_STEPS, &dx, &dy);
        for (SettleMs = 0, LastMoves = MAXULONG, Quiet = 0; SettleMs < 3000; SettleMs += 5)
        {
            GetWindowRect(DcDragWindow, &Now);
            if ((ULONG)(Now.left * 65536 + Now.top) != LastMoves)
            {
                LastMoves = (ULONG)(Now.left * 65536 + Now.top);
                Quiet = 0;
            }
            else
            {
                Quiet += 5;
            }
            /* Within a pixel: SendInput's absolute coordinates are rounded */
            if (Now.left - (Start.left + dx) <= 1 && (Start.left + dx) - Now.left <= 1 &&
                Now.top - (Start.top + dy) <= 1 && (Start.top + dy) - Now.top <= 1 &&
                Quiet >= 60)
                break;
            Sleep(5);
        }
        SettleMs -= Quiet;
        DcDragMouse(GrabX + dx, GrabY + dy, MOUSEEVENTF_LEFTUP);
        Sleep(300);
        Us = DcBenchUs(Begin);
        DcProfileStop(DcDragNames[Phase]);
        DcTextReport(0);
        DcDragPhase = -1;

        GetWindowRect(DcDragWindow, &Now);
        DcPrint("dcwin32: drag %-12s %lu steps, %lu moves, %lu paints (%lu pixels), %lu erases, "
                "caught up %lu ms after the last step, moved %ld,%ld, %lu ms in all\r\n",
                DcDragNames[Phase], (ULONG)DC_DRAG_STEPS, DcDragMoves[Phase], DcDragPaints[Phase],
                DcDragPixels[Phase], DcDragErases[Phase], SettleMs,
                Now.left - Start.left, Now.top - Start.top, Us / 1000);
    }

    DcProfileEnd();
    if (DcDragOwnWindow)
        PostMessageA(DcDragWindow, WM_CLOSE, 0, 0);
    return 0;
}

static
VOID
DcRunDragTest(
    _In_ BOOL Explorer)
{
    WNDCLASSA Class;
    HANDLE Thread;
    MSG Msg;

    QueryPerformanceFrequency(&DcBenchFrequency);
    DcDragScreenX = GetSystemMetrics(SM_CXSCREEN);
    DcDragScreenY = GetSystemMetrics(SM_CYSCREEN);

    if (Explorer)
    {
        RECT Rect;

        /* An open folder window, moved to the middle first */
        DcDragWindow = FindWindowA("CabinetWClass", NULL);
        if (!DcDragWindow)
            DcDragWindow = FindWindowA("ExploreWClass", NULL);
        if (!DcDragWindow)
        {
            DcPrint("dcwin32: drag: no folder window open\r\n");
            return;
        }
        GetWindowRect(DcDragWindow, &Rect);
        SetForegroundWindow(DcDragWindow);
        SetWindowPos(DcDragWindow, NULL, 190, 130, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
        DcPrint("dcwin32: drag test of a folder window %ldx%ld on %ldx%ld, %lu KB free\r\n",
                Rect.right - Rect.left, Rect.bottom - Rect.top, DcDragScreenX, DcDragScreenY,
                DcFreeKb());
        DcDragFullWindows(TRUE);
        DcDragThread(NULL);
        DcDragFullWindows(FALSE);
        DcPrint("dcwin32: drag test done\r\n");
        return;
    }
    DcDragOwnWindow = TRUE;

    ZeroMemory(&Class, sizeof(Class));
    Class.lpfnWndProc = DcDragWndProc;
    Class.hInstance = GetModuleHandleA(NULL);
    Class.hCursor = LoadCursorA(NULL, (PCSTR)IDC_ARROW);
    Class.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    Class.lpszClassName = "DcDragTest";
    if (!RegisterClassA(&Class))
        return;

    /* Room for the steps on every side, at 640x480 */
    DcDragWindow = CreateWindowExA(0, Class.lpszClassName, "dcwin32 drag test",
                                   WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                   DcDragScreenX / 2 - 130, DcDragScreenY / 2 - 110, 260, 180,
                                   NULL, NULL, Class.hInstance, NULL);
    if (!DcDragWindow)
    {
        DcPrint("dcwin32: drag: no window, error %lu\r\n", GetLastError());
        return;
    }
    SetForegroundWindow(DcDragWindow);
    UpdateWindow(DcDragWindow);
    DcPrint("dcwin32: drag test on %ldx%ld, %lu KB free\r\n", DcDragScreenX, DcDragScreenY, DcFreeKb());

    DcDragFullWindows(TRUE);
    Thread = CreateThread(NULL, 0, DcDragThread, NULL, 0, NULL);
    if (!Thread)
    {
        DcDragFullWindows(FALSE);
        DestroyWindow(DcDragWindow);
        return;
    }
    while (GetMessageA(&Msg, NULL, 0, 0) > 0)
    {
        TranslateMessage(&Msg);
        DispatchMessageA(&Msg);
    }
    WaitForSingleObject(Thread, INFINITE);
    CloseHandle(Thread);
    DcDragFullWindows(FALSE);
    DcPrint("dcwin32: drag test done\r\n");
}

DWORD
WINAPI
DcWin32Startup(VOID)
{
    PCSTR CommandLine = GetCommandLineA();

    /* The child that DcTestProcess starts */
    if (strstr(CommandLine, " child"))
    {
        DcPrint("dcwin32: child process %lu running, command line \"%s\"\r\n",
                GetCurrentProcessId(), CommandLine);
        Sleep(1000);
        ExitProcess(42);
    }

    /* The child that DcRegisterShell starts */
    if (strstr(CommandLine, " register"))
    {
        DcPrint("dcwin32: registering the shell, process %lu\r\n", GetCurrentProcessId());
        ExitProcess(DcRegisterServers());
    }

    /* The child that DcPrepareNetwork starts */
    if (strstr(CommandLine, " network"))
    {
        DcPrint("dcwin32: applying dcnet.inf, process %lu\r\n", GetCurrentProcessId());
        ExitProcess(DcApplyNetworkInf());
    }

    /* The child that DcMakeShortcuts starts */
    if (strstr(CommandLine, " shortcuts"))
    {
        DcPrint("dcwin32: making the shortcuts, process %lu\r\n", GetCurrentProcessId());
        ExitProcess(DcCreateShortcuts());
    }

    /* Started by hand, on the desktop */
    if (strstr(CommandLine, " tests"))
    {
        DcRunTests();
        ExitProcess(0);
    }

    /* Started by hand: the wave output */
    if (strstr(CommandLine, " sound"))
    {
        DcRunSoundTest();
        ExitProcess(0);
    }

    /* Started by hand: the drawing speed of the display */
    if (strstr(CommandLine, " gdibench"))
    {
        DcRunGdiBench();
        ExitProcess(0);
    }

    /* Started by hand: the SD card speed */
    if (strstr(CommandLine, " sdtest"))
    {
        DcRunSdTest();
        ExitProcess(0);
    }

    /* Started by hand: window drags in each direction */
    if (strstr(CommandLine, " drag"))
    {
        DcRunDragTest(strstr(CommandLine, " explorer") != NULL);
        ExitProcess(0);
    }

    /* The shell of a logon session, started by userinit */
    if (strstr(CommandLine, " shell"))
    {
        DcRunSessionShell();
        ExitProcess(0);
    }

    /* The initial command */
    DcPrint("\r\ndcwin32: ReactOS on the Dreamcast (SH-4), initial command, process %lu\r\n",
            GetCurrentProcessId());
    DcCensus("at dcwin32 start");
    DcSetDisplayDepth();
    if (DcLogonAvailable())
    {
        DcRunLogon();
        DcPrint("dcwin32: no logon, dcwin32 runs the session\r\n");
    }

    /* The session of dcwin32 alone */
    if (DcSetSystemProfile())
        DcPrint("dcwin32: LocalSystem profile set, flush error %ld\r\n",
                RegFlushKey(HKEY_LOCAL_MACHINE));
    if (!DcCreateDesktop())
    {
        /* Nothing to show; smss would stop the system if this returned */
        for (;;)
        {
            DcPrint("dcwin32: no desktop, up %lu s\r\n", GetTickCount() / 1000);
            Sleep(60000);
        }
    }
    DcRunShell();
}

/* EOF */
