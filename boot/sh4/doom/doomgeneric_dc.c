/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Doom (doomgeneric) back end: a full screen GDI window, the
 *              keyboard, the IWAD search
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * After doomgeneric's doomgeneric_win.c (ozkl/doomgeneric, GPL-2.0). The
 * differences: a borderless window over the whole screen with the 640x400
 * picture in its middle (SetDIBitsToDevice, no stretching), more keys
 * (Alt, Tab, the function keys, -, =, Backspace, Pause), Alt+F4 and the
 * window's Close quit through I_Quit (the settings are saved), and the
 * IWAD is looked for in the current folder, the program's folder and
 * \Doom of the system drive; Doom then runs in that folder (default.cfg,
 * the saved games and doom.log, its console output, go there). The zone
 * heap is 4 MB unless -mb says otherwise (vanilla Doom asks for 6). The
 * window hides before an error box of I_Error (it is topmost, the box
 * would be under it). The sound is i_dcsound.c's, 11025 Hz by default.
 *
 * A watchdog thread reports a main thread that draws no frame for 3
 * seconds (then every 3 seconds) on the serial port and in doom.log: its
 * PC, PR and stack pointer, and the words of its stack that point into
 * doom.exe, the return addresses of the calls it is in.
 */

#include "doomkeys.h"
#include "doomgeneric.h"
#include "i_sound.h"
#include "i_system.h"

#include <ctype.h>
#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define DC_ZONE_MB "4"

static BITMAPINFO DcBmi;
static HWND DcWindow;
static HDC DcDc;
static int DcX, DcY;
static volatile LONG DcFrames;
static HANDLE DcMainThread;
static HANDLE DcLogFile = INVALID_HANDLE_VALUE;

#define KEYQUEUE_SIZE 64

static unsigned short DcKeyQueue[KEYQUEUE_SIZE];
static unsigned int DcKeyWrite;
static unsigned int DcKeyRead;

static unsigned char
DcDoomKey(WPARAM Vk)
{
    switch (Vk)
    {
        case VK_RETURN:     return KEY_ENTER;
        case VK_ESCAPE:     return KEY_ESCAPE;
        case VK_LEFT:       return KEY_LEFTARROW;
        case VK_RIGHT:      return KEY_RIGHTARROW;
        case VK_UP:         return KEY_UPARROW;
        case VK_DOWN:       return KEY_DOWNARROW;
        case VK_CONTROL:    return KEY_FIRE;
        case VK_SPACE:      return KEY_USE;
        case VK_SHIFT:      return KEY_RSHIFT;
        case VK_MENU:       return KEY_LALT;
        case VK_TAB:        return KEY_TAB;
        case VK_BACK:       return KEY_BACKSPACE;
        case VK_PAUSE:      return KEY_PAUSE;
        case VK_OEM_MINUS:
        case VK_SUBTRACT:   return KEY_MINUS;
        case VK_OEM_PLUS:
        case VK_ADD:        return KEY_EQUALS;
        case VK_OEM_COMMA:  return ',';
        case VK_OEM_PERIOD: return '.';
        case VK_HOME:       return KEY_HOME;
        case VK_END:        return KEY_END;
        case VK_PRIOR:      return KEY_PGUP;
        case VK_NEXT:       return KEY_PGDN;
        case VK_INSERT:     return KEY_INS;
        case VK_DELETE:     return KEY_DEL;
        case VK_F11:        return KEY_F11;
        case VK_F12:        return KEY_F12;
    }
    if (Vk >= VK_F1 && Vk <= VK_F10)
        return (unsigned char)(KEY_F1 + (Vk - VK_F1));
    if ((Vk >= '0' && Vk <= '9') || (Vk >= 'A' && Vk <= 'Z'))
        return (unsigned char)tolower((int)Vk);
    return 0;
}

static void
DcQueueKey(int Pressed, WPARAM Vk)
{
    unsigned char Key = DcDoomKey(Vk);

    if (!Key)
        return;
    DcKeyQueue[DcKeyWrite] = (unsigned short)((Pressed << 8) | Key);
    DcKeyWrite = (DcKeyWrite + 1) % KEYQUEUE_SIZE;
}

