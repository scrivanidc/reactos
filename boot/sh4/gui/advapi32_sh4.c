/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Entry point of the reduced advapi32.dll of the SH-4 port
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The SH-4 port's advapi32.dll holds only the registry API (reg/reg.c,
 * reg/hkcr.c), what user32 and gdi32 need: the full DLL brings RPC, the
 * service control manager and cryptography, too large for 16 MB for now.
 * Its exports are the Reg* entries of advapi32.spec, SystemFunction036 and
 * the security, token and service routines the other DLLs use (boot/sh4/gui).
 */

#include <windef.h>
#include <winbase.h>

BOOL WINAPI RegInitialize(VOID);
BOOL WINAPI RegCleanup(VOID);

BOOL
WINAPI
DllMain(
    _In_ HINSTANCE Instance,
    _In_ DWORD Reason,
    _In_ LPVOID Reserved)
{
    switch (Reason)
    {
        case DLL_PROCESS_ATTACH:
            DisableThreadLibraryCalls(Instance);
            return RegInitialize();

        case DLL_PROCESS_DETACH:
            RegCleanup();
            break;
    }
    return TRUE;
}

ULONG NTAPI RtlRandom(_Inout_ PULONG Seed);

/*
 * SystemFunction036 (RtlGenRandom), as in misc/sysfunc.c: pseudo random
 * bytes from RtlRandom, seeded from the performance counter. NOT
 * cryptographically safe (msvcrt's rand_s uses it).
 */
BOOLEAN
WINAPI
SystemFunction036(
    _Out_writes_bytes_(Length) PVOID Buffer,
    _In_ ULONG Length)
{
    static ULONG Counter = 17;
    LARGE_INTEGER Time;
    PBYTE Byte = Buffer;
    ULONG Seed, Random;

    if (!Buffer || !Length)
        return TRUE;

    QueryPerformanceCounter(&Time);
    Seed = Time.LowPart ^ Time.HighPart ^ (Counter++ * 0x9E3779B9);

    while (Length >= sizeof(ULONG))
    {
        Random = RtlRandom(&Seed);
        CopyMemory(Byte, &Random, sizeof(ULONG));
        Byte += sizeof(ULONG);
        Length -= sizeof(ULONG);
    }
    if (Length)
    {
        Random = RtlRandom(&Seed);
        CopyMemory(Byte, &Random, Length);
    }
    return TRUE;
}

/* Security identifiers (imm32) ------------------------------------------- */

#define STATUS_NO_TOKEN_SH4         ((LONG)0xC000007CL)
#define STATUS_BUFFER_TOO_SMALL_SH4 ((LONG)0xC0000023L)

LONG NTAPI RtlAllocateAndInitializeSid(PSID_IDENTIFIER_AUTHORITY, UCHAR, ULONG, ULONG,
    ULONG, ULONG, ULONG, ULONG, ULONG, ULONG, PSID *);
PVOID NTAPI RtlFreeSid(PSID);
BOOLEAN NTAPI RtlEqualSid(PSID, PSID);
ULONG NTAPI RtlNtStatusToDosError(LONG);
LONG NTAPI NtOpenThreadToken(HANDLE, ACCESS_MASK, BOOLEAN, PHANDLE);
LONG NTAPI NtOpenProcessToken(HANDLE, ACCESS_MASK, PHANDLE);
LONG NTAPI NtQueryInformationToken(HANDLE, TOKEN_INFORMATION_CLASS, PVOID, ULONG, PULONG);
LONG NTAPI NtClose(HANDLE);

static BOOL
Sh4SetStatus(LONG Status)
{
    if (Status >= 0)
        return TRUE;
    SetLastError(RtlNtStatusToDosError(Status));
    return FALSE;
}

