/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Exception and interrupt dispatching
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * trap.S builds a KTRAP_FRAME and calls KiSh4ExceptionDispatch or
 * KiSh4InterruptDispatch with interrupts masked. Exceptions the kernel
 * cannot handle yet (there is no KiDispatchException before the rest of
 * Ke/Rtl is ported) stop the system with a description of the trap.
 */

#include <ntoskrnl.h>
#include "ki_sh4.h"

#define NDEBUG
#include <debug.h>

/* Offsets hard-coded in trap.S */
C_ASSERT(sizeof(KTRAP_FRAME) == 0x78);
C_ASSERT(FIELD_OFFSET(KTRAP_FRAME, R0) == 0x00);
C_ASSERT(FIELD_OFFSET(KTRAP_FRAME, R8) == 0x20);
C_ASSERT(FIELD_OFFSET(KTRAP_FRAME, R15) == 0x3C);
C_ASSERT(FIELD_OFFSET(KTRAP_FRAME, PR) == 0x40);
C_ASSERT(FIELD_OFFSET(KTRAP_FRAME, MACH) == 0x44);
C_ASSERT(FIELD_OFFSET(KTRAP_FRAME, MACL) == 0x48);
C_ASSERT(FIELD_OFFSET(KTRAP_FRAME, GBR) == 0x4C);
C_ASSERT(FIELD_OFFSET(KTRAP_FRAME, Spc) == 0x50);
C_ASSERT(FIELD_OFFSET(KTRAP_FRAME, Ssr) == 0x54);
C_ASSERT(FIELD_OFFSET(KTRAP_FRAME, EventCode) == 0x58);
C_ASSERT(FIELD_OFFSET(KTRAP_FRAME, FaultAddress) == 0x5C);
C_ASSERT(FIELD_OFFSET(KTRAP_FRAME, TrapaCode) == 0x60);
C_ASSERT(KIP0PCRADDRESS + FIELD_OFFSET(KIPCR, InitialKernelStack) == 0x8C00F104);
C_ASSERT(KIP0PCRADDRESS + FIELD_OFFSET(KIPCR, PrcbData.KeFirstLevelTbFills) == 0x8C00F664);
C_ASSERT((SH4_PTEL_HARDWARE_MASK & ~0x90) == 0x1FFFF16F);

ULONG KiSh4InitialPageWrites;

/* EXPEVT codes */
#define SH4_EXC_TLB_MISS_READ       0x040
#define SH4_EXC_TLB_MISS_WRITE      0x060
#define SH4_EXC_INITIAL_PAGE_WRITE  0x080
#define SH4_EXC_TLB_PROT_READ       0x0A0
#define SH4_EXC_TLB_PROT_WRITE      0x0C0
#define SH4_EXC_ADDRESS_READ        0x0E0
#define SH4_EXC_ADDRESS_WRITE       0x100
#define SH4_EXC_FPU                 0x120
#define SH4_EXC_TRAPA               0x160
#define SH4_EXC_ILLEGAL             0x180
#define SH4_EXC_ILLEGAL_SLOT        0x1A0
#define SH4_EXC_USER_BREAK          0x1E0
#define SH4_EXC_FPU_DISABLED        0x800
#define SH4_EXC_FPU_DISABLED_SLOT   0x820

static
PCSTR
KiSh4ExceptionName(
    _In_ ULONG EventCode)
{
    switch (EventCode)
    {
        case SH4_EXC_TLB_MISS_READ:      return "TLB miss (read)";
        case SH4_EXC_TLB_MISS_WRITE:     return "TLB miss (write)";
        case SH4_EXC_INITIAL_PAGE_WRITE: return "initial page write";
        case SH4_EXC_TLB_PROT_READ:      return "TLB protection violation (read)";
        case SH4_EXC_TLB_PROT_WRITE:     return "TLB protection violation (write)";
        case SH4_EXC_ADDRESS_READ:       return "address error (read)";
        case SH4_EXC_ADDRESS_WRITE:      return "address error (write)";
        case SH4_EXC_FPU:                return "FPU exception";
        case SH4_EXC_TRAPA:              return "unexpected trapa";
        case SH4_EXC_ILLEGAL:            return "illegal instruction";
        case SH4_EXC_ILLEGAL_SLOT:       return "illegal slot instruction";
        case SH4_EXC_USER_BREAK:         return "user break";
        case SH4_EXC_FPU_DISABLED:       return "FPU used while disabled";
        case SH4_EXC_FPU_DISABLED_SLOT:  return "FPU used while disabled (slot)";
        default:                         return "unknown exception";
    }
}

