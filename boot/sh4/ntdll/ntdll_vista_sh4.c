/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     SH-4 parts of ntdll_vista.dll
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * - NtGetCurrentProcessorNumberEx: an NT 6 system call (ntdllsys_nt6 in
 *   the normal build), which the SH-4 kernel does not have; the Dreamcast
 *   has one processor.
 * - NtDllUserStubs: the NtUser PFN thunks of sdk/lib/rtl/ntuserdisp.s
 *   exist for x86 and x64 only. Nothing registers NtUser PFNs on SH-4
 *   (the NT 5 user32), so RtlRetrieveNtUserPfn returns empty tables.
 */

#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>
#define NTOS_MODE_USER
#include <ndk/rtlfuncs.h>

NTSTATUS
NTAPI
NtGetCurrentProcessorNumberEx(
    _Out_ PPROCESSOR_NUMBER ProcessorNumber)
{
    ProcessorNumber->Group = 0;
    ProcessorNumber->Number = 0;
    ProcessorNumber->Reserved = 0;
    return STATUS_SUCCESS;
}

typedef struct _NTUSER_PFN
{
    PVOID WndProcsA[RTLP_NUMBER_OF_NTUSER_WNDPROCS];
    PVOID WndProcsW[RTLP_NUMBER_OF_NTUSER_WNDPROCS];
    PVOID WorkerProcs[RTLP_NUMBER_OF_NTUSER_WORKERPROCS];
} NTUSER_PFN;

const NTUSER_PFN NtDllUserStubs = { { 0 } };