/* An exit function run on errors too: I_Error's message box must not be
 * under the topmost window */
static void
DcHideWindow(void)
{
    if (DcWindow)
        ShowWindow(DcWindow, SW_HIDE);
}

/* Watchdog ---------------------------------------------------------------- */

static void
DcReportStall(int Seconds)
{
    char Text[512];
    CONTEXT Context;
    MEMORY_BASIC_INFORMATION Region;
    PIMAGE_NT_HEADERS Nt;
    ULONG_PTR Base, End;
    ULONG *Word, *Top;
    int Length, Found = 0;
    DWORD Written;

    Base = (ULONG_PTR)GetModuleHandleA(NULL);
    Nt = (PIMAGE_NT_HEADERS)(Base + ((PIMAGE_DOS_HEADER)Base)->e_lfanew);
    End = Base + Nt->OptionalHeader.SizeOfImage;

    /* Only Win32 calls while it is stopped: it may hold the CRT's locks */
    SuspendThread(DcMainThread);
    memset(&Context, 0, sizeof(Context));
    Context.ContextFlags = CONTEXT_CONTROL;
    if (!GetThreadContext(DcMainThread, &Context))
    {
        ResumeThread(DcMainThread);
        Length = wsprintfA(Text, "doom: no frame for %d s, no context (%lu)\r\n",
                           Seconds, GetLastError());
    }
    else
    {
        Length = wsprintfA(Text, "doom: no frame for %d s: pc %08lx pr %08lx sp %08lx, stack",
                           Seconds, (ULONG)Context.Fir, (ULONG)Context.PR,
                           (ULONG)Context.R15);
        Word = (ULONG *)(ULONG_PTR)(Context.R15 & ~3);
        if (VirtualQuery(Word, &Region, sizeof(Region)) && Region.State == MEM_COMMIT)
        {
            Top = (ULONG *)((ULONG_PTR)Region.BaseAddress + Region.RegionSize);
            for (; Word < Top && Found < 24; Word++)
            {
                if (*Word >= Base && *Word < End)
                {
                    Length += wsprintfA(Text + Length, " %08lx", *Word);
                    Found++;
                }
            }
        }
        ResumeThread(DcMainThread);
        lstrcpyA(Text + Length, "\r\n");
        Length += 2;
    }
    OutputDebugStringA(Text);
    if (DcLogFile != INVALID_HANDLE_VALUE)
        WriteFile(DcLogFile, Text, Length, &Written, NULL);
}

static DWORD WINAPI
DcWatchdog(LPVOID Parameter)
{
    LONG Last = -1;
    int Still = 0;

    (void)Parameter;
    for (;;)
    {
        LONG Now;

        Sleep(1000);
        Now = DcFrames;
        if (Now != Last)
        {
            Last = Now;
            Still = 0;
            continue;
        }
        if (++Still % 3 == 0)
            DcReportStall(Still);
    }
}

static void
DcStartWatchdog(void)
{
    HANDLE Thread;

    if (!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(),
                         &DcMainThread, THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT,
                         FALSE, 0))
    {
        return;
    }
    Thread = CreateThread(NULL, 0, DcWatchdog, NULL, 0, NULL);
    if (Thread)
    {
        SetThreadPriority(Thread, THREAD_PRIORITY_TIME_CRITICAL);
        CloseHandle(Thread);
    }
}

static void
DcBlit(HDC Dc)
{
    SetDIBitsToDevice(Dc, DcX, DcY, DOOMGENERIC_RESX, DOOMGENERIC_RESY,
                      0, 0, 0, DOOMGENERIC_RESY, DG_ScreenBuffer, &DcBmi,
                      DIB_RGB_COLORS);
}

