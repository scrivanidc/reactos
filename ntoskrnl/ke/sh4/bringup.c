/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Bring-up services for the partial kernel image
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The boot image links the kernel entry, traps, the HAL and the boot video
 * driver without the rest of ntoskrnl. This file provides the kernel
 * services they need, with complete but deliberately reduced
 * implementations, until the generic kernel code is linked in:
 *
 *  - DbgPrint and RtlAssert, writing to the SCIF serial port (115200 8N1).
 *    Flycast shows it in its serial console window.
 *  - KeBugCheckEx and the stop screen for fatal traps.
 *  - KeSetTimeIncrement/KeUpdateSystemTime: time keeping only (interrupt
 *    time, system time, tick count); no timer table or scheduler yet.
 *  - KiDispatchInterrupt/KiDeliverApc: no DPC or APC can be queued yet.
 *  - MmMapIoSpace/MmUnmapIoSpace through the fixed P1/P2 windows, valid
 *    for any physical address because the MMU is not enabled yet, and early
 *    contiguous allocations from the loader memory map.
 *  - KeLoaderBlock and the HAL private dispatch table.
 *  - The report shown at the end of the current bring-up stage.
 */

#include <ntoskrnl.h>
#include <drivers/bootvid/bootvid.h>
#include <drivers/bootvid/display.h>
#include "ki_sh4.h"

PLOADER_PARAMETER_BLOCK KeLoaderBlock;

/* hal/halsh4/generic/bus.c */
BOOLEAN
NTAPI
HalpFindBusAddressTranslation(
    _In_ PHYSICAL_ADDRESS BusAddress,
    _Inout_ PULONG AddressSpace,
    _Out_ PPHYSICAL_ADDRESS TranslatedAddress,
    _Inout_ PULONG_PTR Context,
    _In_ BOOLEAN NextBus);

/* halfuncs.h maps HalFindBusAddressTranslation to this table's member */
#pragma push_macro("HalFindBusAddressTranslation")
#undef HalFindBusAddressTranslation
HAL_PRIVATE_DISPATCH HalPrivateDispatchTable =
{
    .Version = HAL_PRIVATE_DISPATCH_VERSION,
    .HalFindBusAddressTranslation = HalpFindBusAddressTranslation,
};
#pragma pop_macro("HalFindBusAddressTranslation")

/* Serial port ***************************************************************/

#define KI_SH4_SERIAL_BAUD 115200

static BOOLEAN KiSh4SerialReady;

static
VOID
KiSh4SerialDelay(VOID)
{
    volatile ULONG i;

    for (i = 0; i < 800000; i++)
        ;
}

VOID
NTAPI
KiSh4SerialInitialize(VOID)
{
    /* Same sequence as KallistiOS scif_init(): 8N1, no flow control */
    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCSCR2, 0);
    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCFCR2, 0x06);
    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCSMR2, 0);
    WRITE_REGISTER_UCHAR((PUCHAR)SH4_REG_SCIF_SCBRR2,
                         (UCHAR)((SH4_PERIPHERAL_CLOCK / (32 * KI_SH4_SERIAL_BAUD)) - 1));
    KiSh4SerialDelay();

    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCFCR2, 0x40);
    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCSPTR2, 0);
    (VOID)READ_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCFSR2);
    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCFSR2, 0x60);
    (VOID)READ_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCLSR2);
    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCLSR2, 0);
    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCSCR2,
                          SH4_SCIF_SCSCR2_TE | SH4_SCIF_SCSCR2_RE);
    KiSh4SerialDelay();

    KiSh4SerialReady = TRUE;
}

static
VOID
KiSh4SerialPutChar(
    _In_ CHAR Character)
{
    ULONG Timeout = 800000;

    if (!KiSh4SerialReady)
        return;

    /* Wait for room in the transmit FIFO; give up without a cable */
    while (!(READ_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCFSR2) & SH4_SCIF_SCFSR2_TDFE))
    {
        if (--Timeout == 0)
        {
            KiSh4SerialReady = FALSE;
            return;
        }
    }

    WRITE_REGISTER_UCHAR((PUCHAR)SH4_REG_SCIF_SCFTDR2, (UCHAR)Character);
    WRITE_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCFSR2,
                          READ_REGISTER_USHORT((PUSHORT)SH4_REG_SCIF_SCFSR2) & 0xFF9F);
}

VOID
NTAPI
KiSh4SerialPutString(
    _In_z_ PCSTR String)
{
    while (*String)
        KiSh4SerialPutChar(*String++);
}

/* Formatted output **********************************************************/

typedef struct _KI_SH4_OUTPUT
{
    PCHAR Buffer;
    SIZE_T Size;
    SIZE_T Length;
} KI_SH4_OUTPUT, *PKI_SH4_OUTPUT;

