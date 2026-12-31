/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The Win32 front end shared by the emulators
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * See emufront.h. Settings (size, sound, the last folder) are kept in
 * HKEY_CURRENT_USER\Software\ReactOS\Emulators\<core name>. Every few
 * seconds the frame rate goes to the title and to the debug port, with
 * where the time of a frame goes.
 *
 * The sound keeps EMU_AUDIO_BUFFERS frames queued past what the AICA
 * driver holds in its ring (100 ms): the frames are drawn only while at
 * least EMU_AUDIO_LOW of them wait, so that a slow moment (the paging of
 * a 16 MB machine) costs pictures, not the music. The program runs above
 * the normal priority, and the screen saver is off while a game is loaded
 * (the controller read as a joystick is no input to the desktop).
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <mmsystem.h>
#include <commdlg.h>
#include "emufront.h"

#define EMU_MAX_WIDTH           256
#define EMU_MAX_HEIGHT          240
#define EMU_AUDIO_BUFFERS       8
#define EMU_AUDIO_LOW           4       /* Fewer queued: the frame is not drawn */
#define EMU_AUDIO_MAX_FRAMES    2048    /* Of one buffer: one machine frame */
#define EMU_MAX_SKIP            4       /* Frames run without drawing in a row */
#define EMU_RATE_SECONDS        3       /* The frame rate is logged this often */
#define EMU_REGISTRY_KEY        "Software\\ReactOS\\Emulators\\"

#define IDM_OPEN                100
#define IDM_RESET               101
#define IDM_PAUSE               102
#define IDM_EXIT                103
#define IDM_SIZE1               110
#define IDM_SIZE2               111
#define IDM_SOUND               112
#define IDM_KEYS                120
#define IDM_ABOUT               121

static HINSTANCE EmuInstance;
static HWND EmuWindow;
static HMENU EmuMenu;
static HDC EmuWindowDC;
static HDC EmuMemoryDC;
static HBITMAP EmuDib;
static USHORT *EmuBits;                 /* EMU_MAX_WIDTH * 2 wide */
static LONG EmuWidth, EmuHeight;        /* Of the machine's frame */
static LONG EmuScale = 1;              /* 2x costs more than the frame */
static BOOL EmuSizeChanged;
static BOOL EmuLoaded, EmuPaused, EmuSound = TRUE;
static CHAR EmuGame[MAX_PATH];
static CHAR EmuFolder[MAX_PATH];

/* Sound */
static HWAVEOUT EmuWave;
static HANDLE EmuWaveEvent;
static WAVEHDR EmuHeaders[EMU_AUDIO_BUFFERS];
static SHORT *EmuAudioData[EMU_AUDIO_BUFFERS];
static ULONG EmuNextHeader;
static WAVEHDR *EmuCurrent;             /* Filled by the frame being run */
static BOOL EmuPrimed;                  /* All buffers were queued once */

/* Frame rate, and where the time of a frame goes (performance counter
   ticks): the machine, the scaling into the DIB section, its BitBlt */
static ULONG EmuFramesRun, EmuFramesDrawn, EmuRateStart;
static LONGLONG EmuTimeFrame, EmuTimeScale, EmuTimeBlit;

static CHAR EmuError[256];

static LONGLONG
EmuNow(VOID)
{
    LARGE_INTEGER Counter;

    QueryPerformanceCounter(&Counter);
    return Counter.QuadPart;
}

void
EmuSetError(const char *Text)
{
    lstrcpynA(EmuError, Text, sizeof(EmuError));
}

/* SETTINGS ******************************************************************/

static HKEY
EmuOpenSettings(VOID)
{
    CHAR Key[128];
    HKEY Handle;

    _snprintf(Key, sizeof(Key), "%s%s", EMU_REGISTRY_KEY, EmuCore.Name);
    Key[sizeof(Key) - 1] = 0;
    if (RegCreateKeyExA(HKEY_CURRENT_USER, Key, 0, NULL, 0, KEY_READ | KEY_WRITE,
                        NULL, &Handle, NULL) != ERROR_SUCCESS)
        return NULL;
    return Handle;
}

static VOID
EmuLoadSettings(VOID)
{
    HKEY Key = EmuOpenSettings();
    DWORD Value, Size;

    if (!Key)
        return;
    Size = sizeof(Value);
    if ((RegQueryValueExA(Key, "Scale", NULL, NULL, (PBYTE)&Value, &Size) == ERROR_SUCCESS) &&
        ((Value == 1) || (Value == 2)))
        EmuScale = Value;
    Size = sizeof(Value);
    if (RegQueryValueExA(Key, "Sound", NULL, NULL, (PBYTE)&Value, &Size) == ERROR_SUCCESS)
        EmuSound = (Value != 0);
    Size = sizeof(EmuFolder) - 1;
    if (RegQueryValueExA(Key, "Folder", NULL, NULL, (PBYTE)EmuFolder, &Size) != ERROR_SUCCESS)
        EmuFolder[0] = 0;
    EmuFolder[sizeof(EmuFolder) - 1] = 0;
    RegCloseKey(Key);
}

