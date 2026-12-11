/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     COM test DLL (rpcrt4, combase, coml2, ole32, oleaut32), loaded by dcwin32
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

/*
 * What explorer, shell32 and browseui take from COM before any object of
 * theirs: the apartment (CoInitializeEx, OleInitialize), the task
 * allocator, GUID strings, streams on global memory, structured storage,
 * BSTRs and VARIANTs, and IDispatch calls through DispCallFunc, whose
 * SH-4 version (oleaut32 typelib.c and thunks.c) places the arguments as
 * GCC does: the test methods below check every value they receive.
 * DcComTest shows one line per test in a list box in dcwin32's window and
 * prints them to the debug port.
 */

#define COBJMACROS
#include <windows.h>
#include <objbase.h>
#include <ole2.h>
#include <oleauto.h>

static HWND DcComList;
static ULONG DcComFailures;
static BOOL DcComSummary;

static
VOID
DcComReport(
    _In_ BOOL Passed,
    _In_ PCWSTR Format,
    ...)
{
    WCHAR Line[160];
    CHAR Print[200];
    va_list Arguments;

    va_start(Arguments, Format);
    wvsprintfW(Line, Format, Arguments);
    va_end(Arguments);
    if (!Passed)
        DcComFailures++;

    /* The summary goes first: the list box shows only a few lines */
    if (DcComList)
        SendMessageW(DcComList, LB_INSERTSTRING, DcComSummary ? 0 : (WPARAM)-1, (LPARAM)Line);
    wsprintfA(Print, "dccom: %s %S\r\n", Passed ? "ok  " : "FAIL", Line);
    OutputDebugStringA(Print);
}

static
ULONG
DcComFreeKb(VOID)
{
    MEMORYSTATUS Memory;

    Memory.dwLength = sizeof(Memory);
    GlobalMemoryStatus(&Memory);
    return (ULONG)(Memory.dwAvailPhys / 1024);
}

/*
 * The methods DispCallFunc calls. Their arguments cover the rules of the
 * SH-4 GCC calling convention: a 64-bit integer that no longer fits in
 * r4-r7 goes on the stack while a later word takes the free register,
 * floats go in swapped pairs (fr5, fr4...), doubles in even pairs, and
 * the arguments past the registers on the stack.
 */
typedef struct _DC_COM_OBJECT
{
    const void * const *Vtbl;
    LONG Calls;
    LONG Errors;
} DC_COM_OBJECT;

#define DC_CHECK(Object, Condition) ((Condition) ? (void)0 : (void)(Object)->Errors++)

/* r4 This, r5 a, r6 b, r7 d; c on the stack (64 bits; r7 still free) */
static
HRESULT
STDMETHODCALLTYPE
DcComMethod1(
    DC_COM_OBJECT *This,
    LONG a,
    LONG b,
    LONGLONG c,
    LONG d)
{
    This->Calls++;
    DC_CHECK(This, a == 0x11111111);
    DC_CHECK(This, b == -2);
    DC_CHECK(This, c == 0x3333333344444444LL);
    DC_CHECK(This, d == 0x55);
    return 0x0BADF00D;
}

/* floats and doubles: fr5 a, fr4 b, dr6 c, fr9 d; e r5, f r6:r7, g stack */
static
DOUBLE
STDMETHODCALLTYPE
DcComMethod2(
    DC_COM_OBJECT *This,
    FLOAT a,
    FLOAT b,
    DOUBLE c,
    FLOAT d,
    SHORT e,
    LONGLONG f,
    BYTE g)
{
    This->Calls++;
    DC_CHECK(This, a == 1.5f);
    DC_CHECK(This, b == -2.25f);
    DC_CHECK(This, c == 3.125);
    DC_CHECK(This, d == 4.5f);
    DC_CHECK(This, e == -6);
    DC_CHECK(This, f == -7LL);
    DC_CHECK(This, g == 200);
    return c * 2.0;
}

/* past the FPU registers: 5 doubles (dr4-dr10, then the stack), a float on
   the stack, and a 64-bit result */