static
VOID
KiSh4OutputChar(
    _Inout_ PKI_SH4_OUTPUT Output,
    _In_ CHAR Character)
{
    if (Output->Length + 1 < Output->Size)
        Output->Buffer[Output->Length] = Character;
    Output->Length++;
}

static
VOID
KiSh4OutputNumber(
    _Inout_ PKI_SH4_OUTPUT Output,
    _In_ ULONGLONG Value,
    _In_ ULONG Base,
    _In_ BOOLEAN Negative,
    _In_ ULONG Width,
    _In_ BOOLEAN ZeroPad,
    _In_ BOOLEAN LeftAlign,
    _In_ BOOLEAN Upper)
{
    PCSTR Digits = Upper ? "0123456789ABCDEF" : "0123456789abcdef";
    CHAR Text[24];
    ULONG Length = 0, Total;

    do
    {
        Text[Length++] = Digits[Value % Base];
        Value /= Base;
    } while (Value);

    Total = Length + (Negative ? 1 : 0);

    if (!LeftAlign && !ZeroPad)
        for (; Total < Width; Width--)
            KiSh4OutputChar(Output, ' ');

    if (Negative)
        KiSh4OutputChar(Output, '-');

    if (!LeftAlign && ZeroPad)
        for (; Total < Width; Width--)
            KiSh4OutputChar(Output, '0');

    while (Length)
        KiSh4OutputChar(Output, Text[--Length]);

    if (LeftAlign)
        for (; Total < Width; Width--)
            KiSh4OutputChar(Output, ' ');
}

/*
 * printf subset: flags '-' and '0', width (number or '*'), length
 * modifiers h, l, ll, I64, I32; conversions d i u x X p s c %
 */
static
SIZE_T
KiSh4FormatV(
    _Out_writes_(Size) PCHAR Buffer,
    _In_ SIZE_T Size,
    _In_z_ PCSTR Format,
    _In_ va_list Args)
{
    KI_SH4_OUTPUT Output = { Buffer, Size, 0 };

    while (*Format)
    {
        BOOLEAN LeftAlign = FALSE, ZeroPad = FALSE, Long64 = FALSE;
        ULONG Width = 0;
        ULONG Precision = MAXULONG;
        CHAR Character = *Format++;

        if (Character != '%')
        {
            KiSh4OutputChar(&Output, Character);
            continue;
        }

        for (;; Format++)
        {
            if (*Format == '-')
                LeftAlign = TRUE;
            else if (*Format == '0')
                ZeroPad = TRUE;
            else
                break;
        }

        if (*Format == '*')
        {
            Width = va_arg(Args, ULONG);
            Format++;
        }
        else
        {
            while (*Format >= '0' && *Format <= '9')
                Width = (Width * 10) + (ULONG)(*Format++ - '0');
        }

        if (*Format == '.')
        {
            Format++;
            Precision = 0;
            if (*Format == '*')
            {
                Precision = va_arg(Args, ULONG);
                Format++;
            }
            else
            {
                while (*Format >= '0' && *Format <= '9')
                    Precision = (Precision * 10) + (ULONG)(*Format++ - '0');
            }
        }

        if (Format[0] == 'I' && Format[1] == '6' && Format[2] == '4')
        {
            Long64 = TRUE;
            Format += 3;
        }
        else if (Format[0] == 'I' && Format[1] == '3' && Format[2] == '2')
        {
            Format += 3;
        }
        else if (Format[0] == 'l' && Format[1] == 'l')
        {
            Long64 = TRUE;
            Format += 2;
        }
        else if (Format[0] == 'l' || Format[0] == 'h')
        {
            Format++;
        }

        Character = *Format++;
        switch (Character)
        {
            case 'd':
            case 'i':
            {
                LONGLONG Value = Long64 ? va_arg(Args, LONGLONG) : (LONGLONG)va_arg(Args, LONG);
                KiSh4OutputNumber(&Output,
                                  (Value < 0) ? (ULONGLONG)0 - (ULONGLONG)Value : (ULONGLONG)Value,
                                  10, Value < 0, Width, ZeroPad, LeftAlign, FALSE);
                break;
            }

            case 'u':
            case 'x':
            case 'X':
            {
                ULONGLONG Value = Long64 ? va_arg(Args, ULONGLONG) : (ULONGLONG)va_arg(Args, ULONG);
                KiSh4OutputNumber(&Output, Value, (Character == 'u') ? 10 : 16,
                                  FALSE, Width, ZeroPad, LeftAlign, Character == 'X');
                break;
            }

            case 'p':
                KiSh4OutputNumber(&Output, (ULONG_PTR)va_arg(Args, PVOID), 16,
                                  FALSE, 8, TRUE, FALSE, TRUE);
                break;

            case 's':
            {
                PCSTR String = va_arg(Args, PCSTR);
                SIZE_T Length = 0;

                if (!String)
                    String = "(null)";
                while ((Length < Precision) && String[Length])
                    Length++;
                if (!LeftAlign)
                    for (; Length < Width; Width--)
                        KiSh4OutputChar(&Output, ' ');
                for (ULONG i = 0; i < Length; i++)
                    KiSh4OutputChar(&Output, String[i]);
                if (LeftAlign)
                    for (; Length < Width; Width--)
                        KiSh4OutputChar(&Output, ' ');
                break;
            }

            case 'c':
                KiSh4OutputChar(&Output, (CHAR)va_arg(Args, int));
                break;

            case '%':
                KiSh4OutputChar(&Output, '%');
                break;

            case '\0':
                Format--;
                break;

            default:
                KiSh4OutputChar(&Output, '%');
                KiSh4OutputChar(&Output, Character);
                break;
        }
    }

    if (Size)
        Buffer[(Output.Length < Size) ? Output.Length : Size - 1] = '\0';

    return Output.Length;
}

