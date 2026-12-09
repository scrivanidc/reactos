/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     What the USER server of winsrv takes from modules the SH-4
 *              port does not have yet
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * - The console server (consrv) is not built: no thread has a console
 *   desktop.
 * - psapi.dll (delay-loaded) and the event log of advapi32 are not built:
 *   the hard error code only uses them to describe and log errors, and
 *   copes with their failure.
 */

#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>
#define NTOS_MODE_USER
#include <ndk/rtltypes.h>
#include <ntstatus.h>

HDESK
NTAPI
GetThreadConsoleDesktop(
    _In_ ULONG_PTR ThreadId,
    _Out_ HDESK *ConsoleDesktop)
{
    if (ConsoleDesktop)
        *ConsoleDesktop = NULL;
    return NULL;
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