BOOL
WINAPI
AllocateAndInitializeSid(
    _In_ PSID_IDENTIFIER_AUTHORITY Authority,
    _In_ BYTE SubAuthorityCount,
    _In_ DWORD SubAuthority0, _In_ DWORD SubAuthority1,
    _In_ DWORD SubAuthority2, _In_ DWORD SubAuthority3,
    _In_ DWORD SubAuthority4, _In_ DWORD SubAuthority5,
    _In_ DWORD SubAuthority6, _In_ DWORD SubAuthority7,
    _Outptr_ PSID *Sid)
{
    return Sh4SetStatus(RtlAllocateAndInitializeSid(Authority, SubAuthorityCount,
        SubAuthority0, SubAuthority1, SubAuthority2, SubAuthority3,
        SubAuthority4, SubAuthority5, SubAuthority6, SubAuthority7, Sid));
}

PVOID
WINAPI
FreeSid(_In_ PSID Sid)
{
    return RtlFreeSid(Sid);
}

/*
 * CheckTokenMembership: the user and the enabled groups of the token
 * (token/token.c does an access check against a one-SID DACL instead,
 * which needs the impersonation token routines this DLL leaves out)
 */
BOOL
WINAPI
CheckTokenMembership(
    _In_opt_ HANDLE TokenHandle,
    _In_ PSID SidToCheck,
    _Out_ PBOOL IsMember)
{
    HANDLE Token = TokenHandle;
    UCHAR Buffer[512];
    PTOKEN_GROUPS Groups = (PTOKEN_GROUPS)Buffer;
    PTOKEN_USER User = (PTOKEN_USER)Buffer;
    ULONG Length, i;
    LONG Status;

    *IsMember = FALSE;

    if (!Token)
    {
        Status = NtOpenThreadToken((HANDLE)(LONG_PTR)-2, TOKEN_QUERY, FALSE, &Token);
        if (Status == STATUS_NO_TOKEN_SH4)
            Status = NtOpenProcessToken((HANDLE)(LONG_PTR)-1, TOKEN_QUERY, &Token);
        if (Status < 0)
            return Sh4SetStatus(Status);
    }

    Status = NtQueryInformationToken(Token, TokenUser, Buffer, sizeof(Buffer), &Length);
    if (Status >= 0 && RtlEqualSid(User->User.Sid, SidToCheck))
    {
        *IsMember = TRUE;
    }
    else if (Status >= 0)
    {
        Status = NtQueryInformationToken(Token, TokenGroups, Buffer, sizeof(Buffer), &Length);
        if (Status >= 0)
        {
            for (i = 0; i < Groups->GroupCount; i++)
            {
                if ((Groups->Groups[i].Attributes & SE_GROUP_ENABLED) &&
                    RtlEqualSid(Groups->Groups[i].Sid, SidToCheck))
                {
                    *IsMember = TRUE;
                    break;
                }
            }
        }
    }

    if (!TokenHandle)
        NtClose(Token);
    /* A token with more groups than the buffer holds: not a member */
    if (Status == STATUS_BUFFER_TOO_SMALL_SH4)
        Status = 0;
    return Sh4SetStatus(Status);
}

/* Security descriptors (rpcrt4: the named pipes of its RPC server) ------- */

LONG NTAPI RtlCreateSecurityDescriptor(PSECURITY_DESCRIPTOR, ULONG);
LONG NTAPI RtlCreateAcl(PACL, ULONG, ULONG);
LONG NTAPI RtlAddAccessAllowedAce(PACL, ULONG, ACCESS_MASK, PSID);
LONG NTAPI RtlSetDaclSecurityDescriptor(PSECURITY_DESCRIPTOR, BOOLEAN, PACL, BOOLEAN);
LONG NTAPI RtlSetOwnerSecurityDescriptor(PSECURITY_DESCRIPTOR, PSID, BOOLEAN);
LONG NTAPI RtlSetGroupSecurityDescriptor(PSECURITY_DESCRIPTOR, PSID, BOOLEAN);
LONG NTAPI RtlAbsoluteToSelfRelativeSD(PSECURITY_DESCRIPTOR, PSECURITY_DESCRIPTOR, PULONG);