static VOID
EmuSaveSettings(VOID)
{
    HKEY Key = EmuOpenSettings();
    DWORD Value;

    if (!Key)
        return;
    Value = EmuScale;
    RegSetValueExA(Key, "Scale", 0, REG_DWORD, (PBYTE)&Value, sizeof(Value));
    Value = EmuSound;
    RegSetValueExA(Key, "Sound", 0, REG_DWORD, (PBYTE)&Value, sizeof(Value));
    RegSetValueExA(Key, "Folder", 0, REG_SZ, (PBYTE)EmuFolder, strlen(EmuFolder) + 1);
    RegCloseKey(Key);
}

/* SCREEN SAVER **************************************************************/

/* Its timeout while a game is loaded: 0 (off), in memory only; given back
   when the game is unloaded */
static UINT EmuSaverTimeout;
static BOOL EmuSaverOff;

static VOID
EmuScreenSaver(BOOL Off)
{
    if (Off && !EmuSaverOff)
    {
        if (SystemParametersInfoA(SPI_GETSCREENSAVETIMEOUT, 0, &EmuSaverTimeout, 0) &&
            EmuSaverTimeout)
        {
            SystemParametersInfoA(SPI_SETSCREENSAVETIMEOUT, 0, NULL, 0);
            EmuSaverOff = TRUE;
        }
    }
    else if (!Off && EmuSaverOff)
    {
        SystemParametersInfoA(SPI_SETSCREENSAVETIMEOUT, EmuSaverTimeout, NULL, 0);
        EmuSaverOff = FALSE;
    }
}

/* VIDEO *********************************************************************/

/* SH-4: takes the 32-byte cache line of Line (aligned) without reading it
   from memory (movca.l), when all of it is written next: the copies into
   the DIB section move half the memory they would otherwise */
#if defined(__sh__)
#define EMU_ALLOCATE_LINE(Line)                                             \
    do {                                                                    \
        register ULONG Zero __asm__("r0") = 0;                              \
        __asm__ volatile("movca.l r0,@%1" : : "r"(Zero), "r"(Line) : "memory"); \
    } while (0)
#else
#define EMU_ALLOCATE_LINE(Line) do { } while (0)
#endif

/* The DIB section the frames are drawn in: RGB565, top-down, as the screen */
static BOOL
EmuCreateDib(VOID)
{
    struct
    {
        BITMAPINFOHEADER Header;
        DWORD Masks[3];
    } Info;

    ZeroMemory(&Info, sizeof(Info));
    Info.Header.biSize = sizeof(Info.Header);
    Info.Header.biWidth = EMU_MAX_WIDTH * 2;
    Info.Header.biHeight = -(EMU_MAX_HEIGHT * 2);
    Info.Header.biPlanes = 1;
    Info.Header.biBitCount = 16;
    Info.Header.biCompression = BI_BITFIELDS;
    Info.Masks[0] = 0xF800;
    Info.Masks[1] = 0x07E0;
    Info.Masks[2] = 0x001F;

    EmuDib = CreateDIBSection(EmuWindowDC, (BITMAPINFO *)&Info, DIB_RGB_COLORS,
                              (PVOID *)&EmuBits, NULL, 0);
    if (!EmuDib)
        return FALSE;
    EmuMemoryDC = CreateCompatibleDC(EmuWindowDC);
    SelectObject(EmuMemoryDC, EmuDib);
    ZeroMemory(EmuBits, EMU_MAX_WIDTH * 2 * EMU_MAX_HEIGHT * 2 * sizeof(USHORT));
    return TRUE;
}

