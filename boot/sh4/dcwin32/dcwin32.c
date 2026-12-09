/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Win32 test program, started by smss as the initial command
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Exercises kernel32 without a console or a window (there is no console
 * server or win32k yet, so it is a GUI-subsystem image that opens none):
 * system information, files, a thread, and a child process created with
 * CreateProcess (the kernel32 -> csrss/basesrv path). The output goes to
 * the boot screen and, through OutputDebugString, to the serial port.
 * It never exits: smss treats the end of the initial command as fatal.
 */

#include <stdarg.h>

#define WIN32_NO_STATUS
#include <windows.h>

#define NTOS_MODE_USER
#include <ndk/exfuncs.h>
#include <ndk/rtlfuncs.h>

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

/*
 * Paging to the SD card. In ReactOS only the old memory manager pages out,
 * and to the paging file only the private copies of mapped file pages
 * (copy on write); ARM3 memory (private allocations, paging-file sections,
 * pools) stays in RAM. So: a 10 MB file on the card mapped copy-on-write,
 * every page modified (each becomes a private copy, more than the free
 * memory), then checked.
 */
#define DC_PAGING_TEST_SIZE     (10 * 1024 * 1024)

static
BOOL
DcMakePagingTestFile(
    _In_ HANDLE File)
{
    static UCHAR Zeros[64 * 1024];
    DWORD Done, Written;

    if (GetFileSize(File, NULL) >= DC_PAGING_TEST_SIZE)
        return TRUE;

    DcPrint("dcwin32: creating C:\\dcpage.bin (%lu MB, once)\r\n",
            (ULONG)(DC_PAGING_TEST_SIZE >> 20));
    SetFilePointer(File, 0, NULL, FILE_BEGIN);
    for (Done = 0; Done < DC_PAGING_TEST_SIZE; Done += sizeof(Zeros))
    {
        if (!WriteFile(File, Zeros, sizeof(Zeros), &Written, NULL) || (Written != sizeof(Zeros)))
            return FALSE;
    }
    return FlushFileBuffers(File);
}

static
VOID
DcTestPaging(VOID)
{
    MEMORYSTATUS Memory;
    HANDLE File, Mapping;
    PULONG View;
    ULONG Pages = DC_PAGING_TEST_SIZE / 4096, Page, Bad = 0;
    DWORD Start;

    Memory.dwLength = sizeof(Memory);
    GlobalMemoryStatus(&Memory);
    DcPrint("dcwin32: commit limit %lu KB (RAM + paging file), %lu KB left; memory %lu KB free\r\n",
            (ULONG)(Memory.dwTotalPageFile / 1024), (ULONG)(Memory.dwAvailPageFile / 1024),
            (ULONG)(Memory.dwAvailPhys / 1024));

    File = CreateFileA("C:\\dcpage.bin", GENERIC_READ | GENERIC_WRITE, 0, NULL,
                       OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (File == INVALID_HANDLE_VALUE)
    {
        DcPrint("dcwin32: cannot open C:\\dcpage.bin, error %lu\r\n", GetLastError());
        return;
    }
    if (!DcMakePagingTestFile(File))
    {
        DcPrint("dcwin32: cannot write C:\\dcpage.bin, error %lu\r\n", GetLastError());
        CloseHandle(File);
        return;
    }

    Mapping = CreateFileMappingA(File, NULL, PAGE_WRITECOPY, 0, 0, NULL);
    CloseHandle(File);
    if (!Mapping)
    {
        DcPrint("dcwin32: CreateFileMapping failed, error %lu\r\n", GetLastError());
        return;
    }
    View = MapViewOfFile(Mapping, FILE_MAP_COPY, 0, 0, DC_PAGING_TEST_SIZE);
    if (!View)
    {
        DcPrint("dcwin32: MapViewOfFile failed, error %lu\r\n", GetLastError());
        CloseHandle(Mapping);
        return;
    }

    /* Every page gets its number in its first and last word */
    Start = GetTickCount();
    for (Page = 0; Page < Pages; Page++)
    {
        View[Page * 1024] = Page ^ 0x5A5A0000;
        View[Page * 1024 + 1023] = ~Page;
        if ((Page % 256) == 255)
        {
            GlobalMemoryStatus(&Memory);
            DcPrint("dcwin32: wrote %lu MB, %lu s, %lu KB free, commit %lu KB left\r\n",
                    (Page + 1) / 256, (GetTickCount() - Start) / 1000,
                    (ULONG)(Memory.dwAvailPhys / 1024), (ULONG)(Memory.dwAvailPageFile / 1024));
        }
    }

    Start = GetTickCount();
    for (Page = 0; Page < Pages; Page++)
    {
        if ((View[Page * 1024] != (Page ^ 0x5A5A0000)) || (View[Page * 1024 + 1023] != ~Page))
            Bad++;
        if ((Page % 256) == 255)
        {
            DcPrint("dcwin32: checked %lu MB, %lu s, %lu bad pages\r\n",
                    (Page + 1) / 256, (GetTickCount() - Start) / 1000, Bad);
        }
    }
    DcPrint("dcwin32: paging test: %lu MB through the paging file, %lu bad pages\r\n",
            (ULONG)(DC_PAGING_TEST_SIZE >> 20), Bad);

    UnmapViewOfFile(View);
    CloseHandle(Mapping);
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

DWORD
WINAPI
DcWin32Startup(VOID)
{
    MEMORYSTATUS Memory;
    PCSTR CommandLine = GetCommandLineA();

    /* The child that DcTestProcess starts */
    if (strstr(CommandLine, " child"))
    {
        DcPrint("dcwin32: child process %lu running, command line \"%s\"\r\n",
                GetCurrentProcessId(), CommandLine);
        Sleep(1000);
        ExitProcess(42);
    }

    DcPrint("\r\ndcwin32: Win32 (kernel32) on the Dreamcast (SH-4), process %lu\r\n",
            GetCurrentProcessId());
    DcTestSystem();
    DcTestFiles();
    DcTestWrite();
    DcTestResources();
    DcTestThread();
    DcTestProcess();
    DcTestPaging();
    DcPrint("dcwin32: tests done\r\n");

    /* Report every 10 seconds, forever */
    for (;;)
    {
        Memory.dwLength = sizeof(Memory);
        GlobalMemoryStatus(&Memory);
        DcPrint("dcwin32: up %lu s, %lu KB free\r\n",
                GetTickCount() / 1000, (ULONG)(Memory.dwAvailPhys / 1024));
        Sleep(10000);
    }
}

/* EOF */