BOOL
WINAPI
InitializeSecurityDescriptor(
    _Out_ PSECURITY_DESCRIPTOR SecurityDescriptor,
    _In_ DWORD Revision)
{
    return Sh4SetStatus(RtlCreateSecurityDescriptor(SecurityDescriptor, Revision));
}

BOOL
WINAPI
InitializeAcl(
    _Out_writes_bytes_(Length) PACL Acl,
    _In_ DWORD Length,
    _In_ DWORD Revision)
{
    return Sh4SetStatus(RtlCreateAcl(Acl, Length, Revision));
}

BOOL
WINAPI
AddAccessAllowedAce(
    _Inout_ PACL Acl,
    _In_ DWORD Revision,
    _In_ DWORD AccessMask,
    _In_ PSID Sid)
{
    return Sh4SetStatus(RtlAddAccessAllowedAce(Acl, Revision, AccessMask, Sid));
}

BOOL
WINAPI
SetSecurityDescriptorDacl(
    _Inout_ PSECURITY_DESCRIPTOR SecurityDescriptor,
    _In_ BOOL DaclPresent,
    _In_opt_ PACL Dacl,
    _In_ BOOL DaclDefaulted)
{
    return Sh4SetStatus(RtlSetDaclSecurityDescriptor(SecurityDescriptor,
        (BOOLEAN)!!DaclPresent, Dacl, (BOOLEAN)!!DaclDefaulted));
}

BOOL
WINAPI
SetSecurityDescriptorOwner(
    _Inout_ PSECURITY_DESCRIPTOR SecurityDescriptor,
    _In_opt_ PSID Owner,
    _In_ BOOL OwnerDefaulted)
{
    return Sh4SetStatus(RtlSetOwnerSecurityDescriptor(SecurityDescriptor, Owner,
        (BOOLEAN)!!OwnerDefaulted));
}

BOOL
WINAPI
SetSecurityDescriptorGroup(
    _Inout_ PSECURITY_DESCRIPTOR SecurityDescriptor,
    _In_opt_ PSID Group,
    _In_ BOOL GroupDefaulted)
{
    return Sh4SetStatus(RtlSetGroupSecurityDescriptor(SecurityDescriptor, Group,
        (BOOLEAN)!!GroupDefaulted));
}

BOOL
WINAPI
MakeSelfRelativeSD(
    _In_ PSECURITY_DESCRIPTOR AbsoluteSecurityDescriptor,
    _Out_writes_bytes_to_opt_(*BufferLength, *BufferLength) PSECURITY_DESCRIPTOR SelfRelativeSecurityDescriptor,
    _Inout_ LPDWORD BufferLength)
{
    return Sh4SetStatus(RtlAbsoluteToSelfRelativeSD(AbsoluteSecurityDescriptor,
        SelfRelativeSecurityDescriptor, BufferLength));
}

/* Impersonation (rpcrt4) ------------------------------------------------- */

typedef struct _SH4_IO_STATUS_BLOCK
{
    LONG Status;
    ULONG_PTR Information;
} SH4_IO_STATUS_BLOCK;

#define SH4_THREAD_IMPERSONATION_TOKEN 5            /* ThreadImpersonationToken */
#define SH4_FSCTL_PIPE_IMPERSONATE     0x0011001C   /* CTL_CODE(FILE_DEVICE_NAMED_PIPE, 7, ...) */

LONG NTAPI NtSetInformationThread(HANDLE, ULONG, PVOID, ULONG);
LONG NTAPI NtFsControlFile(HANDLE, HANDLE, PVOID, PVOID, SH4_IO_STATUS_BLOCK *, ULONG,
    PVOID, ULONG, PVOID, ULONG);

BOOL
WINAPI
RevertToSelf(VOID)
{
    HANDLE Token = NULL;

    return Sh4SetStatus(NtSetInformationThread((HANDLE)(LONG_PTR)-2,
        SH4_THREAD_IMPERSONATION_TOKEN, &Token, sizeof(Token)));
}