/* The client area for the frame size and the scale */
static VOID
EmuFitWindow(VOID)
{
    RECT Rect = { 0, 0, 0, 0 };
    LONG Width = EmuWidth ? EmuWidth : EMU_MAX_WIDTH;
    LONG Height = EmuHeight ? EmuHeight : 192;

    Rect.right = Width * EmuScale;
    Rect.bottom = Height * EmuScale;
    AdjustWindowRect(&Rect, GetWindowLongA(EmuWindow, GWL_STYLE), TRUE);
    SetWindowPos(EmuWindow, NULL, 0, 0, Rect.right - Rect.left, Rect.bottom - Rect.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    InvalidateRect(EmuWindow, NULL, TRUE);
}

static VOID
EmuBlit(VOID)
{
    if (EmuWidth && EmuHeight)
    {
        BitBlt(EmuWindowDC, 0, 0, EmuWidth * EmuScale, EmuHeight * EmuScale,
               EmuMemoryDC, 0, 0, SRCCOPY);
    }
}

void
EmuVideo(const uint16_t *Pixels, int Pitch, int Width, int Height)
{
    const LONG DstPitch = EMU_MAX_WIDTH * 2;
    const USHORT *Src;
    USHORT *Dst;
    ULONG *Wide;
    LONG x, y;
    LONGLONG Start = EmuNow(), Scaled;

    Width = min(Width, EMU_MAX_WIDTH);
    Height = min(Height, EMU_MAX_HEIGHT);
    if ((Width != EmuWidth) || (Height != EmuHeight))
    {
        EmuWidth = Width;
        EmuHeight = Height;
        EmuSizeChanged = TRUE;
    }

    if (!((ULONG_PTR)EmuBits & 31) && !((ULONG_PTR)Pixels & 3) && !(Pitch & 1) &&
        !(Width & 15))
    {
        /* Whole cache lines: 16 pixels of a line at 1x, 8 doubled at 2x */
        for (y = 0; y < Height; y++)
        {
            const ULONG *Pair = (const ULONG *)(Pixels + y * Pitch);

            if (EmuScale == 1)
            {
                ULONG *Out = (ULONG *)(EmuBits + y * DstPitch);

                for (x = 0; x < Width / 2; x += 8)
                {
                    EMU_ALLOCATE_LINE(&Out[x]);
                    Out[x] = Pair[x]; Out[x + 1] = Pair[x + 1];
                    Out[x + 2] = Pair[x + 2]; Out[x + 3] = Pair[x + 3];
                    Out[x + 4] = Pair[x + 4]; Out[x + 5] = Pair[x + 5];
                    Out[x + 6] = Pair[x + 6]; Out[x + 7] = Pair[x + 7];
                }
            }
            else
            {
                ULONG *Out = (ULONG *)(EmuBits + 2 * y * DstPitch);
                ULONG *Below = Out + DstPitch / 2;

                Src = Pixels + y * Pitch;
                for (x = 0; x < Width; x += 8)
                {
                    EMU_ALLOCATE_LINE(&Out[x]);
                    Out[x] = Src[x] * 0x10001UL; Out[x + 1] = Src[x + 1] * 0x10001UL;
                    Out[x + 2] = Src[x + 2] * 0x10001UL; Out[x + 3] = Src[x + 3] * 0x10001UL;
                    Out[x + 4] = Src[x + 4] * 0x10001UL; Out[x + 5] = Src[x + 5] * 0x10001UL;
                    Out[x + 6] = Src[x + 6] * 0x10001UL; Out[x + 7] = Src[x + 7] * 0x10001UL;
                }
                for (x = 0; x < Width; x += 8)
                {
                    EMU_ALLOCATE_LINE(&Below[x]);
                    Below[x] = Out[x]; Below[x + 1] = Out[x + 1];
                    Below[x + 2] = Out[x + 2]; Below[x + 3] = Out[x + 3];
                    Below[x + 4] = Out[x + 4]; Below[x + 5] = Out[x + 5];
                    Below[x + 6] = Out[x + 6]; Below[x + 7] = Out[x + 7];
                }
            }
        }
    }
    else if (EmuScale == 1)
    {
        for (y = 0; y < Height; y++)
            memcpy(EmuBits + y * DstPitch, Pixels + y * Pitch, Width * sizeof(USHORT));
    }
    else
    {
        /* Each pixel twice on a line (one 32-bit store), each line twice */
        for (y = 0; y < Height; y++)
        {
            Src = Pixels + y * Pitch;
            Dst = EmuBits + 2 * y * DstPitch;
            Wide = (ULONG *)Dst;
            for (x = 0; x < Width; x += 4)
            {
                ULONG p0 = Src[x], p1 = Src[x + 1], p2 = Src[x + 2], p3 = Src[x + 3];
                Wide[x] = p0 | (p0 << 16);
                Wide[x + 1] = p1 | (p1 << 16);
                Wide[x + 2] = p2 | (p2 << 16);
                Wide[x + 3] = p3 | (p3 << 16);
            }
            memcpy(Dst + DstPitch, Dst, Width * 2 * sizeof(USHORT));
        }
    }

    EmuFramesDrawn++;
    Scaled = EmuNow();
    EmuTimeScale += Scaled - Start;
    if (!EmuSizeChanged)
        EmuBlit();
    EmuTimeBlit += EmuNow() - Scaled;
}

/* SOUND *********************************************************************/

static VOID
EmuOpenSound(VOID)
{
    WAVEFORMATEX Format;
    ULONG i;

    ZeroMemory(&Format, sizeof(Format));
    Format.wFormatTag = WAVE_FORMAT_PCM;
    Format.nChannels = 2;
    Format.nSamplesPerSec = EMU_SAMPLE_RATE;
    Format.wBitsPerSample = 16;
    Format.nBlockAlign = 4;
    Format.nAvgBytesPerSec = EMU_SAMPLE_RATE * 4;

    EmuWaveEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
    if (!EmuWaveEvent)
        return;
    if (waveOutOpen(&EmuWave, WAVE_MAPPER, &Format, (DWORD_PTR)EmuWaveEvent, 0,
                    CALLBACK_EVENT) != MMSYSERR_NOERROR)
    {
        OutputDebugStringA("emu: no wave output, paced by the clock\n");
        EmuWave = NULL;
        return;
    }

    for (i = 0; i < EMU_AUDIO_BUFFERS; i++)
    {
        EmuAudioData[i] = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                                    EMU_AUDIO_MAX_FRAMES * 4);
        EmuHeaders[i].lpData = (LPSTR)EmuAudioData[i];
        EmuHeaders[i].dwBufferLength = 0;
        EmuHeaders[i].dwFlags = 0;
        if (!EmuAudioData[i])
            continue;
        EmuHeaders[i].dwBufferLength = EMU_AUDIO_MAX_FRAMES * 4;
        waveOutPrepareHeader(EmuWave, &EmuHeaders[i], sizeof(WAVEHDR));
        EmuHeaders[i].dwBufferLength = 0;
    }
}