static LRESULT CALLBACK
DcWndProc(HWND Window, UINT Msg, WPARAM wParam, LPARAM lParam)
{
    switch (Msg)
    {
        case WM_CLOSE:
            I_Quit();
            return 0;
        case WM_KEYDOWN:
            DcQueueKey(1, wParam);
            return 0;
        case WM_KEYUP:
            DcQueueKey(0, wParam);
            return 0;
        case WM_SYSKEYDOWN:
            if (wParam == VK_F4)
                break; /* Alt+F4: DefWindowProc sends WM_CLOSE */
            DcQueueKey(1, wParam);
            return 0;
        case WM_SYSKEYUP:
            DcQueueKey(0, wParam);
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT)
            {
                SetCursor(NULL);
                return TRUE;
            }
            break;
        case WM_PAINT:
        {
            PAINTSTRUCT Ps;
            HDC Dc = BeginPaint(Window, &Ps);

            if (DG_ScreenBuffer)
                DcBlit(Dc);
            EndPaint(Window, &Ps);
            return 0;
        }
    }
    return DefWindowProcA(Window, Msg, wParam, lParam);
}

void
DG_Init(void)
{
    WNDCLASSA Class;
    int Width = GetSystemMetrics(SM_CXSCREEN);
    int Height = GetSystemMetrics(SM_CYSCREEN);

    DcBmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    DcBmi.bmiHeader.biWidth = DOOMGENERIC_RESX;
    DcBmi.bmiHeader.biHeight = -DOOMGENERIC_RESY;
    DcBmi.bmiHeader.biPlanes = 1;
    DcBmi.bmiHeader.biBitCount = 32;
    DcBmi.bmiHeader.biCompression = BI_RGB;

    memset(&Class, 0, sizeof(Class));
    Class.lpfnWndProc = DcWndProc;
    Class.hInstance = GetModuleHandleA(NULL);
    Class.hIcon = LoadIconA(Class.hInstance, MAKEINTRESOURCEA(1));
    Class.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    Class.lpszClassName = "DoomWindowClass";
    if (!RegisterClassA(&Class))
        I_Error("RegisterClass failed (%lu)", GetLastError());

    DcX = (Width - DOOMGENERIC_RESX) / 2;
    DcY = (Height - DOOMGENERIC_RESY) / 2;
    if (DcX < 0)
        DcX = 0;
    if (DcY < 0)
        DcY = 0;

    DcWindow = CreateWindowExA(WS_EX_TOPMOST, Class.lpszClassName, "Doom",
                               WS_POPUP | WS_VISIBLE, 0, 0, Width, Height,
                               NULL, NULL, Class.hInstance, NULL);
    if (!DcWindow)
        I_Error("CreateWindow failed (%lu)", GetLastError());
    DcDc = GetDC(DcWindow);
    SetForegroundWindow(DcWindow);
    I_AtExit(DcHideWindow, true);
    DcStartWatchdog();
}

void
DG_DrawFrame(void)
{
    MSG Msg;

    while (PeekMessageA(&Msg, NULL, 0, 0, PM_REMOVE))
    {
        TranslateMessage(&Msg);
        DispatchMessageA(&Msg);
    }
    DcBlit(DcDc);
    InterlockedIncrement(&DcFrames);
}

void
DG_SleepMs(uint32_t Ms)
{
    Sleep(Ms);
}

uint32_t
DG_GetTicksMs(void)
{
    return GetTickCount();
}

int
DG_GetKey(int *Pressed, unsigned char *DoomKey)
{
    unsigned short Data;

    if (DcKeyRead == DcKeyWrite)
        return 0;
    Data = DcKeyQueue[DcKeyRead];
    DcKeyRead = (DcKeyRead + 1) % KEYQUEUE_SIZE;
    *Pressed = Data >> 8;
    *DoomKey = Data & 0xFF;
    return 1;
}

void
DG_SetWindowTitle(const char *Title)
{
    if (DcWindow)
        SetWindowTextA(DcWindow, Title);
}

/* Command line ---------------------------------------------------------- */

#define DC_MAX_ARGS 64

static char *DcArgv[DC_MAX_ARGS + 4];
static int DcArgc;

/* The usual rules, without the backslash escapes: spaces separate the
 * arguments, double quotes group them */
static void
DcSplitCommandLine(char *Line)
{
    while (*Line && DcArgc < DC_MAX_ARGS)
    {
        char *Out;

        while (*Line == ' ' || *Line == '\t')
            Line++;
        if (!*Line)
            break;
        DcArgv[DcArgc++] = Out = Line;
        {
            int Quoted = 0;

            while (*Line && (Quoted || (*Line != ' ' && *Line != '\t')))
            {
                if (*Line == '"')
                    Quoted = !Quoted;
                else
                    *Out++ = *Line;
                Line++;
            }
        }
        if (*Line)
            Line++;
        *Out = 0;
    }
}