BOOL
WINAPI
ImpersonateNamedPipeClient(_In_ HANDLE NamedPipe)
{
    SH4_IO_STATUS_BLOCK IoStatus;

    return Sh4SetStatus(NtFsControlFile(NamedPipe, NULL, NULL, NULL, &IoStatus,
        SH4_FSCTL_PIPE_IMPERSONATE, NULL, 0, NULL, 0));
}

/*
 * Service control manager (rpcrt4 and combase start the RpcSs service on
 * demand). The port has no services.exe: the manager cannot be reached,
 * as on Windows when its RPC server is down.
 */
#define SH4_RPC_S_SERVER_UNAVAILABLE 1722

typedef PVOID SH4_SC_HANDLE;

SH4_SC_HANDLE
WINAPI
OpenSCManagerW(
    _In_opt_ LPCWSTR MachineName,
    _In_opt_ LPCWSTR DatabaseName,
    _In_ DWORD DesiredAccess)
{
    SetLastError(SH4_RPC_S_SERVER_UNAVAILABLE);
    return NULL;
}

SH4_SC_HANDLE
WINAPI
OpenServiceW(
    _In_ SH4_SC_HANDLE Manager,
    _In_ LPCWSTR ServiceName,
    _In_ DWORD DesiredAccess)
{
    SetLastError(ERROR_INVALID_HANDLE);
    return NULL;
}

BOOL
WINAPI
StartServiceW(
    _In_ SH4_SC_HANDLE Service,
    _In_ DWORD NumServiceArgs,
    _In_reads_opt_(NumServiceArgs) LPCWSTR *ServiceArgVectors)
{
    SetLastError(ERROR_INVALID_HANDLE);
    return FALSE;
}

BOOL
WINAPI
QueryServiceStatusEx(
    _In_ SH4_SC_HANDLE Service,
    _In_ DWORD InfoLevel,
    _Out_writes_bytes_opt_(BufferSize) LPBYTE Buffer,
    _In_ DWORD BufferSize,
    _Out_ LPDWORD BytesNeeded)
{
    SetLastError(ERROR_INVALID_HANDLE);
    return FALSE;
}

BOOL
WINAPI
CloseServiceHandle(_In_ SH4_SC_HANDLE Object)
{
    SetLastError(ERROR_INVALID_HANDLE);
    return FALSE;
}

/* Tokens, SIDs and access control entries (shlwapi) ----------------------- */

ULONG NTAPI RtlLengthSid(PSID);
LONG NTAPI RtlAddAccessAllowedAceEx(PACL, ULONG, ULONG, ACCESS_MASK, PSID);
LONG NTAPI RtlAddAccessDeniedAce(PACL, ULONG, ACCESS_MASK, PSID);
LONG NTAPI RtlAddAccessDeniedAceEx(PACL, ULONG, ULONG, ACCESS_MASK, PSID);

DWORD
WINAPI
GetLengthSid(_In_ PSID Sid)
{
    return RtlLengthSid(Sid);
}

BOOL
WINAPI
OpenProcessToken(
    _In_ HANDLE ProcessHandle,
    _In_ DWORD DesiredAccess,
    _Outptr_ PHANDLE TokenHandle)
{
    return Sh4SetStatus(NtOpenProcessToken(ProcessHandle, DesiredAccess, TokenHandle));
}

/* A buffer too small sets ERROR_INSUFFICIENT_BUFFER, with the length needed */
BOOL
WINAPI
GetTokenInformation(
    _In_ HANDLE TokenHandle,
    _In_ TOKEN_INFORMATION_CLASS TokenInformationClass,
    _Out_writes_bytes_to_opt_(TokenInformationLength, *ReturnLength) LPVOID TokenInformation,
    _In_ DWORD TokenInformationLength,
    _Out_ PDWORD ReturnLength)
{
    return Sh4SetStatus(NtQueryInformationToken(TokenHandle, TokenInformationClass,
        TokenInformation, TokenInformationLength, ReturnLength));
}