static
SIZE_T
KiSh4FormatPrint(
    _Out_writes_(Size) PCHAR Buffer,
    _In_ SIZE_T Size,
    _In_z_ PCSTR Format,
    ...)
{
    va_list Args;
    SIZE_T Length;

    va_start(Args, Format);
    Length = KiSh4FormatV(Buffer, Size, Format, Args);
    va_end(Args);
    return Length;
}

/* TRUE once the boot video driver owns the display */
BOOLEAN KiSh4VideoReady;

VOID
KiSh4Print(
    _In_ BOOLEAN ToScreen,
    _In_z_ PCSTR Format,
    ...)
{
    CHAR Buffer[256];
    va_list Args;

    va_start(Args, Format);
    KiSh4FormatV(Buffer, sizeof(Buffer), Format, Args);
    va_end(Args);

    KiSh4SerialPutString(Buffer);
    if (ToScreen && KiSh4VideoReady)
        VidDisplayString(Buffer);
}

ULONG
__cdecl
DbgPrint(
    _In_z_ _Printf_format_string_ PCSTR Format,
    ...)
{
    CHAR Buffer[512];
    va_list Args;

    va_start(Args, Format);
    KiSh4FormatV(Buffer, sizeof(Buffer), Format, Args);
    va_end(Args);

    KiSh4SerialPutString(Buffer);
    return STATUS_SUCCESS;
}

/* Halting *******************************************************************/

DECLSPEC_NORETURN
VOID
NTAPI
KiSh4Halt(VOID)
{
    /* Mask everything and sleep forever */
    _disable();
    for (;;)
        __halt();
}

VOID
NTAPI
RtlAssert(
    _In_ PVOID FailedAssertion,
    _In_ PVOID FileName,
    _In_ ULONG LineNumber,
    _In_opt_ PCHAR Message)
{
    DbgPrint("\r\n*** Assertion failed: %s%s%s\r\n***   Source: %s:%lu\r\n",
             (PCSTR)FailedAssertion,
             Message ? " - " : "",
             Message ? Message : "",
             (PCSTR)FileName,
             LineNumber);
    KiSh4Halt();
}

/* Clear the screen to the stop screen colors (serial output always works) */
VOID
NTAPI
KiSh4StopScreen(VOID)
{
    KiSh4SerialPutString("\r\n");
    if (!KiSh4VideoReady)
        return;

    VidSolidColorFill(0, 0, 639, 479, BV_COLOR_BLUE);
    VidSetScrollRegion(0, 0, 639, 479);
    VidResetDisplay(FALSE);
    VidSolidColorFill(0, 0, 639, 479, BV_COLOR_BLUE);
    VidSetTextColor(BV_COLOR_WHITE);
}

DECLSPEC_NORETURN
VOID
NTAPI
KeBugCheckEx(
    _In_ ULONG BugCheckCode,
    _In_ ULONG_PTR BugCheckParameter1,
    _In_ ULONG_PTR BugCheckParameter2,
    _In_ ULONG_PTR BugCheckParameter3,
    _In_ ULONG_PTR BugCheckParameter4)
{
    _disable();
    KiSh4StopScreen();
    KiSh4Print(TRUE, "*** STOP: 0x%08lX (0x%08lX, 0x%08lX, 0x%08lX, 0x%08lX)\r\n\r\n",
               BugCheckCode, BugCheckParameter1, BugCheckParameter2,
               BugCheckParameter3, BugCheckParameter4);
    KiSh4Print(TRUE, "Called from %p\r\n\r\nSystem halted.", _ReturnAddress());
    KiSh4Halt();
}

