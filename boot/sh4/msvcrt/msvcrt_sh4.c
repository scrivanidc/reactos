/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The routines of msvcrt.dll that ntdll does not export
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The heap (the process heap), errno, the current directory routines and
 * a stdio subset: files opened for reading in text mode ("\r\n" becomes
 * "\n", Ctrl-Z ends the file), read line by line with fgetws. There are
 * no pipes yet (_wpopen fails), and errno is one variable for the whole
 * process. msvcrt_sh4.spec lists the exports; ntdll has the rest.
 */

#include <stdarg.h>
#include <windows.h>

/* errno values (errno.h) */
#define MSVCRT_ENOENT   2
#define MSVCRT_EBADF    9
#define MSVCRT_ENOMEM   12
#define MSVCRT_EACCES   13
#define MSVCRT_EINVAL   22
#define MSVCRT_EMFILE   24
#define MSVCRT_ENOSYS   40
#define MSVCRT_ERANGE   34

/* ntdll */
int __cdecl _vsnwprintf(wchar_t *Buffer, size_t Count, const wchar_t *Format, va_list Args);

BOOL WINAPI DllMain(HINSTANCE Instance, DWORD Reason, LPVOID Reserved);

static int MsvcrtErrno;

int *__cdecl _errno(void)
{
    return &MsvcrtErrno;
}

/* Win32 errors to errno (the common ones) */
static void MsvcrtSetErrnoFromWin32(DWORD Error)
{
    switch (Error)
    {
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
        case ERROR_INVALID_DRIVE:
        case ERROR_BAD_PATHNAME:
        case ERROR_BAD_NETPATH:
            MsvcrtErrno = MSVCRT_ENOENT;
            break;
        case ERROR_ACCESS_DENIED:
        case ERROR_SHARING_VIOLATION:
        case ERROR_LOCK_VIOLATION:
            MsvcrtErrno = MSVCRT_EACCES;
            break;
        case ERROR_TOO_MANY_OPEN_FILES:
            MsvcrtErrno = MSVCRT_EMFILE;
            break;
        case ERROR_NOT_ENOUGH_MEMORY:
        case ERROR_OUTOFMEMORY:
            MsvcrtErrno = MSVCRT_ENOMEM;
            break;
        default:
            MsvcrtErrno = MSVCRT_EINVAL;
            break;
    }
}

/* Heap */

void *__cdecl malloc(size_t Size)
{
    void *Block = HeapAlloc(GetProcessHeap(), 0, Size ? Size : 1);
    if (!Block)
        MsvcrtErrno = MSVCRT_ENOMEM;
    return Block;
}

void __cdecl free(void *Block)
{
    if (Block)
        HeapFree(GetProcessHeap(), 0, Block);
}

void *__cdecl realloc(void *Block, size_t Size)
{
    void *NewBlock;

    if (!Block)
        return malloc(Size);
    if (!Size)
    {
        free(Block);
        return NULL;
    }
    NewBlock = HeapReAlloc(GetProcessHeap(), 0, Block, Size);
    if (!NewBlock)
        MsvcrtErrno = MSVCRT_ENOMEM;
    return NewBlock;
}

void *__cdecl calloc(size_t Count, size_t Size)
{
    size_t Total;
    void *Block;

    if (Size && Count > ((size_t)-1) / Size)
    {
        MsvcrtErrno = MSVCRT_ENOMEM;
        return NULL;
    }
    Total = Count * Size;
    Block = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Total ? Total : 1);
    if (!Block)
        MsvcrtErrno = MSVCRT_ENOMEM;
    return Block;
}

/* Strings */

wchar_t *__cdecl _wcsdup(const wchar_t *String)
{
    size_t Size;
    wchar_t *Copy;

    if (!String)
        return NULL;
    Size = (lstrlenW(String) + 1) * sizeof(wchar_t);
    Copy = malloc(Size);
    if (Copy)
        CopyMemory(Copy, String, Size);
    return Copy;
}

wchar_t *__cdecl _wcsnset(wchar_t *String, wchar_t Char, size_t Count)
{
    wchar_t *Pointer = String;

    while (Count-- && *Pointer)
        *Pointer++ = Char;
    return String;
}

static BOOL MsvcrtIsDelimiter(wchar_t Char, const wchar_t *Delimiters)
{
    while (*Delimiters)
    {
        if (*Delimiters++ == Char)
            return TRUE;
    }
    return FALSE;
}