static
ULONG
KiSh4BugCheckCode(
    _In_ PKTRAP_FRAME TrapFrame,
    _Out_ PCSTR *Name)
{
    switch (TrapFrame->EventCode)
    {
        case SH4_EXC_TLB_MISS_READ:
        case SH4_EXC_TLB_MISS_WRITE:
        case SH4_EXC_TLB_PROT_READ:
        case SH4_EXC_TLB_PROT_WRITE:
        case SH4_EXC_INITIAL_PAGE_WRITE:
            *Name = "PAGE_FAULT_IN_NONPAGED_AREA";
            return PAGE_FAULT_IN_NONPAGED_AREA;

        default:
            *Name = "KMODE_EXCEPTION_NOT_HANDLED";
            return KMODE_EXCEPTION_NOT_HANDLED;
    }
}

/*
 * Stop screen for traps nothing can handle yet. Mirrors the layout of the
 * NT blue screen; KeBugCheckEx replaces it once the kernel is complete.
 */
DECLSPEC_NORETURN
VOID
NTAPI
KiSh4FatalTrap(
    _In_ PKTRAP_FRAME TrapFrame,
    _In_z_ PCSTR Reason)
{
    PCSTR CodeName;
    ULONG Code = KiSh4BugCheckCode(TrapFrame, &CodeName);
    ULONG i;

    KiSh4StopScreen();

    KiSh4Print(TRUE, "*** STOP: 0x%08lX (0x%08lX, 0x%08lX, 0x%08lX, 0x%08lX)\r\n",
               Code, TrapFrame->EventCode, TrapFrame->Spc,
               TrapFrame->FaultAddress, TrapFrame->Ssr);
    KiSh4Print(TRUE, "%s\r\n\r\n", CodeName);
    KiSh4Print(TRUE, "%s: %s at PC %08lX\r\n\r\n",
               Reason, KiSh4ExceptionName(TrapFrame->EventCode), TrapFrame->Spc);

    for (i = 0; i < 16; i += 4)
    {
        PULONG R = &TrapFrame->R0 + i;
        KiSh4Print(TRUE, "R%-2lu %08lX  R%-2lu %08lX  R%-2lu %08lX  R%-2lu %08lX\r\n",
                   i, R[0], i + 1, R[1], i + 2, R[2], i + 3, R[3]);
    }
    KiSh4Print(TRUE, "PR  %08lX  SR  %08lX  GBR %08lX  TEA %08lX\r\n",
               TrapFrame->PR, TrapFrame->Ssr, TrapFrame->GBR, TrapFrame->FaultAddress);
    KiSh4Print(TRUE, "EVT %08lX  IRQL %lu\r\n\r\n",
               TrapFrame->EventCode, (ULONG)KeGetCurrentIrql());
    KiSh4Print(TRUE, "System halted.");

    KiSh4Halt();
}

/*
 * 64-bit compare-exchange for gUSA (user-mode) code, see intrin_sh4.h:
 *   r4 = Destination, r5:r6 = Exchange, r7:r1 = Comperand
 *   r0:r1 = initial value
 * Runs with interrupts masked, so the two 32-bit accesses are atomic.
 */
static
VOID
KiSh4CompareExchange64(
    _Inout_ PKTRAP_FRAME TrapFrame)
{
    volatile ULONG *Destination = (volatile ULONG *)TrapFrame->R4;
    ULONG Low, High;

    /* The destination must be naturally aligned, and user code may only
       pass user addresses */
    if (((ULONG_PTR)Destination & 7) ||
        ((KiGetPreviousMode(TrapFrame) == UserMode) &&
         ((ULONG_PTR)Destination >= (ULONG_PTR)MI_USER_PROBE_ADDRESS)))
    {
        KiSh4FatalTrap(TrapFrame, "Invalid 64-bit compare-exchange target");
    }

    Low = Destination[0];
    High = Destination[1];
    if ((Low == TrapFrame->R7) && (High == TrapFrame->R1))
    {
        Destination[0] = TrapFrame->R5;
        Destination[1] = TrapFrame->R6;
    }

    TrapFrame->R0 = Low;
    TrapFrame->R1 = High;
}

