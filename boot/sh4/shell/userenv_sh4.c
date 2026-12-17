/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The profile and environment routines of userenv.dll that
 *              shell32 and shlwapi use
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

/*
 * There is no logon: winlogon, the profile service and the user hives are
 * not built, and the programs run as LocalSystem. As on the LiveCD, the
 * user's profile is the Default profile; the directories come from the
 * ProfileList values of the SOFTWARE hive, expanded, as upstream reads
 * them (GetUserProfileDirectoryW reads ProfileList\<SID>\ProfileImagePath
 * upstream, which only the profile service creates). The environment
 * block of a user is the process environment, which dcwin32 (the logon
 * process here) fills with the profile variables.
 */

#include <windef.h>
#include <winbase.h>
#include <winreg.h>
#include <userenv.h>

#define UE_PROFILE_LIST L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList"

/* A ProfileList value, expanded into Buffer (Size characters) */
static
BOOL
UeGetProfileListValue(
    _In_ LPCWSTR Name,
    _Out_writes_opt_(*Size) LPWSTR Buffer,
    _Inout_ LPDWORD Size)
{
    WCHAR Raw[MAX_PATH];
    WCHAR Expanded[MAX_PATH];
    DWORD RawSize = sizeof(Raw) - sizeof(WCHAR);
    DWORD Length;
    HKEY Key;
    LONG Error;

    if (!Size)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    Error = RegOpenKeyExW(HKEY_LOCAL_MACHINE, UE_PROFILE_LIST, 0, KEY_QUERY_VALUE, &Key);
    if (Error == ERROR_SUCCESS)
    {
        Error = RegQueryValueExW(Key, Name, NULL, NULL, (LPBYTE)Raw, &RawSize);
        RegCloseKey(Key);
    }
    if (Error != ERROR_SUCCESS)
    {
        SetLastError(Error);
        return FALSE;
    }
    Raw[RawSize / sizeof(WCHAR)] = L'\0';

    Length = ExpandEnvironmentStringsW(Raw, Expanded, ARRAYSIZE(Expanded));
    if (!Length || Length > ARRAYSIZE(Expanded))
    {
        SetLastError(ERROR_BUFFER_OVERFLOW);
        return FALSE;
    }

    /* Length counts the terminator */
    if (!Buffer || *Size < Length)
    {
        *Size = Length;
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    CopyMemory(Buffer, Expanded, Length * sizeof(WCHAR));
    *Size = Length;
    return TRUE;
}

BOOL
WINAPI
GetUserProfileDirectoryW(
    _In_ HANDLE Token,
    _Out_writes_opt_(*Size) LPWSTR ProfileDir,
    _Inout_ LPDWORD Size)
{
    UNREFERENCED_PARAMETER(Token);
    return UeGetProfileListValue(L"Default", ProfileDir, Size);
}

BOOL
WINAPI
GetDefaultUserProfileDirectoryW(
    _Out_writes_opt_(*Size) LPWSTR ProfileDir,
    _Inout_ LPDWORD Size)
{
    return UeGetProfileListValue(L"Default", ProfileDir, Size);
}

BOOL
WINAPI
GetAllUsersProfileDirectoryW(
    _Out_writes_opt_(*Size) LPWSTR ProfileDir,
    _Inout_ LPDWORD Size)
{
    return UeGetProfileListValue(L"ProgramData", ProfileDir, Size);
}

BOOL
WINAPI
CreateEnvironmentBlock(
    _Out_ LPVOID *Environment,
    _In_opt_ HANDLE Token,
    _In_ BOOL Inherit)
{
    LPWCH Strings, End;
    SIZE_T Bytes;
    LPVOID Block;

    UNREFERENCED_PARAMETER(Token);
    UNREFERENCED_PARAMETER(Inherit);

    if (!Environment)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    Strings = GetEnvironmentStringsW();
    if (!Strings)
        return FALSE;
    for (End = Strings; *End; End += lstrlenW(End) + 1)
        ;
    Bytes = (End - Strings + 1) * sizeof(WCHAR);

    Block = HeapAlloc(GetProcessHeap(), 0, Bytes);
    if (Block)
        CopyMemory(Block, Strings, Bytes);
    FreeEnvironmentStringsW(Strings);
    if (!Block)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    *Environment = Block;
    return TRUE;
}

BOOL
WINAPI
DestroyEnvironmentBlock(
    _In_ LPVOID Environment)
{
    if (!Environment)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    return HeapFree(GetProcessHeap(), 0, Environment);
}

BOOL
WINAPI
ExpandEnvironmentStringsForUserW(
    _In_opt_ HANDLE Token,
    _In_ LPCWSTR Source,
    _Out_writes_(Size) LPWSTR Destination,
    _In_ DWORD Size)
{
    DWORD Length;

    UNREFERENCED_PARAMETER(Token);
    if (!Source || !Destination || !Size)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    Length = ExpandEnvironmentStringsW(Source, Destination, Size);
    if (Length > Size)
    {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    return Length != 0;
}

BOOL
WINAPI
ExpandEnvironmentStringsForUserA(
    _In_opt_ HANDLE Token,
    _In_ LPCSTR Source,
    _Out_writes_(Size) LPSTR Destination,
    _In_ DWORD Size)
{
    DWORD Length;

    UNREFERENCED_PARAMETER(Token);
    if (!Source || !Destination || !Size)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    Length = ExpandEnvironmentStringsA(Source, Destination, Size);
    if (Length > Size)
    {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    return Length != 0;
}

/*
 * A user's profile, as the service control manager loads it for a service
 * running under an account: every user has the Default profile here, whose
 * registry is the .DEFAULT hive (HKEY_USERS\.DEFAULT, the current user of
 * every process), so loading it opens that key.
 */
BOOL
WINAPI
LoadUserProfileW(
    _In_ HANDLE Token,
    _Inout_ LPPROFILEINFOW ProfileInfo)
{
    HKEY Key;
    LONG Error;

    UNREFERENCED_PARAMETER(Token);
    if (!ProfileInfo || ProfileInfo->dwSize != sizeof(*ProfileInfo) || !ProfileInfo->lpUserName)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    Error = RegOpenKeyExW(HKEY_USERS, L".DEFAULT", 0, KEY_ALL_ACCESS, &Key);
    if (Error != ERROR_SUCCESS)
    {
        SetLastError(Error);
        return FALSE;
    }
    ProfileInfo->hProfile = (HANDLE)Key;
    return TRUE;
}

BOOL
WINAPI
UnloadUserProfile(
    _In_ HANDLE Token,
    _In_ HANDLE Profile)
{
    UNREFERENCED_PARAMETER(Token);
    if (!Profile)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    RegCloseKey((HKEY)Profile);
    return TRUE;
}

BOOL
WINAPI
DllMain(
    _In_ HINSTANCE Instance,
    _In_ DWORD Reason,
    _In_ LPVOID Reserved)
{
    if (Reason == DLL_PROCESS_ATTACH)
        DisableThreadLibraryCalls(Instance);
    return TRUE;
}