BOOL
WINAPI
AddAccessAllowedAceEx(
    _Inout_ PACL Acl,
    _In_ DWORD Revision,
    _In_ DWORD AceFlags,
    _In_ DWORD AccessMask,
    _In_ PSID Sid)
{
    return Sh4SetStatus(RtlAddAccessAllowedAceEx(Acl, Revision, AceFlags, AccessMask, Sid));
}

BOOL
WINAPI
AddAccessDeniedAce(
    _Inout_ PACL Acl,
    _In_ DWORD Revision,
    _In_ DWORD AccessMask,
    _In_ PSID Sid)
{
    return Sh4SetStatus(RtlAddAccessDeniedAce(Acl, Revision, AccessMask, Sid));
}

BOOL
WINAPI
AddAccessDeniedAceEx(
    _Inout_ PACL Acl,
    _In_ DWORD Revision,
    _In_ DWORD AceFlags,
    _In_ DWORD AccessMask,
    _In_ PSID Sid)
{
    return Sh4SetStatus(RtlAddAccessDeniedAceEx(Acl, Revision, AceFlags, AccessMask, Sid));
}

/*
 * GetCurrentHwProfileA (shlwapi): one hardware profile, docked, as the
 * Dreamcast has no other. misc/hwprofiles.c reads it from IDConfigDB,
 * which the port's registry does not set up.
 */
BOOL
WINAPI
GetCurrentHwProfileA(_Out_ LPHW_PROFILE_INFOA HwProfileInfo)
{
    static const CHAR Guid[] = "{00000000-0000-0000-0000-000000000000}";
    static const CHAR Name[] = "Dreamcast";

    if (!HwProfileInfo)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    HwProfileInfo->dwDockInfo = DOCKINFO_DOCKED;
    CopyMemory(HwProfileInfo->szHwProfileGuid, Guid, sizeof(Guid));
    CopyMemory(HwProfileInfo->szHwProfileName, Name, sizeof(Name));
    return TRUE;
}

/* Tokens, privileges and the user name (shell32) ------------------------- */

#define STATUS_NOT_ALL_ASSIGNED_SH4 ((LONG)0x00000106L)

typedef struct _SH4_UNICODE_STRING
{
    USHORT Length;
    USHORT MaximumLength;
    PWSTR Buffer;
} SH4_UNICODE_STRING;

LONG NTAPI NtAdjustPrivilegesToken(HANDLE, BOOLEAN, PTOKEN_PRIVILEGES, ULONG,
    PTOKEN_PRIVILEGES, PULONG);
LONG NTAPI RtlConvertSidToUnicodeString(SH4_UNICODE_STRING *, PSID, BOOLEAN);
VOID NTAPI RtlFreeUnicodeString(SH4_UNICODE_STRING *);

BOOL
WINAPI
OpenThreadToken(
    _In_ HANDLE ThreadHandle,
    _In_ DWORD DesiredAccess,
    _In_ BOOL OpenAsSelf,
    _Outptr_ PHANDLE TokenHandle)
{
    return Sh4SetStatus(NtOpenThreadToken(ThreadHandle, DesiredAccess,
        (BOOLEAN)!!OpenAsSelf, TokenHandle));
}

/* Succeeds with ERROR_NOT_ALL_ASSIGNED when the token lacks a privilege */
BOOL
WINAPI
AdjustTokenPrivileges(
    _In_ HANDLE TokenHandle,
    _In_ BOOL DisableAllPrivileges,
    _In_opt_ PTOKEN_PRIVILEGES NewState,
    _In_ DWORD BufferLength,
    _Out_writes_bytes_to_opt_(BufferLength, *ReturnLength) PTOKEN_PRIVILEGES PreviousState,
    _Out_opt_ PDWORD ReturnLength)
{
    LONG Status;

    Status = NtAdjustPrivilegesToken(TokenHandle, (BOOLEAN)!!DisableAllPrivileges,
        NewState, BufferLength, PreviousState, ReturnLength);
    if (Status < 0)
        return Sh4SetStatus(Status);
    SetLastError(Status == STATUS_NOT_ALL_ASSIGNED_SH4 ? ERROR_NOT_ALL_ASSIGNED : ERROR_SUCCESS);
    return TRUE;
}

