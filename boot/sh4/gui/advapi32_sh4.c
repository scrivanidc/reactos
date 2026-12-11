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
 * the SID routines imm32 uses (boot/sh4/gui).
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
