/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Entry point of the reduced advapi32.dll of the SH-4 port
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The SH-4 port's advapi32.dll holds only the registry API (reg/reg.c,
 * reg/hkcr.c), what user32 and gdi32 need: the full DLL brings RPC, the
 * service control manager and cryptography, too large for 16 MB for now.
 * Its exports are the Reg* entries of advapi32.spec and SystemFunction036
 * (boot/sh4/gui).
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