/* Time keeping **************************************************************/

volatile KSYSTEM_TIME KeTickCount;
ULONG KeMaximumIncrement;
ULONG KeMinimumIncrement;
ULONG KeTimeAdjustment;
ULONG KeTimeIncrement;
LONG KiTickOffset;
ULONG KiSh4BreakpointCount;

static
VOID
KiSh4WriteSystemTime(
    _Out_ volatile KSYSTEM_TIME *SystemTime,
    _In_ ULONGLONG Time)
{
    /* Readers take High1Time, LowPart, then High2Time and retry on a
       mismatch: write in the opposite order */
    SystemTime->High2Time = (LONG)(Time >> 32);
    SystemTime->LowPart = (ULONG)Time;
    SystemTime->High1Time = (LONG)(Time >> 32);
}

static
ULONGLONG
KiSh4ReadSystemTime(
    _In_ volatile KSYSTEM_TIME *SystemTime)
{
    ULONG High, Low;

    do
    {
        High = SystemTime->High1Time;
        Low = SystemTime->LowPart;
    } while (High != (ULONG)SystemTime->High2Time);

    return ((ULONGLONG)High << 32) | Low;
}

VOID
NTAPI
KeSetTimeIncrement(
    _In_ ULONG MaxIncrement,
    _In_ ULONG MinIncrement)
{
    KeMaximumIncrement = MaxIncrement;
    KeMinimumIncrement = max(MinIncrement, 10000);
    KeTimeAdjustment = MaxIncrement;
    KeTimeIncrement = MaxIncrement;
    KiTickOffset = MaxIncrement;
}

VOID
FASTCALL
KeUpdateSystemTime(
    _In_ PKTRAP_FRAME TrapFrame,
    _In_ ULONG Increment,
    _In_ KIRQL Irql)
{
    PKPRCB Prcb = KeGetCurrentPrcb();

    UNREFERENCED_PARAMETER(TrapFrame);
    UNREFERENCED_PARAMETER(Irql);

    Prcb->InterruptCount++;

    KiSh4WriteSystemTime(&SharedUserData->InterruptTime,
                         KiSh4ReadSystemTime(&SharedUserData->InterruptTime) + Increment);

    KiTickOffset -= (LONG)Increment;
    if (KiTickOffset <= 0)
    {
        ULONGLONG Ticks = KiSh4ReadSystemTime(&KeTickCount) + 1;

        KiSh4WriteSystemTime(&SharedUserData->SystemTime,
                             KiSh4ReadSystemTime(&SharedUserData->SystemTime) + KeTimeAdjustment);
        KiSh4WriteSystemTime(&KeTickCount, Ticks);
        KiSh4WriteSystemTime(&SharedUserData->TickCount, Ticks);
        KiTickOffset += KeMaximumIncrement;
    }
}

/* Software interrupts *******************************************************/

/* DISPATCH_LEVEL software interrupt: no DPC queue or scheduler yet */
VOID
NTAPI
KiDispatchInterrupt(VOID)
{
    KeGetCurrentPrcb()->DpcRoutineActive = FALSE;
}

/* APC_LEVEL software interrupt: no APC can be queued yet */
VOID
NTAPI
KiDeliverApc(
    _In_ KPROCESSOR_MODE DeliveryMode,
    _Reserved_ PKEXCEPTION_FRAME ExceptionFrame,
    _In_ PKTRAP_FRAME TrapFrame)
{
    UNREFERENCED_PARAMETER(DeliveryMode);
    UNREFERENCED_PARAMETER(ExceptionFrame);
    UNREFERENCED_PARAMETER(TrapFrame);

    KeGetCurrentThread()->ApcState.KernelApcPending = FALSE;
}

/* Memory manager services ***************************************************/

PVOID
NTAPI
MmMapIoSpace(
    _In_ PHYSICAL_ADDRESS PhysicalAddress,
    _In_ SIZE_T NumberOfBytes,
    _In_ MEMORY_CACHING_TYPE CacheType)
{
    ULONG_PTR Physical = (ULONG_PTR)PhysicalAddress.QuadPart;

    /* Only the 29-bit physical address space is reachable via P1/P2 */
    if ((PhysicalAddress.QuadPart > SH4_PHYS_MASK) ||
        (NumberOfBytes > (SH4_PHYS_MASK + 1) - Physical))
    {
        return NULL;
    }

    /* Cached mappings go through P1; everything else (device memory,
       framebuffers, write combining) through uncached P2 */
    if (CacheType == MmCached)
        return (PVOID)SH4_P1(Physical);

    return (PVOID)SH4_P2(Physical);
}