/* The privilege names of the local system, at their LUIDs (2 to 30) */
static const PCWSTR Sh4PrivilegeNames[] =
{
    L"SeCreateTokenPrivilege", L"SeAssignPrimaryTokenPrivilege", L"SeLockMemoryPrivilege",
    L"SeIncreaseQuotaPrivilege", L"SeMachineAccountPrivilege", L"SeTcbPrivilege",
    L"SeSecurityPrivilege", L"SeTakeOwnershipPrivilege", L"SeLoadDriverPrivilege",
    L"SeSystemProfilePrivilege", L"SeSystemtimePrivilege", L"SeProfileSingleProcessPrivilege",
    L"SeIncreaseBasePriorityPrivilege", L"SeCreatePagefilePrivilege",
    L"SeCreatePermanentPrivilege", L"SeBackupPrivilege", L"SeRestorePrivilege",
    L"SeShutdownPrivilege", L"SeDebugPrivilege", L"SeAuditPrivilege",
    L"SeSystemEnvironmentPrivilege", L"SeChangeNotifyPrivilege",
    L"SeRemoteShutdownPrivilege", L"SeUndockPrivilege", L"SeSyncAgentPrivilege",
    L"SeEnableDelegationPrivilege", L"SeManageVolumePrivilege",
    L"SeImpersonatePrivilege", L"SeCreateGlobalPrivilege",
};

/* Local names only: no LSA to ask for another system's */
BOOL
WINAPI
LookupPrivilegeValueW(
    _In_opt_ LPCWSTR SystemName,
    _In_ LPCWSTR Name,
    _Out_ PLUID Luid)
{
    ULONG i;

    if (SystemName && SystemName[0])
    {
        SetLastError(SH4_RPC_S_SERVER_UNAVAILABLE);
        return FALSE;
    }
    for (i = 0; i < RTL_NUMBER_OF(Sh4PrivilegeNames); i++)
    {
        if (!lstrcmpiW(Name, Sh4PrivilegeNames[i]))
        {
            Luid->LowPart = i + 2;
            Luid->HighPart = 0;
            return TRUE;
        }
    }
    SetLastError(ERROR_NO_SUCH_PRIVILEGE);
    return FALSE;
}

/*
 * GetUserNameW: the account of the thread's (or process') token. Every
 * process of the port runs as the local system (smss starts them all, and
 * there is no logon): that one is named; any other SID has no name here,
 * as LsaLookupSids is not available.
 */