wchar_t *__cdecl wcstok(wchar_t *String, const wchar_t *Delimiters)
{
    static wchar_t *Next;
    wchar_t *Token;

    if (!String)
        String = Next;
    if (!String)
        return NULL;

    while (*String && MsvcrtIsDelimiter(*String, Delimiters))
        String++;
    if (!*String)
    {
        Next = NULL;
        return NULL;
    }

    Token = String;
    while (*String && !MsvcrtIsDelimiter(*String, Delimiters))
        String++;
    if (*String)
    {
        *String = L'\0';
        Next = String + 1;
    }
    else
    {
        Next = NULL;
    }
    return Token;
}

/* The pre-C99 form msvcrt exports: no buffer size */
int __cdecl vswprintf(wchar_t *Buffer, const wchar_t *Format, va_list Args)
{
    return _vsnwprintf(Buffer, 0x7FFFFFFF / sizeof(wchar_t), Format, Args);
}

/* The msvcrt generator, so that sequences match Windows for a seed */
static unsigned int MsvcrtRandSeed = 1;

void __cdecl srand(unsigned int Seed)
{
    MsvcrtRandSeed = Seed;
}

int __cdecl rand(void)
{
    MsvcrtRandSeed = MsvcrtRandSeed * 214013 + 2531011;
    return (MsvcrtRandSeed >> 16) & 0x7FFF;
}

/* Directories and drives */

static WCHAR MsvcrtUpperDrive(WCHAR Letter)
{
    if (Letter >= L'a' && Letter <= L'z')
        Letter -= L'a' - L'A';
    return Letter;
}

int __cdecl _getdrive(void)
{
    WCHAR Path[MAX_PATH];
    DWORD Length = GetCurrentDirectoryW(MAX_PATH, Path);

    if (Length >= 2 && Length < MAX_PATH && Path[1] == L':')
        return MsvcrtUpperDrive(Path[0]) - L'A' + 1;
    return 0;
}

int __cdecl _wchdir(const wchar_t *Path)
{
    WCHAR Current[MAX_PATH];
    WCHAR Variable[4];
    DWORD Length;

    if (!SetCurrentDirectoryW(Path))
    {
        MsvcrtSetErrnoFromWin32(GetLastError());
        return -1;
    }

    /* Each drive's current directory lives in an "=X:" variable */
    Length = GetCurrentDirectoryW(MAX_PATH, Current);
    if (Length >= 2 && Length < MAX_PATH && Current[1] == L':')
    {
        Variable[0] = L'=';
        Variable[1] = MsvcrtUpperDrive(Current[0]);
        Variable[2] = L':';
        Variable[3] = L'\0';
        SetEnvironmentVariableW(Variable, Current);
    }
    return 0;
}

/* Copy a path into the caller's buffer, or into a new one (Buffer NULL) */
static wchar_t *MsvcrtReturnPath(const WCHAR *Path, DWORD Length, wchar_t *Buffer, int Size)
{
    if (!Buffer)
    {
        if (Size < (int)Length + 1)
            Size = Length + 1;
        Buffer = malloc(Size * sizeof(wchar_t));
        if (!Buffer)
            return NULL;
    }
    else if (Size < (int)Length + 1)
    {
        MsvcrtErrno = MSVCRT_ERANGE;
        return NULL;
    }
    CopyMemory(Buffer, Path, (Length + 1) * sizeof(WCHAR));
    return Buffer;
}

wchar_t *__cdecl _wgetcwd(wchar_t *Buffer, int Size)
{
    WCHAR Path[MAX_PATH];
    DWORD Length = GetCurrentDirectoryW(MAX_PATH, Path);

    if (!Length || Length >= MAX_PATH)
    {
        MsvcrtErrno = Length ? MSVCRT_ERANGE : MSVCRT_ENOENT;
        return NULL;
    }
    return MsvcrtReturnPath(Path, Length, Buffer, Size);
}

/* Drive: 0 for the current drive, 1 for A:... */
wchar_t *__cdecl _wgetdcwd(int Drive, wchar_t *Buffer, int Size)
{
    WCHAR Root[3];
    WCHAR Path[MAX_PATH];
    LPWSTR FilePart;
    DWORD Length;

    if (Drive == 0 || Drive == _getdrive())
        return _wgetcwd(Buffer, Size);

    if (Drive < 1 || Drive > 26)
    {
        MsvcrtErrno = MSVCRT_EACCES;
        return NULL;
    }

    /* "X:" alone means the current directory of drive X */
    Root[0] = (WCHAR)(L'A' + Drive - 1);
    Root[1] = L':';
    Root[2] = L'\0';
    Length = GetFullPathNameW(Root, MAX_PATH, Path, &FilePart);
    if (!Length || Length >= MAX_PATH)
    {
        MsvcrtErrno = Length ? MSVCRT_ERANGE : MSVCRT_EACCES;
        return NULL;
    }
    return MsvcrtReturnPath(Path, Length, Buffer, Size);
}