static int
DcHasArg(const char *Name)
{
    int i;

    for (i = 1; i < DcArgc; i++)
    {
        if (!_stricmp(DcArgv[i], Name))
            return 1;
    }
    return 0;
}

/* IWAD search ------------------------------------------------------------ */

static const char *const DcIwads[] =
{
    "doom1.wad", "doom.wad", "doom2.wad", "plutonia.wad", "tnt.wad",
    "freedoom1.wad", "freedoom2.wad", "freedm.wad"
};

static char DcIwadPath[MAX_PATH];

static int
DcFindIwadIn(const char *Folder)
{
    unsigned int i;

    for (i = 0; i < sizeof(DcIwads) / sizeof(DcIwads[0]); i++)
    {
        _snprintf(DcIwadPath, sizeof(DcIwadPath) - 1, "%s\\%s", Folder, DcIwads[i]);
        DcIwadPath[sizeof(DcIwadPath) - 1] = 0;
        if (GetFileAttributesA(DcIwadPath) != INVALID_FILE_ATTRIBUTES)
        {
            SetCurrentDirectoryA(Folder);
            return 1;
        }
    }
    return 0;
}

static int
DcFindIwad(void)
{
    char Folder[MAX_PATH];
    char *Slash;

    if (GetCurrentDirectoryA(sizeof(Folder), Folder) && DcFindIwadIn(Folder))
        return 1;
    if (GetModuleFileNameA(NULL, Folder, sizeof(Folder)) &&
        (Slash = strrchr(Folder, '\\')) != NULL)
    {
        *Slash = 0;
        if (DcFindIwadIn(Folder))
            return 1;
    }
    if (GetEnvironmentVariableA("SystemDrive", Folder, sizeof(Folder) - 6))
    {
        strcat(Folder, "\\Doom");
        if (DcFindIwadIn(Folder))
            return 1;
    }
    return 0;
}

int WINAPI
WinMain(HINSTANCE Instance, HINSTANCE PrevInstance, LPSTR CmdLine, int Show)
{
    static char Line[1024];

    lstrcpynA(Line, GetCommandLineA(), sizeof(Line));
    DcSplitCommandLine(Line);
    if (!DcArgc)
        DcArgv[DcArgc++] = "doom";

    if (!DcHasArg("-iwad"))
    {
        if (!DcFindIwad())
        {
            MessageBoxA(NULL,
                        "Doom needs its game data, an IWAD file.\n\n"
                        "Put DOOM1.WAD (the shareware episode) or another IWAD "
                        "in the Doom folder of the system drive (C:\\Doom), "
                        "then start Doom again.",
                        "Doom", MB_OK | MB_ICONINFORMATION);
            return 1;
        }
        DcArgv[DcArgc++] = "-iwad";
        DcArgv[DcArgc++] = DcIwadPath;
    }
    if (!DcHasArg("-mb"))
    {
        DcArgv[DcArgc++] = "-mb";
        DcArgv[DcArgc++] = DC_ZONE_MB;
    }
    DcArgv[DcArgc] = NULL;

    /* The rate of the sound and of the OPL music emulation, unless
     * default.cfg has its own snd_samplerate: 11025 Hz is the rate of
     * Doom's sounds and keeps the emulation cheap */
    snd_samplerate = 11025;

    /* No console: Doom's messages go to doom.log, in the IWAD's folder */
    if (freopen("doom.log", "w", stdout))
    {
        setvbuf(stdout, NULL, _IONBF, 0);
        freopen("doom.log", "a", stderr);
        _dup2(_fileno(stdout), _fileno(stderr)); /* one file position */
        setvbuf(stderr, NULL, _IONBF, 0);
    }
    DcLogFile = (HANDLE)_get_osfhandle(_fileno(stdout));
    printf("Command line: %s\n", GetCommandLineA());

    doomgeneric_Create(DcArgc, DcArgv);
    for (;;)
        doomgeneric_Tick();
    return 0;
}