/*
 * Early contiguous allocation: carve whole pages from the end of a free
 * descriptor of the loader memory map, which shrinks accordingly so the
 * memory manager will not hand them out again.
 */
PVOID
NTAPI
MmAllocateContiguousMemorySpecifyCache(
    _In_ SIZE_T NumberOfBytes,
    _In_ PHYSICAL_ADDRESS LowestAcceptableAddress,
    _In_ PHYSICAL_ADDRESS HighestAcceptableAddress,
    _In_opt_ PHYSICAL_ADDRESS BoundaryAddressMultiple,
    _In_ MEMORY_CACHING_TYPE CacheType)
{
    ULONG PageCount = (ULONG)((NumberOfBytes + PAGE_SIZE - 1) >> PAGE_SHIFT);
    PLIST_ENTRY Entry;

    UNREFERENCED_PARAMETER(BoundaryAddressMultiple);

    if (!KeLoaderBlock || !PageCount)
        return NULL;

    for (Entry = KeLoaderBlock->MemoryDescriptorListHead.Flink;
         Entry != &KeLoaderBlock->MemoryDescriptorListHead;
         Entry = Entry->Flink)
    {
        PMEMORY_ALLOCATION_DESCRIPTOR Descriptor =
            CONTAINING_RECORD(Entry, MEMORY_ALLOCATION_DESCRIPTOR, ListEntry);
        ULONGLONG Base, End;

        if ((Descriptor->MemoryType != LoaderFree) || (Descriptor->PageCount < PageCount))
            continue;

        Base = (ULONGLONG)(Descriptor->BasePage + Descriptor->PageCount - PageCount) << PAGE_SHIFT;
        End = Base + ((ULONGLONG)PageCount << PAGE_SHIFT) - 1;
        if ((Base < (ULONGLONG)LowestAcceptableAddress.QuadPart) ||
            (End > (ULONGLONG)HighestAcceptableAddress.QuadPart))
        {
            continue;
        }

        Descriptor->PageCount -= PageCount;

        if (CacheType == MmCached)
            return (PVOID)SH4_P1((ULONG_PTR)Base);
        return (PVOID)SH4_P2((ULONG_PTR)Base);
    }

    return NULL;
}

VOID
NTAPI
MmUnmapIoSpace(
    _In_ PVOID BaseAddress,
    _In_ SIZE_T NumberOfBytes)
{
    /* P1 and P2 are fixed windows: nothing to release */
    UNREFERENCED_PARAMETER(BaseAddress);
    UNREFERENCED_PARAMETER(NumberOfBytes);
}

/* Hand-off report ***********************************************************/

static
PCSTR
KiSh4MemoryTypeName(
    _In_ TYPE_OF_MEMORY Type)
{
    switch (Type)
    {
        case LoaderFree:                return "free";
        case LoaderFirmwarePermanent:   return "firmware";
        case LoaderStartupPcrPage:      return "PCR/shared";
        case LoaderSystemCode:          return "kernel image";
        case LoaderStartupKernelStack:  return "kernel stack";
        case LoaderStartupDpcStack:     return "DPC stack";
        case LoaderStartupPanicStack:   return "panic stack";
        case LoaderLoadedProgram:       return "loader";
        default:                        return "other";
    }
}

/* hal/halsh4/generic/timer.c */
extern volatile KIRQL HalpClockInterruptIrql;

/* MMU checks ****************************************************************/

/*
 * Take one page of the given cache color from the top of the free loader
 * memory and zero it. Pages of other colors met on the way are skipped
 * (at most three); the memory manager replaces this allocator.
 */
static
PFN_NUMBER
KiSh4AllocatePageEarly(
    _In_ ULONG Color)
{
    PLIST_ENTRY Entry;

    for (Entry = KeLoaderBlock->MemoryDescriptorListHead.Flink;
         Entry != &KeLoaderBlock->MemoryDescriptorListHead;
         Entry = Entry->Flink)
    {
        PMEMORY_ALLOCATION_DESCRIPTOR Descriptor =
            CONTAINING_RECORD(Entry, MEMORY_ALLOCATION_DESCRIPTOR, ListEntry);

        if (Descriptor->MemoryType != LoaderFree)
            continue;

        while (Descriptor->PageCount)
        {
            PFN_NUMBER Pfn = Descriptor->BasePage + Descriptor->PageCount - 1;

            Descriptor->PageCount--;
            if ((Pfn & (MI_SH4_CACHE_COLORS - 1)) == Color)
            {
                RtlZeroMemory((PVOID)SH4_P1(Pfn << PAGE_SHIFT), PAGE_SIZE);
                return Pfn;
            }
        }
    }

    return 0;
}