static VOID
EmuCloseSound(VOID)
{
    ULONG i;

    if (!EmuWave)
        return;
    waveOutReset(EmuWave);
    for (i = 0; i < EMU_AUDIO_BUFFERS; i++)
    {
        if (EmuAudioData[i])
        {
            EmuHeaders[i].dwBufferLength = EMU_AUDIO_MAX_FRAMES * 4;
            waveOutUnprepareHeader(EmuWave, &EmuHeaders[i], sizeof(WAVEHDR));
            HeapFree(GetProcessHeap(), 0, EmuAudioData[i]);
        }
    }
    waveOutClose(EmuWave);
    EmuWave = NULL;
}

void
EmuAudio(const int16_t *Samples, int Frames)
{
    LONG Used, Room;

    if (!EmuCurrent)
        return;
    Used = EmuCurrent->dwBufferLength / 4;
    Room = EMU_AUDIO_MAX_FRAMES - Used;
    Frames = min(Frames, Room);
    if (Frames <= 0)
        return;
    if (EmuSound)
        memcpy(EmuCurrent->lpData + Used * 4, Samples, Frames * 4);
    else
        ZeroMemory(EmuCurrent->lpData + Used * 4, Frames * 4);
    EmuCurrent->dwBufferLength += Frames * 4;
}

/* The buffers still playing */
static ULONG
EmuQueuedBuffers(VOID)
{
    ULONG i, Count = 0;

    for (i = 0; i < EMU_AUDIO_BUFFERS; i++)
    {
        if (EmuHeaders[i].dwFlags & WHDR_INQUEUE)
            Count++;
    }
    return Count;
}

/* INPUT *********************************************************************/

