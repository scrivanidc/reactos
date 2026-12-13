/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Shell test DLL (shlwapi, shcore, kernelbase_ros), loaded by dcwin32
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

/*
 * What explorer and shell32 use of shlwapi: paths, strings and URLs (most
 * forwarded to kernelbase_ros), the registry, streams (forwarded to
 * shcore), and the C++ objects (a property bag on memory). DcShellTest
 * shows one line per test in a list box in dcwin32's window, the summary
 * first, and prints them to the debug port.
 */

#define COBJMACROS
#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <shlwapi.h>

static HWND DcShellList;
static ULONG DcShellFailures;
static BOOL DcShellSummary;

static
VOID
DcShellReport(
    _In_ BOOL Passed,
    _In_ PCWSTR Format,
    ...)
{
    WCHAR Line[200];
    CHAR Print[240];
    va_list Arguments;

    va_start(Arguments, Format);
    wvnsprintfW(Line, RTL_NUMBER_OF(Line), Format, Arguments);
    va_end(Arguments);
    if (!Passed)
        DcShellFailures++;

    /* The summary goes first */
    if (DcShellList)
        SendMessageW(DcShellList, LB_INSERTSTRING, DcShellSummary ? 0 : (WPARAM)-1, (LPARAM)Line);
    wnsprintfA(Print, sizeof(Print), "dcshell: %s %S\r\n", Passed ? "ok  " : "FAIL", Line);
    OutputDebugStringA(Print);
}

static
ULONG
DcShellFreeKb(VOID)
{
    MEMORYSTATUS Memory;

    Memory.dwLength = sizeof(Memory);
    GlobalMemoryStatus(&Memory);
    return (ULONG)(Memory.dwAvailPhys / 1024);
}

/* Paths: shlwapi's own functions and the ones forwarded to kernelbase_ros */
static
VOID
DcShellTestPaths(VOID)
{
    WCHAR Path[MAX_PATH], Directory[MAX_PATH], FromUrl[MAX_PATH];
    DWORD FromUrlLength = RTL_NUMBER_OF(FromUrl);
    PWSTR Extension;
    BOOL Exists, IsDirectory;
    HRESULT Status;

    PathCombineW(Path, L"C:\\ReactOS\\System32\\drivers", L"..\\shlwapi.dll");
    Extension = PathFindExtensionW(Path);
    lstrcpynW(Directory, Path, RTL_NUMBER_OF(Directory));
    PathRemoveFileSpecW(Directory);
    Exists = PathFileExistsW(Path);
    IsDirectory = PathIsDirectoryW(Directory);
    Status = PathCreateFromUrlW(L"file:///C:/ReactOS/System32", FromUrl, &FromUrlLength, 0);

    DcShellReport(!lstrcmpiW(Path, L"C:\\ReactOS\\System32\\shlwapi.dll") &&
                  !lstrcmpW(Extension, L".dll") && Exists && IsDirectory &&
                  Status == S_OK && !lstrcmpiW(FromUrl, L"C:\\ReactOS\\System32"),
                  L"Paths: %s, exists %d, folder %d, from URL %s (%lx)",
                  Path, Exists, IsDirectory, FromUrl, Status);
}

/* Strings and URLs */
static
VOID
DcShellTestStrings(VOID)
{
    WCHAR Size[32], Escaped[64], Formatted[64];
    DWORD EscapedLength = RTL_NUMBER_OF(Escaped);
    INT Logical;
    LONGLONG Number = 0;
    HRESULT Status;

    Logical = StrCmpLogicalW(L"file2", L"file10");
    StrFormatByteSizeW(1536000, Size, RTL_NUMBER_OF(Size));
    Status = UrlEscapeW(L"http://dc/a b?c", Escaped, &EscapedLength, URL_ESCAPE_SPACES_ONLY);
    StrToInt64ExW(L"0x7fffffff1", STIF_SUPPORT_HEX, &Number);
    wnsprintfW(Formatted, RTL_NUMBER_OF(Formatted), L"%s-%04d", L"dc", 42);

    DcShellReport(Logical < 0 && !lstrcmpW(Size, L"1.46 MB") && Status == S_OK &&
                  !lstrcmpW(Escaped, L"http://dc/a%20b?c") && Number == 0x7fffffff1LL &&
                  !lstrcmpW(Formatted, L"dc-0042"),
                  L"Strings: logical %d, %s, %s, %lx%08lx, %s",
                  Logical, Size, Escaped, (ULONG)(Number >> 32), (ULONG)Number, Formatted);
}

/* The registry */
static
VOID
DcShellTestRegistry(VOID)
{
    WCHAR Product[64];
    DWORD Type = 0, Size = sizeof(Product), Error;

    Product[0] = 0;
    Error = SHGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",
                        L"ProductName", &Type, Product, &Size);
    DcShellReport(Error == ERROR_SUCCESS && Type == REG_SZ && !lstrcmpW(Product, L"ReactOS"),
                  L"Registry: product name \"%s\" (error %lu, type %lu)", Product, Error, Type);
}