/* PTE of an address, read through P1 without the self map */
static
PMMPTE
KiSh4LookupPteEarly(
    _In_ PVOID Address)
{
    PMMPTE PageDirectory = (PMMPTE)SH4_P1(KeLoaderBlock->u.Sh4.PageDirectory);
    PMMPTE Pde = &PageDirectory[(ULONG_PTR)Address >> PDI_SHIFT];
    PMMPTE PageTable = (PMMPTE)SH4_P1((ULONG_PTR)Pde->u.Hard.PageFrameNumber << PAGE_SHIFT);

    return &PageTable[((ULONG_PTR)Address >> PTI_SHIFT) & (PTE_PER_PAGE - 1)];
}

/* Map one test page; page tables get the color of their self-mapped address */
static
PFN_NUMBER
KiSh4MapPageEarly(
    _In_ PVOID Address,
    _In_ BOOLEAN UserPage,
    _In_ BOOLEAN Dirty)
{
    PMMPTE PageDirectory = (PMMPTE)SH4_P1(KeLoaderBlock->u.Sh4.PageDirectory);
    ULONG PdeIndex = (ULONG_PTR)Address >> PDI_SHIFT;
    PMMPTE Pde = &PageDirectory[PdeIndex];
    PMMPTE PageTable;
    PMMPTE Pte;
    PFN_NUMBER Pfn;

    if (!Pde->u.Hard.Valid)
    {
        Pfn = KiSh4AllocatePageEarly(PdeIndex & (MI_SH4_CACHE_COLORS - 1));
        if (!Pfn)
            return 0;

        Pde->u.Long = 0;
        Pde->u.Hard.Valid = 1;
        Pde->u.Hard.Write = 1;
        Pde->u.Hard.Dirty = 1;
        Pde->u.Hard.Cached = 1;
        Pde->u.Hard.Global = 1;
        Pde->u.Hard.Size0 = 1;
        Pde->u.Hard.PageFrameNumber = Pfn;
    }

    PageTable = (PMMPTE)SH4_P1((ULONG_PTR)Pde->u.Hard.PageFrameNumber << PAGE_SHIFT);
    Pte = &PageTable[((ULONG_PTR)Address >> PTI_SHIFT) & (PTE_PER_PAGE - 1)];

    Pfn = KiSh4AllocatePageEarly(MI_SH4_CACHE_COLOR(Address));
    if (!Pfn)
        return 0;

    Pte->u.Long = 0;
    Pte->u.Hard.Valid = 1;
    Pte->u.Hard.Write = 1;
    Pte->u.Hard.Owner = UserPage;
    Pte->u.Hard.Dirty = Dirty;
    Pte->u.Hard.Cached = 1;
    Pte->u.Hard.Global = !UserPage;
    Pte->u.Hard.Size0 = 1;
    Pte->u.Hard.PageFrameNumber = Pfn;

    return Pfn;
}

#define KI_SH4_TEST_SYSTEM_VA   ((PVOID)0xC0800000)
#define KI_SH4_TEST_USER_VA     ((PVOID)0x00010000)