/* PTE mapping an address in the current page directory (P1 walk), or NULL */
static
PMMPTE
KiSh4LookupPte(
    _In_ ULONG_PTR Address)
{
    PMMPTE PageDirectory = (PMMPTE)KeSh4ReadControlRegister(SH4_REG_TTB);
    PMMPTE Pde = &PageDirectory[Address >> PDI_SHIFT];
    PMMPTE PageTable;

    if (!Pde->u.Hard.Valid)
        return NULL;

    PageTable = (PMMPTE)SH4_P1((ULONG_PTR)Pde->u.Hard.PageFrameNumber << PAGE_SHIFT);
    return &PageTable[(Address >> PTI_SHIFT) & (PTE_PER_PAGE - 1)];
}

/*
 * First write to a clean page (PTEL.D = 0). The PTE Dirty bit doubles as
 * the hardware write enable: if the page is writable, mark it dirty, drop
 * the stale TLB entry and let the store run again.
 */
static
BOOLEAN
KiSh4HandleInitialPageWrite(
    _In_ PKTRAP_FRAME TrapFrame)
{
    PMMPTE Pte = KiSh4LookupPte(TrapFrame->FaultAddress);

    if (!Pte || !Pte->u.Hard.Valid || !Pte->u.Hard.Write)
        return FALSE;

    Pte->u.Hard.Dirty = 1;
    KiSh4FlushTlbEntry((PVOID)TrapFrame->FaultAddress);
    KiSh4InitialPageWrites++;
    return TRUE;
}

VOID
NTAPI
KiSh4ExceptionDispatch(
    _Inout_ PKTRAP_FRAME TrapFrame)
{
    if ((TrapFrame->EventCode == SH4_EXC_INITIAL_PAGE_WRITE) &&
        KiSh4HandleInitialPageWrite(TrapFrame))
    {
        return;
    }

    if (TrapFrame->EventCode == SH4_EXC_TRAPA)
    {
        /* SPC already points after the trapa instruction */
        switch (TrapFrame->TrapaCode)
        {
            case KI_SH4_TRAPA_CMPXCHG64:
                KiSh4CompareExchange64(TrapFrame);
                return;

            case KI_SH4_TRAPA_BREAKPOINT:
                /* No kernel debugger yet: report and continue */
                DbgPrint("ntoskrnl: breakpoint at %08lX (no debugger), continuing\r\n",
                         TrapFrame->Spc - 2);
                KiSh4BreakpointCount++;
                return;

            case KI_SH4_TRAPA_DEBUG_SERVICE:
                /* DbgPrint from code that cannot call the kernel directly:
                   r4 = string, r5 = length */
                if (TrapFrame->R4)
                    DbgPrint("%.*s", TrapFrame->R5, (PCSTR)TrapFrame->R4);
                return;

            case KI_SH4_TRAPA_FAST_FAIL:
                KiSh4FatalTrap(TrapFrame, "Fast fail");

            default:
                break;
        }
    }

    KiSh4FatalTrap(TrapFrame, "Unhandled exception");
}

VOID
NTAPI
KiSh4InterruptDispatch(
    _Inout_ PKTRAP_FRAME TrapFrame)
{
    PKIPCR Pcr = (PKIPCR)KeGetPcr();
    ULONG Vector = SH4_INTEVT_TO_VECTOR(TrapFrame->EventCode);
    PKSH4_INTERRUPT_ROUTINE Routine = NULL;

    if (Vector < SH4_MAXIMUM_VECTOR)
        Routine = Pcr->InterruptRoutine[Vector];

    if (!Routine)
        KiSh4FatalTrap(TrapFrame, "Unexpected interrupt");

    Routine(TrapFrame);
}

/* EOF */