BOOL
WINAPI
GetUserNameW(
    _Out_writes_to_opt_(*Size, *Size) LPWSTR Buffer,
    _Inout_ LPDWORD Size)
{
    static const WCHAR System[] = L"SYSTEM";
    static SID_IDENTIFIER_AUTHORITY NtAuthority = { SECURITY_NT_AUTHORITY };
    UCHAR TokenBuffer[128];
    PTOKEN_USER User = (PTOKEN_USER)TokenBuffer;
    HANDLE Token;
    PSID LocalSystem;
    ULONG Length;
    LONG Status;
    BOOL IsSystem;

    Status = NtOpenThreadToken((HANDLE)(LONG_PTR)-2, TOKEN_QUERY, TRUE, &Token);
    if (Status == STATUS_NO_TOKEN_SH4)
        Status = NtOpenProcessToken((HANDLE)(LONG_PTR)-1, TOKEN_QUERY, &Token);
    if (Status < 0)
        return Sh4SetStatus(Status);
    Status = NtQueryInformationToken(Token, TokenUser, TokenBuffer, sizeof(TokenBuffer), &Length);
    NtClose(Token);
    if (Status < 0)
        return Sh4SetStatus(Status);

    if (!AllocateAndInitializeSid(&NtAuthority, 1, SECURITY_LOCAL_SYSTEM_RID,
                                  0, 0, 0, 0, 0, 0, 0, &LocalSystem))
        return FALSE;
    IsSystem = RtlEqualSid(User->User.Sid, LocalSystem);
    FreeSid(LocalSystem);
    if (!IsSystem)
    {
        SetLastError(ERROR_NONE_MAPPED);
        return FALSE;
    }

    if (!Buffer || *Size < RTL_NUMBER_OF(System))
    {
        *Size = RTL_NUMBER_OF(System);
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    CopyMemory(Buffer, System, sizeof(System));
    *Size = RTL_NUMBER_OF(System);
    return TRUE;
}

/* "S-1-5-..." in a LocalAlloc buffer */
BOOL
WINAPI
ConvertSidToStringSidW(
    _In_ PSID Sid,
    _Outptr_ LPWSTR *StringSid)
{
    SH4_UNICODE_STRING Text;
    LONG Status;

    Status = RtlConvertSidToUnicodeString(&Text, Sid, TRUE);
    if (Status < 0)
        return Sh4SetStatus(Status);
    *StringSid = LocalAlloc(LMEM_FIXED, Text.Length + sizeof(WCHAR));
    if (*StringSid)
    {
        CopyMemory(*StringSid, Text.Buffer, Text.Length);
        (*StringSid)[Text.Length / sizeof(WCHAR)] = UNICODE_NULL;
    }
    RtlFreeUnicodeString(&Text);
    if (!*StringSid)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    return TRUE;
}

/* Services (no manager, see OpenSCManagerW), other logons, MSI ----------- */

BOOL
WINAPI
ChangeServiceConfigW(
    _In_ SH4_SC_HANDLE Service, _In_ DWORD ServiceType, _In_ DWORD StartType,
    _In_ DWORD ErrorControl, _In_opt_ LPCWSTR BinaryPathName,
    _In_opt_ LPCWSTR LoadOrderGroup, _Out_opt_ LPDWORD TagId,
    _In_opt_ LPCWSTR Dependencies, _In_opt_ LPCWSTR ServiceStartName,
    _In_opt_ LPCWSTR Password, _In_opt_ LPCWSTR DisplayName)
{
    SetLastError(ERROR_INVALID_HANDLE);
    return FALSE;
}

BOOL
WINAPI
ControlService(
    _In_ SH4_SC_HANDLE Service,
    _In_ DWORD Control,
    _Out_ PVOID ServiceStatus)
{
    SetLastError(ERROR_INVALID_HANDLE);
    return FALSE;
}

BOOL
WINAPI
CreateProcessWithLogonW(
    _In_ LPCWSTR Username, _In_opt_ LPCWSTR Domain, _In_ LPCWSTR Password,
    _In_ DWORD LogonFlags, _In_opt_ LPCWSTR ApplicationName,
    _Inout_opt_ LPWSTR CommandLine, _In_ DWORD CreationFlags,
    _In_opt_ LPVOID Environment, _In_opt_ LPCWSTR CurrentDirectory,
    _In_ LPSTARTUPINFOW StartupInfo, _Out_ LPPROCESS_INFORMATION ProcessInformation)
{
    SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
    return FALSE;
}

/* Windows Installer shortcuts (no msi.dll) */
UINT
WINAPI
CommandLineFromMsiDescriptor(
    _In_ LPWSTR Descriptor,
    _Out_writes_opt_(*Length) LPWSTR CommandLine,
    _Inout_ LPDWORD Length)
{
    return ERROR_CALL_NOT_IMPLEMENTED;
}

/* Text file detection (the Find dialog of browseui) */
BOOLEAN NTAPI RtlIsTextUnicode(_In_ CONST VOID *Buffer, _In_ INT Length, _Inout_opt_ INT *Flags);

BOOL
WINAPI
IsTextUnicode(
    _In_ LPCVOID Buffer,
    _In_ INT Length,
    _Inout_opt_ LPINT Flags)
{
    return RtlIsTextUnicode(Buffer, Length, Flags);
}