static
BOOLEAN
KiSh4BringupMmuTest(VOID)
{
    PKPRCB Prcb = KeGetCurrentPrcb();
    volatile ULONG *SystemPage = (volatile ULONG *)KI_SH4_TEST_SYSTEM_VA;
    volatile ULONG *UserPage = (volatile ULONG *)KI_SH4_TEST_USER_VA;
    ULONG FillsBefore = Prcb->KeFirstLevelTbFills;
    PFN_NUMBER SystemPfn, UserPfn;
    ULONG PteViaSelfMap, PteDirect;
    BOOLEAN Success = TRUE;

    /* A clean kernel page in P3: the first store raises an initial page
       write exception, which marks the PTE dirty */
    SystemPfn = KiSh4MapPageEarly(KI_SH4_TEST_SYSTEM_VA, FALSE, FALSE);
    UserPfn = KiSh4MapPageEarly(KI_SH4_TEST_USER_VA, TRUE, TRUE);
    if (!SystemPfn || !UserPfn)
    {
        KiSh4Print(TRUE, "MMU test         no free pages\r\n");
        return FALSE;
    }

    SystemPage[0] = 0x5A5A1234;
    SystemPage[1023] = 0xC0DE0042;
    UserPage[0] = 0x12345678;

    /* The same memory through the untranslated P1 alias */
    if ((((volatile ULONG *)SH4_P1(SystemPfn << PAGE_SHIFT))[0] != 0x5A5A1234) ||
        (((volatile ULONG *)SH4_P1(SystemPfn << PAGE_SHIFT))[1023] != 0xC0DE0042) ||
        (((volatile ULONG *)SH4_P1(UserPfn << PAGE_SHIFT))[0] != 0x12345678))
    {
        Success = FALSE;
    }

    /* The page tables through the self map at PTE_BASE */
    PteViaSelfMap = MiAddressToPte(KI_SH4_TEST_SYSTEM_VA)->u.Long;
    PteDirect = KiSh4LookupPteEarly(KI_SH4_TEST_SYSTEM_VA)->u.Long;
    if ((PteViaSelfMap != PteDirect) ||
        !((PMMPTE)&PteDirect)->u.Hard.Dirty ||
        !((PMMPTE)&PteDirect)->u.Hard.Accessed)
    {
        Success = FALSE;
    }

    KiSh4Print(TRUE, "MMU              %s: P3 page %08lX -> %08lX, user page %08lX -> %08lX\r\n",
               Success ? "on" : "FAILED",
               (ULONG_PTR)KI_SH4_TEST_SYSTEM_VA, SystemPfn << PAGE_SHIFT,
               (ULONG_PTR)KI_SH4_TEST_USER_VA, UserPfn << PAGE_SHIFT);
    KiSh4Print(TRUE, "                 PTE %08lX via self map at %p\r\n",
               PteViaSelfMap, MiAddressToPte(KI_SH4_TEST_SYSTEM_VA));
    KiSh4Print(TRUE, "                 %lu TLB refills, %lu initial page write(s)\r\n",
               Prcb->KeFirstLevelTbFills - FillsBefore, KiSh4InitialPageWrites);
    KiSh4Print(TRUE, "                 MMUCR %08lX, TTB %08lX, self-map PDE %08lX\r\n",
               KeSh4ReadControlRegister(SH4_REG_MMUCR),
               KeSh4ReadControlRegister(SH4_REG_TTB),
               ((PMMPTE)SH4_P1(KeLoaderBlock->u.Sh4.PageDirectory))[PTE_BASE >> PDI_SHIFT].u.Long);

    return Success;
}

/* Idle at PASSIVE_LEVEL, redrawing the uptime once per second */
DECLSPEC_NORETURN
static
VOID
KiSh4BringupClockLoop(VOID)
{
    ULONGLONG LastSecond = ~0ULL;

    for (;;)
    {
        ULONGLONG Ticks = KiSh4ReadSystemTime(&KeTickCount);
        ULONGLONG InterruptTime = KiSh4ReadSystemTime(&SharedUserData->InterruptTime);
        ULONGLONG Second = InterruptTime / 10000000;

        if (Second != LastSecond)
        {
            CHAR Line[80];
            ULONG Length;

            LastSecond = Second;
            Length = (ULONG)KiSh4FormatPrint(Line, sizeof(Line),
                "Clock: %lu ticks, uptime %lu s, clock IRQL %lu, IRQL now %lu   ",
                (ULONG)Ticks, (ULONG)Second,
                (ULONG)HalpClockInterruptIrql, (ULONG)KeGetCurrentIrql());
            UNREFERENCED_PARAMETER(Length);

            /* Status bar in the ReactOS boot screen colors */
            VidSolidColorFill(0, 440, 639, 452, BV_COLOR_LIGHT_CYAN);
            VidDisplayStringXY(Line, 8, 440, FALSE);
            KiSh4SerialPutString(Line);
            KiSh4SerialPutString("\r\n");
        }

        /* Sleep until the next interrupt */
        __halt();
    }
}