static DWORD
EmuReadButtons(VOID)
{
    static const struct
    {
        int Key;
        DWORD Button;
    } Keys[] =
    {
        { VK_UP, EMU_UP }, { VK_DOWN, EMU_DOWN }, { VK_LEFT, EMU_LEFT }, { VK_RIGHT, EMU_RIGHT },
        { 'X', EMU_A }, { 'Z', EMU_B }, { 'S', EMU_X }, { 'A', EMU_Y },
        { VK_RETURN, EMU_START }, { VK_SPACE, EMU_SELECT }, { VK_RSHIFT, EMU_SELECT },
    };
    DWORD Buttons = 0;
    JOYINFOEX Joy;
    ULONG i;

    /* Only the window in front reads the keyboard and the controller (the
       controller is the desktop's again when no program reads it) */
    if (GetForegroundWindow() != EmuWindow)
        return 0;

    for (i = 0; i < sizeof(Keys) / sizeof(Keys[0]); i++)
    {
        if (GetAsyncKeyState(Keys[i].Key) & 0x8000)
            Buttons |= Keys[i].Button;
    }

    ZeroMemory(&Joy, sizeof(Joy));
    Joy.dwSize = sizeof(Joy);
    Joy.dwFlags = JOY_RETURNALL;
    if (joyGetPosEx(JOYSTICKID1, &Joy) == JOYERR_NOERROR)
    {
        if (Joy.dwXpos < 0x4000)
            Buttons |= EMU_LEFT;
        else if (Joy.dwXpos > 0xC000)
            Buttons |= EMU_RIGHT;
        if (Joy.dwYpos < 0x4000)
            Buttons |= EMU_UP;
        else if (Joy.dwYpos > 0xC000)
            Buttons |= EMU_DOWN;
        /* Dreamcast controller: 1 A, 2 B, 3 X, 4 Y, 5 left trigger, 7 Start */
        if (Joy.dwButtons & JOY_BUTTON1)
            Buttons |= EMU_A;
        if (Joy.dwButtons & JOY_BUTTON2)
            Buttons |= EMU_B;
        if (Joy.dwButtons & JOY_BUTTON3)
            Buttons |= EMU_X;
        if (Joy.dwButtons & JOY_BUTTON4)
            Buttons |= EMU_Y;
        if (Joy.dwButtons & JOY_BUTTON5)
            Buttons |= EMU_SELECT;
        if (Joy.dwButtons & JOY_BUTTON7)
            Buttons |= EMU_START;
    }
    return Buttons;
}

/* GAMES *********************************************************************/

static VOID
EmuSetTitle(LPCSTR Rate)
{
    CHAR Title[MAX_PATH + 64];
    LPCSTR Name = strrchr(EmuGame, '\\');

    Name = Name ? Name + 1 : EmuGame;
    if (!EmuLoaded)
        _snprintf(Title, sizeof(Title), "%s", EmuCore.Name);
    else if (EmuPaused)
        _snprintf(Title, sizeof(Title), "%s - %s (paused)", EmuCore.Name, Name);
    else
        _snprintf(Title, sizeof(Title), "%s - %s", EmuCore.Name, Name);
    Title[sizeof(Title) - 1] = 0;
    SetWindowTextA(EmuWindow, Title);
}

static VOID
EmuUnloadGame(VOID)
{
    if (EmuLoaded)
    {
        EmuCore.Unload();
        EmuLoaded = FALSE;
    }
    EmuScreenSaver(FALSE);
}

static BOOL
EmuLoadGame(LPCSTR Path)
{
    CHAR Message[MAX_PATH + 320];
    LPSTR Slash;

    EmuUnloadGame();
    EmuError[0] = 0;
    if (!EmuCore.Load(Path))
    {
        _snprintf(Message, sizeof(Message), "Could not load %s.%s%s", Path,
                  EmuError[0] ? "\n\n" : "", EmuError);
        Message[sizeof(Message) - 1] = 0;
        MessageBoxA(EmuWindow, Message, EmuCore.Name, MB_OK | MB_ICONERROR);
        EmuSetTitle(NULL);
        InvalidateRect(EmuWindow, NULL, TRUE);
        return FALSE;
    }

    lstrcpynA(EmuGame, Path, sizeof(EmuGame));
    lstrcpynA(EmuFolder, Path, sizeof(EmuFolder));
    Slash = strrchr(EmuFolder, '\\');
    if (Slash)
        *Slash = 0;
    EmuLoaded = TRUE;
    EmuPaused = FALSE;
    EmuScreenSaver(TRUE);
    EmuFramesRun = EmuFramesDrawn = 0;
    EmuTimeFrame = EmuTimeScale = EmuTimeBlit = 0;
    EmuRateStart = GetTickCount();
    EmuSetTitle(NULL);
    CheckMenuItem(EmuMenu, IDM_PAUSE, MF_UNCHECKED);
    return TRUE;
}

static VOID
EmuOpenDialog(VOID)
{
    CHAR Path[MAX_PATH] = "";
    OPENFILENAMEA Open;

    ZeroMemory(&Open, sizeof(Open));
    Open.lStructSize = sizeof(Open);
    Open.hwndOwner = EmuWindow;
    Open.lpstrFilter = EmuCore.Filter;
    Open.lpstrFile = Path;
    Open.nMaxFile = sizeof(Path);
    Open.lpstrInitialDir = EmuFolder[0] ? EmuFolder : NULL;
    Open.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    if (GetOpenFileNameA(&Open))
        EmuLoadGame(Path);
}

static VOID
EmuSetScale(LONG Scale)
{
    EmuScale = Scale;
    CheckMenuRadioItem(EmuMenu, IDM_SIZE1, IDM_SIZE2, (Scale == 1) ? IDM_SIZE1 : IDM_SIZE2,
                       MF_BYCOMMAND);
    EmuFitWindow();
}

