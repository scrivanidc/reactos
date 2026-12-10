/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     What winsrv (USER and console servers) takes from modules the
 *              SH-4 port does not have yet
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * - psapi.dll (delay-loaded) and the event log of advapi32 are not built:
 *   the hard error code only uses them to describe and log errors, and
 *   copes with their failure.
 * - ole32.dll is not built: consrv only uses COM to read the settings of a
 *   console started from a shortcut (.lnk), and falls back to the
 *   defaults when that fails.
 * - shell32.dll is not built: files dropped on a console window are
 *   ignored.
 * - msvcrt.dll is not built: concfg only uses swscanf to read the
 *   "ColorTableNN" registry value names.
 */

#include <stdarg.h>
#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>
#include <objbase.h>
#include <shellapi.h>
#define NTOS_MODE_USER
#include <ndk/rtltypes.h>
#include <ntstatus.h>
#include <initguid.h>

/* The interfaces consrv asks COM for (shortcut settings) */
DEFINE_GUID(CLSID_ShellLink, 0x00021401, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46);
DEFINE_GUID(IID_IShellLinkW, 0x000214F9, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46);
DEFINE_GUID(IID_IPersistFile, 0x0000010B, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46);

VOID
WINAPI
DragAcceptFiles(
    _In_ HWND Window,
    _In_ BOOL Accept)
{
}

UINT
WINAPI
DragQueryFileW(
    _In_ HDROP Drop,
    _In_ UINT File,
    _Out_writes_opt_(Size) LPWSTR FileName,
    _In_ UINT Size)
{
    return 0;
}

VOID
WINAPI
DragFinish(
    _In_ HDROP Drop)
{
}

/*
 * swscanf for what concfg needs: literal characters and decimal integers
 * (%d, with an optional width). Anything else ends the scan.
 */
int
__cdecl
swscanf(
    const wchar_t *String,
    const wchar_t *Format,
    ...)
{
    va_list Arguments;
    int Fields = 0;

    va_start(Arguments, Format);
    while (*Format)
    {
        if (*Format != L'%')
        {
            if (*String != *Format)
                break;
            String++;
            Format++;
            continue;
        }

        Format++;
        {
            int Width = 0, Value = 0, Digits = 0, Negative = 0;

            while ((*Format >= L'0') && (*Format <= L'9'))
                Width = Width * 10 + (*Format++ - L'0');
            if (*Format != L'd')
                break;
            Format++;

            if ((*String == L'-') || (*String == L'+'))
            {
                Negative = (*String == L'-');
                String++;
            }
            while ((*String >= L'0') && (*String <= L'9') && (!Width || (Digits < Width)))
            {
                Value = Value * 10 + (*String++ - L'0');
                Digits++;
            }
            if (!Digits)
                break;
            *va_arg(Arguments, int *) = Negative ? -Value : Value;
            Fields++;
        }
    }
    va_end(Arguments);
    return Fields;
}

HRESULT
WINAPI
CoInitialize(
    _In_opt_ LPVOID Reserved)
{
    return E_NOTIMPL;
}

VOID
WINAPI
CoUninitialize(VOID)
{
}

HRESULT
WINAPI
CoCreateInstance(
    _In_ REFCLSID Clsid,
    _In_opt_ LPUNKNOWN Outer,
    _In_ DWORD ClsContext,
    _In_ REFIID Iid,
    _Out_ LPVOID *Object)
{
    *Object = NULL;
    return REGDB_E_CLASSNOTREG;
}

DWORD
WINAPI
GetProcessImageFileNameW(
    _In_ HANDLE Process,
    _Out_ LPWSTR ImageFileName,
    _In_ DWORD Size)
{
    SetLastError(ERROR_NOT_SUPPORTED);
    return 0;
}

NTSTATUS
NTAPI
ElfRegisterEventSourceW(
    _In_ PUNICODE_STRING UNCServerName,
    _In_ PUNICODE_STRING SourceName,
    _Out_ PHANDLE EventLog)
{
    *EventLog = NULL;
    return STATUS_NOT_IMPLEMENTED;
}

NTSTATUS
NTAPI
ElfDeregisterEventSource(
    _In_ HANDLE EventLog)
{
    return STATUS_SUCCESS;
}

NTSTATUS
NTAPI
ElfReportEventW(
    _In_ HANDLE EventLog,
    _In_ USHORT EventType,
    _In_ USHORT EventCategory,
    _In_ ULONG EventID,
    _In_ PSID UserSID,
    _In_ USHORT NumStrings,
    _In_ ULONG DataSize,
    _In_ PUNICODE_STRING *Strings,
    _In_ PVOID Data,
    _In_ USHORT Flags,
    _Inout_ PULONG RecordNumber,
    _Inout_ PULONG TimeWritten)
{
    return STATUS_NOT_IMPLEMENTED;
}