/* stdio */

#define MSVCRT_FILE_BUFFER 512

typedef struct _MSVCRT_FILE
{
    HANDLE Handle;
    BOOL Eof;
    DWORD Position;
    DWORD Length;
    BYTE Buffer[MSVCRT_FILE_BUFFER];
} MSVCRT_FILE;

MSVCRT_FILE *__cdecl _wfopen(const wchar_t *Name, const wchar_t *Mode)
{
    MSVCRT_FILE *File;
    HANDLE Handle;

    if (!Name || !Mode)
    {
        MsvcrtErrno = MSVCRT_EINVAL;
        return NULL;
    }

    /* Reading only: what the programs built so far do */
    if (Mode[0] != L'r' || MsvcrtIsDelimiter(L'+', Mode))
    {
        MsvcrtErrno = MSVCRT_EINVAL;
        return NULL;
    }

    Handle = CreateFileW(Name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (Handle == INVALID_HANDLE_VALUE)
    {
        MsvcrtSetErrnoFromWin32(GetLastError());
        return NULL;
    }

    File = malloc(sizeof(*File));
    if (!File)
    {
        CloseHandle(Handle);
        return NULL;
    }
    File->Handle = Handle;
    File->Eof = FALSE;
    File->Position = 0;
    File->Length = 0;
    return File;
}

int __cdecl fclose(MSVCRT_FILE *File)
{
    if (!File)
    {
        MsvcrtErrno = MSVCRT_EBADF;
        return -1;
    }
    CloseHandle(File->Handle);
    free(File);
    return 0;
}

/* The next byte of the file in text mode, or -1 at its end */
static int MsvcrtReadByte(MSVCRT_FILE *File)
{
    BYTE Byte;

    for (;;)
    {
        if (File->Eof)
            return -1;
        if (File->Position == File->Length)
        {
            DWORD Read;

            File->Position = 0;
            File->Length = 0;
            if (!ReadFile(File->Handle, File->Buffer, sizeof(File->Buffer), &Read, NULL) || !Read)
            {
                File->Eof = TRUE;
                return -1;
            }
            File->Length = Read;
        }
        Byte = File->Buffer[File->Position++];

        /* Ctrl-Z ends a text file; "\r\n" is "\n" */
        if (Byte == 0x1A)
        {
            File->Eof = TRUE;
            return -1;
        }
        if (Byte == '\r')
            continue;
        return Byte;
    }
}

/* Lines are in the ANSI code page */
wchar_t *__cdecl fgetws(wchar_t *Buffer, int Count, MSVCRT_FILE *File)
{
    int Index = 0;
    int Byte = 0;

    if (!Buffer || Count <= 0 || !File)
    {
        MsvcrtErrno = MSVCRT_EINVAL;
        return NULL;
    }

    while (Index < Count - 1)
    {
        CHAR Ansi[2];
        int AnsiLength = 1;

        Byte = MsvcrtReadByte(File);
        if (Byte < 0)
            break;
        Ansi[0] = (CHAR)Byte;
        if (IsDBCSLeadByte((BYTE)Byte))
        {
            int Trail = MsvcrtReadByte(File);
            if (Trail >= 0)
                Ansi[AnsiLength++] = (CHAR)Trail;
        }
        if (!MultiByteToWideChar(CP_ACP, 0, Ansi, AnsiLength, &Buffer[Index], 1))
            Buffer[Index] = (wchar_t)(BYTE)Ansi[0];
        if (Buffer[Index++] == L'\n')
            break;
    }

    if (Index == 0)
        return NULL;
    Buffer[Index] = L'\0';
    return Buffer;
}

/* There are no pipes yet: commands cannot feed FOR /F */
MSVCRT_FILE *__cdecl _wpopen(const wchar_t *Command, const wchar_t *Mode)
{
    UNREFERENCED_PARAMETER(Command);
    UNREFERENCED_PARAMETER(Mode);
    MsvcrtErrno = MSVCRT_ENOSYS;
    return NULL;
}

int __cdecl _pclose(MSVCRT_FILE *File)
{
    UNREFERENCED_PARAMETER(File);
    MsvcrtErrno = MSVCRT_EBADF;
    return -1;
}

BOOL WINAPI DllMain(HINSTANCE Instance, DWORD Reason, LPVOID Reserved)
{
    UNREFERENCED_PARAMETER(Reserved);
    if (Reason == DLL_PROCESS_ATTACH)
        DisableThreadLibraryCalls(Instance);
    return TRUE;
}