static VOID
EmuTogglePause(VOID)
{
    if (!EmuLoaded)
        return;
    EmuPaused = !EmuPaused;
    CheckMenuItem(EmuMenu, IDM_PAUSE, EmuPaused ? MF_CHECKED : MF_UNCHECKED);
    EmuSetTitle(NULL);
    EmuFramesRun = EmuFramesDrawn = 0;
    EmuTimeFrame = EmuTimeScale = EmuTimeBlit = 0;
    EmuRateStart = GetTickCount();
}

/* WINDOW ********************************************************************/

static HMENU
EmuCreateMenu(VOID)
{
    HMENU Bar = CreateMenu(), File = CreatePopupMenu(), Options = CreatePopupMenu();
    HMENU Help = CreatePopupMenu();

    AppendMenuA(File, MF_STRING, IDM_OPEN, "&Open...\tCtrl+O");
    AppendMenuA(File, MF_STRING, IDM_RESET, "&Reset\tF2");
    AppendMenuA(File, MF_STRING, IDM_PAUSE, "&Pause\tF3");
    AppendMenuA(File, MF_SEPARATOR, 0, NULL);
    AppendMenuA(File, MF_STRING, IDM_EXIT, "E&xit");
    AppendMenuA(Options, MF_STRING, IDM_SIZE1, "&Normal size");
    AppendMenuA(Options, MF_STRING, IDM_SIZE2, "&Double size");
    AppendMenuA(Options, MF_SEPARATOR, 0, NULL);
    AppendMenuA(Options, MF_STRING, IDM_SOUND, "&Sound");
    AppendMenuA(Help, MF_STRING, IDM_KEYS, "&Keys and controller...");
    AppendMenuA(Help, MF_STRING, IDM_ABOUT, "&About...");
    AppendMenuA(Bar, MF_POPUP, (UINT_PTR)File, "&File");
    AppendMenuA(Bar, MF_POPUP, (UINT_PTR)Options, "&Options");
    AppendMenuA(Bar, MF_POPUP, (UINT_PTR)Help, "&Help");
    return Bar;
}

static VOID
EmuShowKeys(VOID)
{
    CHAR Text[1024];

    _snprintf(Text, sizeof(Text),
              "Keyboard: the arrows; X is A, Z is B, S is X, A is Y; Enter is Start; "
              "Space or right Shift is Select.\n"
              "Controller: the stick or the D-pad; A, B, X, Y; Start; the left "
              "trigger is Select.\n\n%s\n\n"
              "F2 resets the game, F3 pauses it, Ctrl+O opens another one.",
              EmuCore.Keys);
    Text[sizeof(Text) - 1] = 0;
    MessageBoxA(EmuWindow, Text, EmuCore.Name, MB_OK | MB_ICONINFORMATION);
}

