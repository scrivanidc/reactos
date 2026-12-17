/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Initial command (winlogon and userinit stand-in) and Win32 tests
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Started by smss as the initial command, it does what winlogon and
 * userinit do on a PC (winlogon is not ported: it needs lsass, services
 * and msgina): the interactive window station and desktop, the keyboard
 * layout, the user environment, the shell's COM registration when the
 * registry lacks it, then explorer.exe, which it starts again when it
 * exits. It never exits: smss treats the end of the initial command as
 * fatal. The output goes to the boot screen and, through
 * OutputDebugString, to the serial port.
 *
 * "dcwin32 tests" (from Start > Run) runs the tests that brought up the
 * port: system information, files, a thread, a child process, the GUI
 * DLLs and a test window that shows the input it gets.
 */

#include <stdarg.h>

#define WIN32_NO_STATUS
#define COBJMACROS  /* before windows.h, which brings objidl.h */
#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <setupapi.h>

#define NTOS_MODE_USER
#include <ndk/exfuncs.h>
#include <ndk/rtlfuncs.h>

#include <ndk/ketypes.h>
#include <ndk/psfuncs.h>
#include <ndk/iofuncs.h>
#include <ndk/setypes.h>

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
   SH-4 port) and the processes */
static
VOID
DcCensus(
    _In_ PCSTR Where)
{
    static UCHAR Buffer[16 * 1024];
    PSYSTEM_PROCESS_INFORMATION Process;
    ULONG Value, Offset = 0;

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
   the shell extensions (the Fonts folder, ZIP folders) */
static const PCSTR DcShellDlls[] = { "shell32.dll", "shdocvw.dll" /* 1 */, "browseui.dll",
                                     "windowscodecs.dll", "fontext.dll", "zipfldr.dll" };

/* Where dcwin32 notes what the registration was made from */
#define DC_PORT_KEY             "SOFTWARE\\ReactOS-DC"
#define DC_SHELL_STAMP_VALUE    "ShellRegistration"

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
    CHAR Value[256];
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
    CHAR Stamp[256];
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

    for (Pass = 0; Pass < 2; Pass++)
    {
        Length = Pass ? GetSystemDirectoryW(Path, MAX_PATH) : GetWindowsDirectoryW(Path, MAX_PATH);
        if (!Length || Length >= MAX_PATH)
            continue;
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

#define DC_SHELL_PATH           L"C:\\ReactOS\\System32\\explorer.exe"
#define DC_SHELL_QUICK_EXIT     60000   /* ms: an exit this early counts */
#define DC_SHELL_QUICK_EXITS    3       /* in a row: not started again */
#define DC_REPORT_PERIOD        10000   /* ms */

/* The shell, started again when it exits (as userinit's shell would be by
   winlogon); a report on the debug output every 10 seconds */
static
DECLSPEC_NORETURN
VOID
DcRunShell(VOID)
{
    HANDLE Shell = NULL;
    DWORD Started = 0, Ran, ExitCode;
    ULONG QuickExits = 0;

    DcSetProfileEnvironment();
    DcSetUserSettings();
    DcLoadNamedPipes();
    DcStartServices();
    DcRegisterShell();
    DcMakeShortcuts();

    if (DcRun(DC_SHELL_PATH, 0, NULL, &Shell))
        Started = GetTickCount();

    for (;;)
    {
        if (!Shell)
        {
            Sleep(DC_REPORT_PERIOD);
        }
        else if (WaitForSingleObject(Shell, DC_REPORT_PERIOD) == WAIT_OBJECT_0)
        {
            ExitCode = 0;
            GetExitCodeProcess(Shell, &ExitCode);
            CloseHandle(Shell);
            Shell = NULL;
            Ran = GetTickCount() - Started;
            DcPrint("dcwin32: explorer.exe exited, code 0x%08lx, after %lu s\r\n",
                    ExitCode, Ran / 1000);

            QuickExits = (Ran < DC_SHELL_QUICK_EXIT) ? QuickExits + 1 : 0;
            if (QuickExits >= DC_SHELL_QUICK_EXITS)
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

    /* The initial command */
    DcPrint("\r\ndcwin32: ReactOS on the Dreamcast (SH-4), initial command, process %lu\r\n",
            GetCurrentProcessId());
    DcCensus("at dcwin32 start");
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