static
LONGLONG
STDMETHODCALLTYPE
DcComMethod3(
    DC_COM_OBJECT *This,
    DOUBLE a,
    DOUBLE b,
    DOUBLE c,
    DOUBLE d,
    DOUBLE e,
    FLOAT f,
    LONG g)
{
    This->Calls++;
    DC_CHECK(This, a == 1.0 && b == 2.0 && c == 3.0 && d == 4.0);
    DC_CHECK(This, e == 5.0);
    DC_CHECK(This, f == 6.0f);
    DC_CHECK(This, g == 7);
    return 0x123456789ALL;
}

/* a float result */
static
FLOAT
STDMETHODCALLTYPE
DcComMethod4(
    DC_COM_OBJECT *This,
    LONG a)
{
    This->Calls++;
    return (FLOAT)a / 4.0f;
}

static const void * const DcComVtbl[] =
{
    NULL, NULL, NULL,               /* IUnknown, not called */
    (const void *)DcComMethod1,
    (const void *)DcComMethod2,
    (const void *)DcComMethod3,
    (const void *)DcComMethod4,
};

static
VOID
DcComTestDispCallFunc(VOID)
{
    DC_COM_OBJECT Object = { DcComVtbl, 0, 0 };
    VARIANT Args[8], Result, *ArgPointers[8];
    VARTYPE Types[8];
    HRESULT Status1, Status2, Status3, Status4;
    LONG Result1;
    DOUBLE Result2;
    LONGLONG Result3;
    LONG Result4x1000;
    ULONG i;

    for (i = 0; i < 8; i++)
    {
        VariantInit(&Args[i]);
        ArgPointers[i] = &Args[i];
    }

    /* Method1(a, b, c, d) */
    V_VT(&Args[0]) = VT_I4; V_I4(&Args[0]) = 0x11111111; Types[0] = VT_I4;
    V_VT(&Args[1]) = VT_I4; V_I4(&Args[1]) = -2;         Types[1] = VT_I4;
    V_VT(&Args[2]) = VT_I8; V_I8(&Args[2]) = 0x3333333344444444LL; Types[2] = VT_I8;
    V_VT(&Args[3]) = VT_I4; V_I4(&Args[3]) = 0x55;       Types[3] = VT_I4;
    VariantInit(&Result);
    Status1 = DispCallFunc(&Object, 3 * sizeof(void *), CC_STDCALL, VT_ERROR, 4,
                           Types, ArgPointers, &Result);
    Result1 = V_ERROR(&Result);

    /* Method2(a, b, c, d, e, f, g) */
    V_VT(&Args[0]) = VT_R4; V_R4(&Args[0]) = 1.5f;   Types[0] = VT_R4;
    V_VT(&Args[1]) = VT_R4; V_R4(&Args[1]) = -2.25f; Types[1] = VT_R4;
    V_VT(&Args[2]) = VT_R8; V_R8(&Args[2]) = 3.125;  Types[2] = VT_R8;
    V_VT(&Args[3]) = VT_R4; V_R4(&Args[3]) = 4.5f;   Types[3] = VT_R4;
    V_VT(&Args[4]) = VT_I2; V_I2(&Args[4]) = -6;     Types[4] = VT_I2;
    V_VT(&Args[5]) = VT_I8; V_I8(&Args[5]) = -7;     Types[5] = VT_I8;
    V_VT(&Args[6]) = VT_UI1; V_UI1(&Args[6]) = 200;  Types[6] = VT_UI1;
    VariantInit(&Result);
    Status2 = DispCallFunc(&Object, 4 * sizeof(void *), CC_STDCALL, VT_R8, 7,
                           Types, ArgPointers, &Result);
    Result2 = V_R8(&Result);

    /* Method3(a..e, f, g) */
    for (i = 0; i < 5; i++)
    {
        V_VT(&Args[i]) = VT_R8;
        V_R8(&Args[i]) = (DOUBLE)(i + 1);
        Types[i] = VT_R8;
    }
    V_VT(&Args[5]) = VT_R4; V_R4(&Args[5]) = 6.0f; Types[5] = VT_R4;
    V_VT(&Args[6]) = VT_I4; V_I4(&Args[6]) = 7;    Types[6] = VT_I4;
    VariantInit(&Result);
    Status3 = DispCallFunc(&Object, 5 * sizeof(void *), CC_STDCALL, VT_I8, 7,
                           Types, ArgPointers, &Result);
    Result3 = V_I8(&Result);

    /* Method4(a) */
    V_VT(&Args[0]) = VT_I4; V_I4(&Args[0]) = 9; Types[0] = VT_I4;
    VariantInit(&Result);
    Status4 = DispCallFunc(&Object, 6 * sizeof(void *), CC_STDCALL, VT_R4, 1,
                           Types, ArgPointers, &Result);
    Result4x1000 = (LONG)(V_R4(&Result) * 1000.0f);

    DcComReport(Status1 == S_OK && Status2 == S_OK && Status3 == S_OK && Status4 == S_OK &&
                Object.Calls == 4 && Object.Errors == 0 &&
                Result1 == 0x0BADF00D && Result2 == 6.25 &&
                Result3 == 0x123456789ALL && Result4x1000 == 2250,
                L"DispCallFunc: %ld calls, %ld wrong arguments, results %lx %ld/100 %lx%08lx %ld/1000",
                Object.Calls, Object.Errors, Result1, (LONG)(Result2 * 100.0),
                (ULONG)(Result3 >> 32), (ULONG)Result3, Result4x1000);
}