DECLSPEC_NORETURN
VOID
NTAPI
KiSh4BringupReport(
    _In_ PLOADER_PARAMETER_BLOCK LoaderBlock)
{
    PKIPCR Pcr = (PKIPCR)KeGetPcr();
    PCONFIGURATION_COMPONENT_DATA Display = NULL;
    PLIST_ENTRY Entry;
    ULONG FreePages = 0;
    BOOLEAN MmuWorks;

    /* The display comes back through the ReactOS boot video driver, which
       finds the framebuffer in the ARC configuration tree */
    if (!VidInitialize(TRUE))
    {
        KiSh4SerialPutString("ntoskrnl: VidInitialize failed\r\n");
        KiSh4Halt();
    }

    KiSh4VideoReady = TRUE;
    VidResetDisplay(TRUE);
    VidSolidColorFill(0, 0, 639, 479, BV_COLOR_BLUE);
    VidSetScrollRegion(0, 0, 639, 479);
    VidSetTextColor(BV_COLOR_WHITE);

    KiSh4Print(TRUE, "ReactOS for Sega Dreamcast (SH-4) - kernel phase 2b\r\n\r\n");
    KiSh4Print(TRUE, "This text is drawn by the ReactOS boot video driver (lfbbvid)\r\n");
    KiSh4Print(TRUE, "from the framebuffer described in the ARC configuration tree.\r\n\r\n");

    VidSetTextColor(BV_COLOR_LIGHT_CYAN);
    KiSh4Print(TRUE, "KiSystemStartup  loader block %p, kernel stack %08lX\r\n",
               LoaderBlock, LoaderBlock->KernelStack);
    KiSh4Print(TRUE, "PCR              %p, PRCB %p, %lu bytes\r\n",
               Pcr, Pcr->CurrentPrcb, (ULONG)sizeof(KIPCR));
    KiSh4Print(TRUE, "IRQL             %lu (SR %08lX)\r\n",
               (ULONG)KeGetCurrentIrql(), __sh4_read_sr());
    KiSh4Print(TRUE, "Idle thread      %p, process %p\r\n",
               Pcr->PrcbData.CurrentThread, LoaderBlock->Process);
    KiSh4Print(TRUE, "VBR              %08lX (boot ROM had %08lX)\r\n",
               __sh4_read_vbr(), LoaderBlock->u.Sh4.BootRomVbr);
    KiSh4Print(TRUE, "Caches           I %lu KB, D %lu KB, %lu-byte lines\r\n",
               LoaderBlock->u.Sh4.FirstLevelIcacheSize / 1024,
               LoaderBlock->u.Sh4.FirstLevelDcacheSize / 1024,
               LoaderBlock->u.Sh4.FirstLevelDcacheFillSize);

    Display = KeFindConfigurationNextEntry(LoaderBlock->ConfigurationRoot,
                                           ControllerClass,
                                           DisplayController,
                                           NULL,
                                           &Display);
    KiSh4Print(TRUE, "Display          %s\r\n",
               Display ? Display->ComponentEntry.Identifier : "(not found)");

    KiSh4Print(TRUE, "Physical memory map (%lu MB):\r\n",
               LoaderBlock->u.Sh4.PhysicalMemorySize >> 20);
    for (Entry = LoaderBlock->MemoryDescriptorListHead.Flink;
         Entry != &LoaderBlock->MemoryDescriptorListHead;
         Entry = Entry->Flink)
    {
        PMEMORY_ALLOCATION_DESCRIPTOR Descriptor =
            CONTAINING_RECORD(Entry, MEMORY_ALLOCATION_DESCRIPTOR, ListEntry);

        KiSh4Print(TRUE, "  %08lX - %08lX  %5lu KB  %s\r\n",
                   Descriptor->BasePage << PAGE_SHIFT,
                   ((Descriptor->BasePage + Descriptor->PageCount) << PAGE_SHIFT) - 1,
                   Descriptor->PageCount * (PAGE_SIZE / 1024),
                   KiSh4MemoryTypeName(Descriptor->MemoryType));

        if (Descriptor->MemoryType == LoaderFree)
            FreePages += Descriptor->PageCount;
    }
    KiSh4Print(TRUE, "  Free for the memory manager: %lu KB\r\n", FreePages * (PAGE_SIZE / 1024));

    /* Exception path: a breakpoint goes through trap.S and comes back */
    __debugbreak();
    KiSh4Print(TRUE, "\r\nBreakpoint trap  %s\r\n",
               (KiSh4BreakpointCount == 1) ? "taken and resumed" : "NOT taken");

    /* Memory management unit: page tables, TLB refill, dirty tracking */
    MmuWorks = KiSh4BringupMmuTest();

    /* Interrupt path: start the HAL clock and watch it tick */
    HalInitSystem(1, LoaderBlock);

    if (MmuWorks)
    {
        VidSetTextColor(BV_COLOR_LIGHT_GREEN);
        KiSh4Print(TRUE, "\r\nPhase 2b: traps, IRQL, clock and the MMU work.\r\n");
        VidSetTextColor(BV_COLOR_WHITE);
        KiSh4Print(TRUE, "Next: link the generic kernel and run KiInitializeKernel.\r\n");
    }
    else
    {
        VidSetTextColor(BV_COLOR_LIGHT_RED);
        KiSh4Print(TRUE, "\r\nPhase 2b: the MMU test FAILED (traps, IRQL and clock work).\r\n");
        VidSetTextColor(BV_COLOR_WHITE);
        if (KeGetCurrentPrcb()->KeFirstLevelTbFills == 0)
            KiSh4Print(TRUE, "No TLB refill happened: is the MMU emulated? (Flycast: no)\r\n");
    }

    KiSh4BringupClockLoop();
}

/* EOF */