static LRESULT CALLBACK
EmuWindowProc(HWND Window, UINT Message, WPARAM wParam, LPARAM lParam)
{
    switch (Message)
    {
        case WM_COMMAND:
            switch (LOWORD(wParam))
            {
                case IDM_OPEN:
                    EmuOpenDialog();
                    return 0;
                case IDM_RESET:
                    if (EmuLoaded)
                        EmuCore.Reset();
                    return 0;
                case IDM_PAUSE:
                    EmuTogglePause();
                    return 0;
                case IDM_EXIT:
                    DestroyWindow(Window);
                    return 0;
                case IDM_SIZE1:
                    EmuSetScale(1);
                    return 0;
                case IDM_SIZE2:
                    EmuSetScale(2);
                    return 0;
                case IDM_SOUND:
                    EmuSound = !EmuSound;
                    CheckMenuItem(EmuMenu, IDM_SOUND, EmuSound ? MF_CHECKED : MF_UNCHECKED);
                    return 0;
                case IDM_KEYS:
                    EmuShowKeys();
                    return 0;
                case IDM_ABOUT:
                    MessageBoxA(Window, EmuCore.About, EmuCore.Name, MB_OK | MB_ICONINFORMATION);
                    return 0;
            }
            break;

        case WM_KEYDOWN:
            if (wParam == VK_F2)
                PostMessageA(Window, WM_COMMAND, IDM_RESET, 0);
            else if (wParam == VK_F3)
                PostMessageA(Window, WM_COMMAND, IDM_PAUSE, 0);
            else if ((wParam == 'O') && (GetKeyState(VK_CONTROL) & 0x8000))
                PostMessageA(Window, WM_COMMAND, IDM_OPEN, 0);
            return 0;

        case WM_PAINT:
        {
            PAINTSTRUCT Paint;
            RECT Rect;

            BeginPaint(Window, &Paint);
            if (EmuLoaded && EmuWidth)
            {
                EmuBlit();
            }
            else
            {
                GetClientRect(Window, &Rect);
                FillRect(Paint.hdc, &Rect, GetStockObject(BLACK_BRUSH));
                SetBkMode(Paint.hdc, TRANSPARENT);
                SetTextColor(Paint.hdc, RGB(0xC0, 0xC0, 0xC0));
                DrawTextA(Paint.hdc, "File, Open... (Ctrl+O) loads a game", -1, &Rect,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
            EndPaint(Window, &Paint);
            return 0;
        }

        case WM_ERASEBKGND:
            /* The frame covers the whole client area */
            if (EmuLoaded && EmuWidth)
                return 1;
            break;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcA(Window, Message, wParam, lParam);
}

/* The game named on the command line, quotes taken away */
static VOID
EmuCommandLinePath(LPCSTR CommandLine, LPSTR Path, ULONG Size)
{
    LPCSTR End;
    ULONG Length;

    Path[0] = 0;
    while ((*CommandLine == ' ') || (*CommandLine == '\t'))
        CommandLine++;
    if (*CommandLine == '"')
    {
        CommandLine++;
        End = strchr(CommandLine, '"');
        Length = End ? (ULONG)(End - CommandLine) : strlen(CommandLine);
    }
    else
    {
        Length = strlen(CommandLine);
        while (Length && ((CommandLine[Length - 1] == ' ') || (CommandLine[Length - 1] == '\t')))
            Length--;
    }
    if (Length >= Size)
        return;
    memcpy(Path, CommandLine, Length);
    Path[Length] = 0;
}

/* Each few seconds, to the debug log: the frames run and drawn per
   second, and where the time of a frame goes */
static VOID
EmuShowRate(VOID)
{
    ULONG Now = GetTickCount(), Elapsed = Now - EmuRateStart;
    CHAR Rate[64], Line[192];
    ULONG Run, Drawn;
    LARGE_INTEGER Frequency;
    LONGLONG PerMs;

    if (Elapsed < EMU_RATE_SECONDS * 1000)
        return;
    Run = (EmuFramesRun * 10000 + Elapsed / 2) / Elapsed;
    Drawn = (EmuFramesDrawn * 10000 + Elapsed / 2) / Elapsed;
    _snprintf(Rate, sizeof(Rate), "%lu.%lu fps, %lu.%lu drawn",
              Run / 10, Run % 10, Drawn / 10, Drawn % 10);
    Rate[sizeof(Rate) - 1] = 0;
    /* Not in the title: a new one made ReactOS draw the whole frame
       (caption, menu bar) and the taskbar again, a visible flicker */
    /* Tenths of a millisecond per frame run (the machine) or drawn */
    QueryPerformanceFrequency(&Frequency);
    PerMs = Frequency.QuadPart / 10000;
    if (PerMs < 1)
        PerMs = 1;
    _snprintf(Line, sizeof(Line), "%s: %s (x%ld); ms per frame: machine %lu.%lu, "
              "scale %lu.%lu, blit %lu.%lu\n", EmuCore.Name, Rate, EmuScale,
              (ULONG)(EmuTimeFrame / PerMs / max(1, EmuFramesRun)) / 10,
              (ULONG)(EmuTimeFrame / PerMs / max(1, EmuFramesRun)) % 10,
              (ULONG)(EmuTimeScale / PerMs / max(1, EmuFramesDrawn)) / 10,
              (ULONG)(EmuTimeScale / PerMs / max(1, EmuFramesDrawn)) % 10,
              (ULONG)(EmuTimeBlit / PerMs / max(1, EmuFramesDrawn)) / 10,
              (ULONG)(EmuTimeBlit / PerMs / max(1, EmuFramesDrawn)) % 10);
    Line[sizeof(Line) - 1] = 0;
    OutputDebugStringA(Line);
    EmuFramesRun = EmuFramesDrawn = 0;
    EmuTimeFrame = EmuTimeScale = EmuTimeBlit = 0;
    EmuRateStart = Now;
}

/* One machine frame: drawn unless the emulation is behind */
static VOID
EmuRunFrame(BOOL Skip)
{
    static ULONG Skipped;

    if (Skip && (Skipped < EMU_MAX_SKIP))
    {
        Skipped++;
    }
    else
    {
        Skip = FALSE;
        Skipped = 0;
    }
    DWORD Buttons = EmuReadButtons();
    LONGLONG Start, Video;

    Video = EmuTimeScale + EmuTimeBlit;
    Start = EmuNow();
    EmuCore.Frame(Buttons, Skip);
    /* The machine alone: the drawing it called is counted apart */
    EmuTimeFrame += EmuNow() - Start - (EmuTimeScale + EmuTimeBlit - Video);
    EmuFramesRun++;

    if (EmuSizeChanged)
    {
        EmuSizeChanged = FALSE;
        EmuFitWindow();
    }
}

int WINAPI
WinMain(HINSTANCE Instance, HINSTANCE Previous, LPSTR CommandLine, int Show)
{
    CHAR Path[MAX_PATH];
    WNDCLASSA Class;
    MSG Message;
    ULONG NextTick = 0, Period;
    WAVEHDR *Header;
    DWORD Wait;

    EmuInstance = Instance;
    EmuLoadSettings();
    /* Ahead of the desktop's programs: their moments cost the sound less */
    SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);

    ZeroMemory(&Class, sizeof(Class));
    Class.style = CS_OWNDC;
    Class.lpfnWndProc = EmuWindowProc;
    Class.hInstance = Instance;
    Class.hIcon = LoadIconA(Instance, MAKEINTRESOURCEA(1));
    if (!Class.hIcon)
        Class.hIcon = LoadIconA(NULL, (LPCSTR)IDI_APPLICATION);
    Class.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    Class.hbrBackground = NULL;
    Class.lpszClassName = "ReactOSDcEmulator";
    if (!RegisterClassA(&Class))
        return 1;

    EmuMenu = EmuCreateMenu();
    EmuWindow = CreateWindowA(Class.lpszClassName, EmuCore.Name,
                              WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                              CW_USEDEFAULT, CW_USEDEFAULT, 400, 300, NULL, EmuMenu,
                              Instance, NULL);
    if (!EmuWindow)
        return 1;
    EmuWindowDC = GetDC(EmuWindow);
    if (!EmuCreateDib())
    {
        MessageBoxA(EmuWindow, "Not enough memory for the screen.", EmuCore.Name, MB_ICONERROR);
        return 1;
    }
    CheckMenuItem(EmuMenu, IDM_SOUND, EmuSound ? MF_CHECKED : MF_UNCHECKED);
    EmuSetScale(EmuScale);
    ShowWindow(EmuWindow, Show);
    UpdateWindow(EmuWindow);

    EmuOpenSound();

    EmuCommandLinePath(CommandLine, Path, sizeof(Path));
    if (Path[0])
        EmuLoadGame(Path);

    for (;;)
    {
        while (PeekMessageA(&Message, NULL, 0, 0, PM_REMOVE))
        {
            if (Message.message == WM_QUIT)
                goto Done;
            TranslateMessage(&Message);
            DispatchMessageA(&Message);
        }

        if (!EmuLoaded || EmuPaused || IsIconic(EmuWindow))
        {
            WaitMessage();
            continue;
        }

        if (EmuWave)
        {
            /* Paced by the sound: a frame for each buffer that is free */
            Header = &EmuHeaders[EmuNextHeader];
            if (!Header->lpData || (Header->dwFlags & WHDR_INQUEUE))
            {
                MsgWaitForMultipleObjects(1, &EmuWaveEvent, FALSE, 100, QS_ALLINPUT);
                continue;
            }
            Header->dwBufferLength = 0;
            EmuCurrent = Header;
            EmuRunFrame(EmuPrimed && (EmuQueuedBuffers() < EMU_AUDIO_LOW));
            EmuCurrent = NULL;
            if (Header->dwBufferLength)
                waveOutWrite(EmuWave, Header, sizeof(WAVEHDR));
            EmuNextHeader = (EmuNextHeader + 1) % EMU_AUDIO_BUFFERS;
            if (EmuNextHeader == 0)
                EmuPrimed = TRUE;
        }
        else
        {
            /* Paced by the clock */
            Period = 1000000 / max(1, EmuCore.FrameRate());
            if ((LONG)(GetTickCount() - NextTick) < 0)
            {
                Wait = NextTick - GetTickCount();
                MsgWaitForMultipleObjects(0, NULL, FALSE, Wait, QS_ALLINPUT);
                continue;
            }
            EmuRunFrame((LONG)(GetTickCount() - NextTick) > (LONG)Period);
            NextTick += Period;
            if ((LONG)(GetTickCount() - NextTick) > (LONG)(Period * 8))
                NextTick = GetTickCount();
        }

        EmuShowRate();
    }

Done:
    EmuUnloadGame();
    EmuCloseSound();
    EmuSaveSettings();
    return (int)Message.wParam;
}
