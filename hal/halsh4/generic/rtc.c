/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Real time clock (AICA RTC)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The AICA sound chip keeps a battery-backed counter of seconds since
 * 1950-01-01 00:00 in two 16-bit registers on the G2 bus. Writing needs the
 * write enable register set first. The clock keeps local time, like the
 * PC CMOS clock.
 */

#include <hal.h>

#define AICA_RTC_HIGH           0xA0710000UL    /* Seconds, bits 31:16 */
#define AICA_RTC_LOW            0xA0710004UL    /* Seconds, bits 15:0 */
#define AICA_RTC_WRITE_ENABLE   0xA0710008UL

/* 100 ns units per second */
#define HALP_TICKS_PER_SECOND   10000000ULL

/* System time of the RTC epoch, 1950-01-01 00:00 */
static
LARGE_INTEGER
HalpRtcEpoch(VOID)
{
    TIME_FIELDS Epoch = { 1950, 1, 1, 0, 0, 0, 0, 0 };
    LARGE_INTEGER Time;

    RtlTimeFieldsToTime(&Epoch, &Time);
    return Time;
}

static
ULONG
HalpReadRtcSeconds(VOID)
{
    ULONG High, Low, Check;

    /* The two halves are not latched: read until the high half is stable */
    do
    {
        High = READ_REGISTER_ULONG((PULONG)AICA_RTC_HIGH) & 0xFFFF;
        Low = READ_REGISTER_ULONG((PULONG)AICA_RTC_LOW) & 0xFFFF;
        Check = READ_REGISTER_ULONG((PULONG)AICA_RTC_HIGH) & 0xFFFF;
    } while (High != Check);

    return (High << 16) | Low;
}

BOOLEAN
NTAPI
HalQueryRealTimeClock(
    _Out_ PTIME_FIELDS RtcTime)
{
    LARGE_INTEGER Time = HalpRtcEpoch();

    Time.QuadPart += HalpReadRtcSeconds() * HALP_TICKS_PER_SECOND;
    RtlTimeToTimeFields(&Time, RtcTime);
    return TRUE;
}

BOOLEAN
NTAPI
HalSetRealTimeClock(
    _In_ PTIME_FIELDS RtcTime)
{
    LARGE_INTEGER Time, Epoch = HalpRtcEpoch();
    ULONG Seconds;

    if (!RtlTimeFieldsToTime(RtcTime, &Time) || (Time.QuadPart < Epoch.QuadPart))
        return FALSE;

    Seconds = (ULONG)((Time.QuadPart - Epoch.QuadPart) / HALP_TICKS_PER_SECOND);

    WRITE_REGISTER_ULONG((PULONG)AICA_RTC_WRITE_ENABLE, 1);
    WRITE_REGISTER_ULONG((PULONG)AICA_RTC_LOW, Seconds & 0xFFFF);
    WRITE_REGISTER_ULONG((PULONG)AICA_RTC_HIGH, Seconds >> 16);
    WRITE_REGISTER_ULONG((PULONG)AICA_RTC_WRITE_ENABLE, 0);
    return TRUE;
}

/* EOF */