/* Streams: on memory and on a file (both forwarded to shcore) */
static
VOID
DcShellTestStreams(VOID)
{
    static const BYTE Data[] = "shcore memory stream";
    BYTE Buffer[sizeof(Data)], Header[2] = { 0, 0 };
    LARGE_INTEGER Zero;
    IStream *Memory, *File = NULL;
    ULONG Read = 0, HeaderRead = 0;
    HRESULT Status, FileStatus;

    ZeroMemory(Buffer, sizeof(Buffer));
    Memory = SHCreateMemStream(NULL, 0);
    Status = Memory ? IStream_Write(Memory, Data, sizeof(Data), NULL) : E_OUTOFMEMORY;
    Zero.QuadPart = 0;
    if (SUCCEEDED(Status))
        Status = IStream_Seek(Memory, Zero, STREAM_SEEK_SET, NULL);
    if (SUCCEEDED(Status))
        Status = IStream_Read(Memory, Buffer, sizeof(Buffer), &Read);
    if (Memory)
        IStream_Release(Memory);

    FileStatus = SHCreateStreamOnFileEx(L"C:\\ReactOS\\System32\\shlwapi.dll",
                                        STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, NULL, &File);
    if (SUCCEEDED(FileStatus))
    {
        FileStatus = IStream_Read(File, Header, sizeof(Header), &HeaderRead);
        IStream_Release(File);
    }

    DcShellReport(Status == S_OK && Read == sizeof(Data) && !memcmp(Buffer, Data, sizeof(Data)) &&
                  FileStatus == S_OK && HeaderRead == 2 && Header[0] == 'M' && Header[1] == 'Z',
                  L"Streams: memory %lx (%lu bytes), file %lx (\"%c%c\")",
                  Status, Read, FileStatus, Header[0], Header[1]);
}

/* The C++ property bag of propbag.cpp, by ordinal */
typedef HRESULT (WINAPI *PDC_CREATE_BAG)(DWORD, REFIID, void **);
typedef HRESULT (WINAPI *PDC_READ_LONG)(IPropertyBag *, LPCWSTR, LPLONG);
typedef BOOL (WINAPI *PDC_IS_OS)(DWORD);

static
VOID
DcShellTestObjects(VOID)
{
    HMODULE Shlwapi = GetModuleHandleW(L"shlwapi.dll");
    PDC_CREATE_BAG CreateBag = (PDC_CREATE_BAG)GetProcAddress(Shlwapi, (LPCSTR)477);
    PDC_READ_LONG ReadLong = (PDC_READ_LONG)GetProcAddress(Shlwapi, (LPCSTR)496);
    PDC_IS_OS IsOs = (PDC_IS_OS)GetProcAddress(Shlwapi, (LPCSTR)437);
    IPropertyBag *Bag = NULL;
    VARIANT Value;
    LONG Number = 0;
    HRESULT Status = E_FAIL;
    BOOL Nt = FALSE;

    if (CreateBag && ReadLong)
    {
        Status = CreateBag(STGM_READWRITE, &IID_IPropertyBag, (void **)&Bag);
        if (SUCCEEDED(Status))
        {
            VariantInit(&Value);
            V_VT(&Value) = VT_I4;
            V_I4(&Value) = 1998;
            Status = IPropertyBag_Write(Bag, L"Dreamcast", &Value);
            if (SUCCEEDED(Status))
                Status = ReadLong(Bag, L"Dreamcast", &Number);
            IPropertyBag_Release(Bag);
        }
    }
    if (IsOs)
        Nt = IsOs(OS_NT);

    DcShellReport(Status == S_OK && Number == 1998 && Nt,
                  L"C++ property bag %lx, value %ld; IsOS(OS_NT) %d", Status, Number, Nt);
}

BOOL
WINAPI
DllMain(
    HINSTANCE Instance,
    DWORD Reason,
    LPVOID Reserved)
{
    if (Reason == DLL_PROCESS_ATTACH)
        DisableThreadLibraryCalls(Instance);
    return TRUE;
}

BOOL
WINAPI
DcShellTest(
    HWND Parent,
    LONG Left,
    LONG Top,
    LONG Right,
    LONG Bottom)
{
    ULONG FreeStart = DcShellFreeKb();

    DcShellList = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", NULL,
                                  WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOINTEGRALHEIGHT,
                                  Left, Top, Right - Left, Bottom - Top,
                                  Parent, NULL, GetModuleHandleW(NULL), NULL);
    SendMessageW(DcShellList, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), FALSE);

    DcShellTestPaths();
    DcShellTestStrings();
    DcShellTestRegistry();
    DcShellTestStreams();
    DcShellTestObjects();

    DcShellSummary = TRUE;
    DcShellReport(DcShellFailures == 0, L"Shell: %lu failures; %lu KB free (%lu before the tests)",
                  DcShellFailures, DcShellFreeKb(), FreeStart);
    return DcShellFailures == 0;
}