static
VOID
DcComTestStreams(VOID)
{
    static const CHAR Data[] = "COM on the Dreamcast";
    CHAR Buffer[sizeof(Data)];
    LARGE_INTEGER Zero;
    IStream *Stream = NULL;
    ULONG Written = 0, Read = 0;
    HRESULT Status;

    Status = CreateStreamOnHGlobal(NULL, TRUE, &Stream);
    if (SUCCEEDED(Status))
        Status = IStream_Write(Stream, Data, sizeof(Data), &Written);
    Zero.QuadPart = 0;
    if (SUCCEEDED(Status))
        Status = IStream_Seek(Stream, Zero, STREAM_SEEK_SET, NULL);
    ZeroMemory(Buffer, sizeof(Buffer));
    if (SUCCEEDED(Status))
        Status = IStream_Read(Stream, Buffer, sizeof(Buffer), &Read);
    if (Stream)
        IStream_Release(Stream);
    DcComReport(Status == S_OK && Written == sizeof(Data) && Read == sizeof(Data) &&
                !lstrcmpA(Buffer, Data),
                L"Stream on HGLOBAL: %lx, %lu written, %lu read", Status, Written, Read);
}

static
VOID
DcComTestStorage(VOID)
{
    static const WCHAR Data[] = L"structured storage";
    WCHAR Buffer[RTL_NUMBER_OF(Data)];
    ILockBytes *Bytes = NULL;
    IStorage *Storage = NULL;
    IStream *Stream = NULL;
    STATSTG Stat;
    ULONG Read = 0;
    HRESULT Status;

    Stat.cbSize.QuadPart = 0;
    Status = CreateILockBytesOnHGlobal(NULL, TRUE, &Bytes);
    if (SUCCEEDED(Status))
        Status = StgCreateDocfileOnILockBytes(Bytes,
            STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, &Storage);
    if (SUCCEEDED(Status))
        Status = IStorage_CreateStream(Storage, L"Contents",
            STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &Stream);
    if (SUCCEEDED(Status))
        Status = IStream_Write(Stream, Data, sizeof(Data), NULL);
    if (Stream)
    {
        IStream_Release(Stream);
        Stream = NULL;
    }
    if (SUCCEEDED(Status))
        Status = IStorage_Commit(Storage, STGC_DEFAULT);
    if (SUCCEEDED(Status))
        Status = IStorage_OpenStream(Storage, L"Contents", NULL,
            STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &Stream);
    ZeroMemory(Buffer, sizeof(Buffer));
    if (SUCCEEDED(Status))
        Status = IStream_Read(Stream, Buffer, sizeof(Buffer), &Read);
    if (Stream)
        IStream_Release(Stream);
    if (SUCCEEDED(Status))
        Status = ILockBytes_Stat(Bytes, &Stat, STATFLAG_NONAME);
    if (Storage)
        IStorage_Release(Storage);
    if (Bytes)
        ILockBytes_Release(Bytes);
    DcComReport(Status == S_OK && Read == sizeof(Data) && !lstrcmpW(Buffer, Data),
                L"Docfile on ILockBytes: %lx, %lu bytes read, file %lu bytes",
                Status, Read, Stat.cbSize.LowPart);
}

