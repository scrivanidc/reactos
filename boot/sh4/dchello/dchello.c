/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Native test program, started by smss as the initial command
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Until the Windows subsystem (csrss, win32k) is ported, smss starts this
 * program instead of winlogon (boot/sh4/dreamcast.inf). It shows that a
 * second user-mode process loads from the SD card, then reports the system
 * state on the screen and on the serial port every 10 seconds. It never
 * exits: smss treats the end of the initial command as fatal.
 */

#include <stdarg.h>

#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>

#define NTOS_MODE_USER
#include <ndk/exfuncs.h>
#include <ndk/kefuncs.h>
#include <ndk/psfuncs.h>
#include <ndk/rtlfuncs.h>

/* From ntdll.dll */
int __cdecl _vsnwprintf(wchar_t *Buffer, size_t Count, const wchar_t *Format, va_list Arguments);

static
VOID
DcPrint(
    _In_ PCWSTR Format,
    ...)
{
    WCHAR Buffer[256];
    UNICODE_STRING Text;
    va_list Arguments;
    int Length;

    va_start(Arguments, Format);
    Length = _vsnwprintf(Buffer, RTL_NUMBER_OF(Buffer) - 1, Format, Arguments);
    va_end(Arguments);
    if (Length < 0)
        Length = RTL_NUMBER_OF(Buffer) - 1;
    Buffer[Length] = UNICODE_NULL;

    /* On the boot screen (smss gave us SeTcbPrivilege) and on the serial port */
    RtlInitUnicodeString(&Text, Buffer);
    NtDisplayString(&Text);
    DbgPrint("%ws", Buffer);
}

VOID
NTAPI
NtProcessStartup(
    _In_ PPEB Peb)
{
    SYSTEM_BASIC_INFORMATION BasicInfo;
    SYSTEM_PERFORMANCE_INFORMATION PerfInfo;
    SYSTEM_TIMEOFDAY_INFORMATION TimeInfo;
    LARGE_INTEGER Interval;
    ULONG Tick;
    NTSTATUS Status;

    DcPrint(L"\r\n"
            L"dchello: native user mode on the Dreamcast (SH-4)\r\n"
            L"dchello: process %lu, image base %p, started by smss\r\n",
            HandleToUlong(NtCurrentTeb()->ClientId.UniqueProcess),
            Peb->ImageBaseAddress);

    Status = NtQuerySystemInformation(SystemBasicInformation,
                                      &BasicInfo,
                                      sizeof(BasicInfo),
                                      NULL);
    if (NT_SUCCESS(Status))
    {
        DcPrint(L"dchello: %u processor(s), %lu KB of physical memory, page size %lu\r\n",
                BasicInfo.NumberOfProcessors,
                BasicInfo.NumberOfPhysicalPages * (BasicInfo.PageSize / 1024),
                BasicInfo.PageSize);
    }

    /* Report every 10 seconds, forever */
    Interval.QuadPart = -10LL * 1000 * 1000 * 10;
    for (Tick = 0; ; Tick++)
    {
        Status = NtQuerySystemInformation(SystemTimeOfDayInformation,
                                          &TimeInfo,
                                          sizeof(TimeInfo),
                                          NULL);
        if (NT_SUCCESS(Status))
            Status = NtQuerySystemInformation(SystemPerformanceInformation,
                                              &PerfInfo,
                                              sizeof(PerfInfo),
                                              NULL);
        if (NT_SUCCESS(Status))
        {
            DcPrint(L"dchello: up %lu s, %lu KB free\r\n",
                    (ULONG)((TimeInfo.CurrentTime.QuadPart - TimeInfo.BootTime.QuadPart) / 10000000),
                    PerfInfo.AvailablePages * (PAGE_SIZE / 1024));
        }
        else
        {
            DcPrint(L"dchello: tick %lu (query failed: 0x%lx)\r\n", Tick, Status);
        }

        NtDelayExecution(FALSE, &Interval);
    }
}

/* EOF */