static
VOID
DcComTestAutomation(VOID)
{
    VARIANT Number, Text;
    SAFEARRAY *Array;
    SAFEARRAYBOUND Bound = { 4, 0 };
    BSTR Hello, World, Joined = NULL;
    LONG Index = 2, Element = 0, Value = 1234;
    HRESULT Status, ArrayStatus = E_FAIL;

    Hello = SysAllocString(L"Hello, ");
    World = SysAllocString(L"COM");
    Status = VarBstrCat(Hello, World, &Joined);

    VariantInit(&Number);
    VariantInit(&Text);
    V_VT(&Number) = VT_I4;
    V_I4(&Number) = 4321;
    if (SUCCEEDED(Status))
        Status = VariantChangeType(&Text, &Number, 0, VT_BSTR);

    Array = SafeArrayCreate(VT_I4, 1, &Bound);
    if (Array)
    {
        ArrayStatus = SafeArrayPutElement(Array, &Index, &Value);
        if (SUCCEEDED(ArrayStatus))
            ArrayStatus = SafeArrayGetElement(Array, &Index, &Element);
        SafeArrayDestroy(Array);
    }

    DcComReport(Status == S_OK && ArrayStatus == S_OK && Joined &&
                !lstrcmpW(Joined, L"Hello, COM") && SysStringLen(Joined) == 10 &&
                V_VT(&Text) == VT_BSTR && !lstrcmpW(V_BSTR(&Text), L"4321") && Element == 1234,
                L"BSTR \"%s\", VARIANT \"%s\", SAFEARRAY %ld (%lx, %lx)",
                Joined ? Joined : L"-", V_VT(&Text) == VT_BSTR ? V_BSTR(&Text) : L"-",
                Element, Status, ArrayStatus);
    SysFreeString(Hello);
    SysFreeString(World);
    SysFreeString(Joined);
    VariantClear(&Text);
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
DcComTest(
    HWND Parent,
    LONG Left,
    LONG Top,
    LONG Right,
    LONG Bottom)
{
    WCHAR GuidText[40], *ClsidText = NULL;
    GUID Guid, Parsed;
    APTTYPE Type = -1;
    APTTYPEQUALIFIER Qualifier = -1;
    IMalloc *Malloc = NULL;
    PVOID Block = NULL;
    HRESULT Status, OleStatus;
    ULONG FreeStart = DcComFreeKb();

    DcComList = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", NULL,
                                WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOINTEGRALHEIGHT,
                                Left, Top, Right - Left, Bottom - Top,
                                Parent, NULL, GetModuleHandleW(NULL), NULL);
    SendMessageW(DcComList, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), FALSE);

    /* The apartment: OleInitialize is what explorer calls */
    OleStatus = OleInitialize(NULL);
    Status = CoGetApartmentType(&Type, &Qualifier);
    DcComReport(OleStatus == S_OK && Status == S_OK && Type == APTTYPE_MAINSTA,
                L"OleInitialize %lx, apartment type %d (main STA %d)",
                OleStatus, Type, APTTYPE_MAINSTA);

    /* The task allocator and GUID strings */
    Status = CoGetMalloc(MEMCTX_TASK, &Malloc);
    if (SUCCEEDED(Status))
    {
        Block = IMalloc_Alloc(Malloc, 100);
        IMalloc_Free(Malloc, Block);
        IMalloc_Release(Malloc);
    }
    CoCreateGuid(&Guid);
    StringFromGUID2(&Guid, GuidText, RTL_NUMBER_OF(GuidText));
    CLSIDFromString(GuidText, &Parsed);
    StringFromCLSID(&CLSID_StdGlobalInterfaceTable, &ClsidText);
    DcComReport(Status == S_OK && Block && IsEqualGUID(&Guid, &Parsed) && ClsidText,
                L"IMalloc %lx, GUID %s", Status, GuidText);
    CoTaskMemFree(ClsidText);

    DcComTestStreams();
    DcComTestStorage();
    DcComTestAutomation();
    DcComTestDispCallFunc();

    DcComSummary = TRUE;
    DcComReport(DcComFailures == 0, L"COM: %lu failures; %lu KB free (%lu before the tests)",
                DcComFailures, DcComFreeKb(), FreeStart);
    /* OLE stays initialized, as in explorer */
    return DcComFailures == 0;
}
