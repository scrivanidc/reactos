/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Exception, interrupt and system service dispatching
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * trap.S builds a KTRAP_FRAME and calls KiSh4ExceptionDispatch or
 * KiSh4InterruptDispatch with interrupts masked (SR.IMASK = 15). The
 * handlers here let interrupts in again where the interrupted code had
 * them, like the i386 trap handlers.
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
C_ASSERT(KIP0PCRADDRESS + FIELD_OFFSET(KIPCR, NtTib) == 0x8C00F01C);
C_ASSERT(KIP0PCRADDRESS + FIELD_OFFSET(KIPCR, InitialKernelStack) == 0x8C00F104);
C_ASSERT(KIP0PCRADDRESS + FIELD_OFFSET(KIPCR, PrcbData.KeFirstLevelTbFills) == 0x8C00F664);
C_ASSERT((SH4_PTEL_HARDWARE_MASK & ~0x90) == 0x1FFFF16F);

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

/* x86-style fault codes understood by MmAccessFault (see sh4/mm.h) */
#define KI_FAULT_PRESENT            0x01
#define KI_FAULT_WRITE              0x02
#define KI_FAULT_INSTRUCTION        0x10

/* FPSCR cause bits */
#define SH4_FPSCR_CAUSE_INEXACT     0x01000
#define SH4_FPSCR_CAUSE_UNDERFLOW   0x02000
#define SH4_FPSCR_CAUSE_OVERFLOW    0x04000
#define SH4_FPSCR_CAUSE_DIVZERO     0x08000
#define SH4_FPSCR_CAUSE_INVALID     0x10000
#define SH4_FPSCR_CAUSE_ERROR       0x20000

/* ps/win32.c */
NTSTATUS NTAPI PsConvertToGuiThread(VOID);

/* exp.c */
VOID NTAPI KiSh4FpuDisabledTrap(_Inout_ PKTRAP_FRAME TrapFrame);
VOID NTAPI KiSh4KernelFpuTrap(_Inout_ PKTRAP_FRAME TrapFrame);
VOID NTAPI KiSh4FlushFpuState(_In_ PKTHREAD Thread);

/* Maximum number of system service arguments (NtAccessCheck... take 17) */
#define KI_SH4_MAXIMUM_SERVICE_ARGUMENTS 20

typedef NTSTATUS
(NTAPI *PKI_SH4_SYSTEM_SERVICE)(
    ULONG, ULONG, ULONG, ULONG, ULONG, ULONG, ULONG, ULONG, ULONG, ULONG,
    ULONG, ULONG, ULONG, ULONG, ULONG, ULONG, ULONG, ULONG, ULONG, ULONG);

/* HELPERS *******************************************************************/

/* Let interrupts in again if the interrupted code had them enabled */
FORCEINLINE
VOID
KiSh4EnableInterruptsFromTrap(
    _In_ PKTRAP_FRAME TrapFrame)
{
    if (KeGetTrapFrameInterruptState(TrapFrame))
        _enable();
}

/* Traps the system cannot survive */
DECLSPEC_NORETURN
static
VOID
KiSh4FatalTrap(
    _In_ PKTRAP_FRAME TrapFrame,
    _In_ ULONG BugCheckCode)
{
    KeBugCheckWithTf(BugCheckCode,
                     TrapFrame->EventCode,
                     TrapFrame->Spc,
                     TrapFrame->FaultAddress,
                     TrapFrame->Ssr,
                     TrapFrame);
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
        (KiUserTrap(TrapFrame) &&
         ((ULONG_PTR)Destination >= (ULONG_PTR)MmUserProbeAddress)))
    {
        KiSh4DispatchException(TrapFrame,
                               STATUS_ACCESS_VIOLATION,
                               0,
                               TrapFrame->Spc - 2,
                               2,
                               1,
                               (ULONG_PTR)Destination,
                               0);
        return;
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

/* PTE mapping an address in the current page directory (uncached P2 walk,
   like the TLB-miss handler), or NULL */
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

    PageTable = (PMMPTE)SH4_P2((ULONG_PTR)Pde->u.Hard.PageFrameNumber << PAGE_SHIFT);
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

    /* User code may only dirty user pages */
    if (KiUserTrap(TrapFrame) && !Pte->u.Hard.Owner)
        return FALSE;

    Pte->u.Hard.Dirty = 1;
    KiSh4FlushTlbEntry((PVOID)TrapFrame->FaultAddress);
    return TRUE;
}

/*
 * Bring-up: the last page faults, with the PDE and PTE the TLB-miss handler
 * sees in memory at that moment, for the failure reports (exp.c)
 */
KI_SH4_FAULT_RECORD KiSh4FaultRecords[KI_SH4_FAULT_RECORDS];
ULONG KiSh4FaultRecordIndex;

static
VOID
KiSh4RecordFault(
    _In_ PKTRAP_FRAME TrapFrame)
{
    PKI_SH4_FAULT_RECORD Record;
    PMMPTE PageDirectory = (PMMPTE)KeSh4ReadControlRegister(SH4_REG_TTB);
    PMMPTE Pte;

    Record = &KiSh4FaultRecords[KiSh4FaultRecordIndex++ % KI_SH4_FAULT_RECORDS];
    Record->Address = TrapFrame->FaultAddress;
    Record->EventCode = TrapFrame->EventCode;
    Record->Pc = TrapFrame->Spc;
    Record->Pr = TrapFrame->PR;
    Record->Pde = PageDirectory[TrapFrame->FaultAddress >> PDI_SHIFT].u.Long;
    Pte = KiSh4LookupPte(TrapFrame->FaultAddress);
    Record->Pte = Pte ? Pte->u.Long : 0xFFFFFFFF;
}

/*
 * Grow a user stack past its guard page.
 *
 * On x86 and ARM, a function whose frame is larger than a page probes its
 * stack page by page (_chkstk), so the guard page below the committed part
 * of the stack is always touched first and MmAccessFault moves it down.
 * sh-elf-gcc has no stack probing: such a frame (FindFirstFileExW has a
 * 4 KB one) jumps over the guard page into reserved, uncommitted memory.
 * A fault there, inside the current thread's stack reservation, commits
 * the stack down to the faulting page and puts the guard page below it,
 * as the probes would have.
 */
static
BOOLEAN
KiSh4GrowUserStack(
    _In_ ULONG_PTR Address)
{
    static ULONG Reports;
    PTEB Teb = (PTEB)KeGetCurrentThread()->Teb;
    ULONG_PTR Limit, Deallocation;
    PVOID Base;
    SIZE_T Size;
    NTSTATUS Status;

    if (!Teb ||
        (Address > (ULONG_PTR)MM_HIGHEST_USER_ADDRESS) ||
        KeIsAttachedProcess() ||
        PsGetCurrentThread()->AddressSpaceOwner)
    {
        return FALSE;
    }

    _SEH2_TRY
    {
        Limit = (ULONG_PTR)Teb->NtTib.StackLimit;
        Deallocation = (ULONG_PTR)Teb->DeallocationStack;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        _SEH2_YIELD(return FALSE);
    }
    _SEH2_END;

    /* Below the committed part, leaving room for a guard page above the
       end of the reservation (closer than that is a stack overflow) */
    if ((Address >= Limit) ||
        ((ULONG_PTR)PAGE_ALIGN(Address) < Deallocation + 2 * PAGE_SIZE))
    {
        return FALSE;
    }

    /* Commit from the faulting page up to the old limit (and the page at
       it, so that a guard page there or just below becomes normal) */
    Base = PAGE_ALIGN(Address);
    Size = (ULONG_PTR)PAGE_ALIGN(Limit) + PAGE_SIZE - (ULONG_PTR)Base;
    Status = ZwAllocateVirtualMemory(NtCurrentProcess(), &Base, 0, &Size,
                                     MEM_COMMIT, PAGE_READWRITE);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("Stack growth to %p failed (Status %lx)\n", (PVOID)Address, Status);
        return FALSE;
    }

    /* The new guard page */
    Base = (PVOID)((ULONG_PTR)PAGE_ALIGN(Address) - PAGE_SIZE);
    Size = PAGE_SIZE;
    Status = ZwAllocateVirtualMemory(NtCurrentProcess(), &Base, 0, &Size,
                                     MEM_COMMIT, PAGE_READWRITE | PAGE_GUARD);
    if (!NT_SUCCESS(Status))
        DPRINT1("No new stack guard page at %p (Status %lx)\n", Base, Status);

    _SEH2_TRY
    {
        Teb->NtTib.StackLimit = PAGE_ALIGN(Address);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        NOTHING;
    }
    _SEH2_END;

    if (Reports < 8)
    {
        Reports++;
        DPRINT1("Stack of thread %p grown from %p to %p\n",
                PsGetCurrentThreadId(), (PVOID)Limit, PAGE_ALIGN(Address));
    }
    return TRUE;
}

/* TLB miss, protection violation or initial page write */
static
VOID
KiSh4PageFault(
    _Inout_ PKTRAP_FRAME TrapFrame)
{
    ULONG_PTR Address = TrapFrame->FaultAddress;
    ULONG FaultCode = 0;
    NTSTATUS Status;

    KiSh4RecordFault(TrapFrame);

    switch (TrapFrame->EventCode)
    {
        case SH4_EXC_TLB_MISS_WRITE:
            FaultCode = KI_FAULT_WRITE;
            break;

        case SH4_EXC_TLB_PROT_READ:
            FaultCode = KI_FAULT_PRESENT;
            break;

        case SH4_EXC_TLB_PROT_WRITE:
        case SH4_EXC_INITIAL_PAGE_WRITE:
            FaultCode = KI_FAULT_PRESENT | KI_FAULT_WRITE;
            break;
    }

    /* An instruction TLB miss reports the fetch address in both TEA and SPC */
    if ((TrapFrame->EventCode == SH4_EXC_TLB_MISS_READ) && (Address == TrapFrame->Spc))
        FaultCode |= KI_FAULT_INSTRUCTION;

    KiSh4EnableInterruptsFromTrap(TrapFrame);

    Status = MmAccessFault(FaultCode,
                           (PVOID)Address,
                           KiGetPreviousMode(TrapFrame),
                           TrapFrame);
    if (NT_SUCCESS(Status))
    {
        /* The PTE changed: drop any stale TLB entry */
        KiSh4FlushTlbEntry((PVOID)Address);
        return;
    }

    if (Status == STATUS_IN_PAGE_ERROR)
    {
        KiSh4DispatchException(TrapFrame,
                               STATUS_IN_PAGE_ERROR,
                               0,
                               TrapFrame->Spc,
                               3,
                               (FaultCode & KI_FAULT_WRITE) ? 1 : 0,
                               Address,
                               Status);
        return;
    }

    if ((Status == STATUS_GUARD_PAGE_VIOLATION) ||
        (Status == STATUS_STACK_OVERFLOW) ||
        (Status == STATUS_DATATYPE_MISALIGNMENT))
    {
        KiSh4DispatchException(TrapFrame,
                               Status,
                               0,
                               TrapFrame->Spc,
                               2,
                               (FaultCode & KI_FAULT_WRITE) ? 1 : 0,
                               Address,
                               0);
        return;
    }

    /* A large stack frame that jumped over the guard page */
    if ((Status == STATUS_ACCESS_VIOLATION) && KiSh4GrowUserStack(Address))
    {
        KiSh4FlushTlbEntry((PVOID)Address);
        return;
    }

    KiSh4DispatchException(TrapFrame,
                           KI_EXCEPTION_ACCESS_VIOLATION,
                           0,
                           TrapFrame->Spc,
                           2,
                           (FaultCode & KI_FAULT_WRITE) ? 1 : 0,
                           Address,
                           0);
}

/* Floating point exception (user mode only: the kernel never uses the FPU) */
static
VOID
KiSh4FpuException(
    _Inout_ PKTRAP_FRAME TrapFrame)
{
    PKTHREAD Thread = KeGetCurrentThread();
    ULONG Fpscr;
    NTSTATUS Code;

    KiSh4FlushFpuState(Thread);
    Fpscr = KeGetFpuState(Thread)->Fpscr;

    if (Fpscr & SH4_FPSCR_CAUSE_INVALID)
        Code = STATUS_FLOAT_INVALID_OPERATION;
    else if (Fpscr & SH4_FPSCR_CAUSE_DIVZERO)
        Code = STATUS_FLOAT_DIVIDE_BY_ZERO;
    else if (Fpscr & SH4_FPSCR_CAUSE_OVERFLOW)
        Code = STATUS_FLOAT_OVERFLOW;
    else if (Fpscr & SH4_FPSCR_CAUSE_UNDERFLOW)
        Code = STATUS_FLOAT_UNDERFLOW;
    else if (Fpscr & SH4_FPSCR_CAUSE_INEXACT)
        Code = STATUS_FLOAT_INEXACT_RESULT;
    else
        Code = STATUS_FLOAT_INVALID_OPERATION;

    KiSh4EnableInterruptsFromTrap(TrapFrame);
    KiSh4DispatchException(TrapFrame, Code, 0, TrapFrame->Spc, 0, 0, 0, 0);
}

/*
 * System service (trapa #0x20): R0 = service number, arguments in R4-R7
 * and, from the fifth on, on the caller's stack at R15 (Renesas ABI).
 * Returns the trap frame, which moves when the thread becomes a GUI thread
 * (PsConvertToGuiThread switches to a large kernel stack).
 */
/*
 * SH-4 bring-up: a hardware write watchpoint (UBC channel A) on the word
 * where KiSh4SystemService saved its return address, armed for GUI system
 * calls made inside a user-mode callback: something zeroes that word.
 */
#define SH4_UBC_BARA    0xFF200000UL
#define SH4_UBC_BAMRA   0xFF200004UL
#define SH4_UBC_BBRA    0xFF200008UL
#define SH4_UBC_BRCR    0xFF200020UL

static
VOID
KiSh4WatchWrite(
    _In_opt_ PVOID Address)
{
    WRITE_REGISTER_USHORT((PUSHORT)SH4_UBC_BBRA, 0);
    if (!Address)
        return;
    WRITE_REGISTER_ULONG((PULONG)SH4_UBC_BARA, (ULONG)(ULONG_PTR)Address);
    WRITE_REGISTER_UCHAR((PUCHAR)SH4_UBC_BAMRA, 0x04);  /* All address bits, no ASID */
    WRITE_REGISTER_USHORT((PUSHORT)SH4_UBC_BRCR, 0);
    WRITE_REGISTER_USHORT((PUSHORT)SH4_UBC_BBRA, 0x28); /* Operand write, any size */
}

/* UBC self-test (KiSh4UbcSelfTest): the break of a write to this word */
static volatile ULONG KiSh4UbcTestWord;
static volatile ULONG KiSh4UbcTestHits;
ULONG KiSh4LastService;

static
VOID
KiSh4UserBreak(
    _Inout_ PKTRAP_FRAME TrapFrame)
{
    ULONG Address = READ_REGISTER_ULONG((PULONG)SH4_UBC_BARA);

    if (Address == (ULONG)(ULONG_PTR)&KiSh4UbcTestWord)
    {
        KiSh4WatchWrite(NULL);
        WRITE_REGISTER_USHORT((PUSHORT)SH4_UBC_BRCR, 0);
        KiSh4UbcTestHits++;
        return;
    }

    KiSh4WatchWrite(NULL);
    WRITE_REGISTER_USHORT((PUSHORT)SH4_UBC_BRCR, 0);
    DbgPrint("*** Watched write to %08lx: after %08lx, PR %08lx, R15 %08lx, SR %08lx\n",
             Address, TrapFrame->Spc, TrapFrame->PR, TrapFrame->R15, TrapFrame->Ssr);
    DbgPrint("  R0 %08lx R1 %08lx R2 %08lx R3 %08lx R4 %08lx R5 %08lx R6 %08lx R7 %08lx\n",
             TrapFrame->R0, TrapFrame->R1, TrapFrame->R2, TrapFrame->R3,
             TrapFrame->R4, TrapFrame->R5, TrapFrame->R6, TrapFrame->R7);
    DbgPrint("  R8 %08lx R9 %08lx R10 %08lx R11 %08lx R12 %08lx R13 %08lx R14 %08lx\n",
             TrapFrame->R8, TrapFrame->R9, TrapFrame->R10, TrapFrame->R11,
             TrapFrame->R12, TrapFrame->R13, TrapFrame->R14);
}

VOID
NTAPI
KiSh4UbcSelfTest(VOID)
{
    KiSh4WatchWrite((PVOID)&KiSh4UbcTestWord);
    KiSh4UbcTestWord = 0x1234;
    KiSh4WatchWrite(NULL);
    DbgPrint("UBC self-test: %s (BBRA %04x BRCR %04x)\n",
             KiSh4UbcTestHits ? "write watch works" : "NO BREAK",
             READ_REGISTER_USHORT((PUSHORT)SH4_UBC_BBRA),
             READ_REGISTER_USHORT((PUSHORT)SH4_UBC_BRCR));
}

static
PKTRAP_FRAME
KiSh4SystemService(
    _Inout_ PKTRAP_FRAME TrapFrame)
{
    PKTHREAD Thread = KeGetCurrentThread();
    PKSERVICE_TABLE_DESCRIPTOR DescriptorTable;
    ULONG Arguments[KI_SH4_MAXIMUM_SERVICE_ARGUMENTS];
    ULONG SystemCallNumber = TrapFrame->R0;
    ULONG Id, Offset, ArgumentCount, i;
    PULONG StackArguments;
    NTSTATUS Status;

    /* Chain trap frames, save the previous mode and the SEH chain */
    TrapFrame->TrapFrame = (ULONG)(ULONG_PTR)Thread->TrapFrame;
    TrapFrame->PreviousPreviousMode = Thread->PreviousMode;
    TrapFrame->ExceptionList = KeGetPcr()->NtTib.ExceptionList;
    KeGetPcr()->NtTib.ExceptionList = EXCEPTION_CHAIN_END;

    /* Set thread fields */
    Thread->TrapFrame = TrapFrame;
    Thread->PreviousMode = KiGetPreviousMode(TrapFrame);

    /* Enable interrupts */
    KiSh4EnableInterruptsFromTrap(TrapFrame);

    /* Decode the system call number */
    Offset = (SystemCallNumber >> SERVICE_TABLE_SHIFT) & SERVICE_TABLE_MASK;
    Id = SystemCallNumber & SERVICE_NUMBER_MASK;

    /* Get descriptor table */
    DescriptorTable = (PVOID)((ULONG_PTR)Thread->ServiceTable + Offset);

    /* Validate the system call number */
    if (Id >= DescriptorTable->Limit)
    {
        /* Check if this is a GUI call */
        if (!(Offset & SERVICE_TABLE_TEST))
        {
            Status = STATUS_INVALID_SYSTEM_SERVICE;
            goto ExitCall;
        }

        /* Convert us to a GUI thread: this moves the kernel stack, so
           reload the trap frame from the thread */
        Status = PsConvertToGuiThread();
        TrapFrame = *(volatile PKTRAP_FRAME *)&Thread->TrapFrame;
        DescriptorTable = (PVOID)((ULONG_PTR)Thread->ServiceTable + Offset);
        if (!NT_SUCCESS(Status))
            goto ExitCall;

        if (Id >= DescriptorTable->Limit)
        {
            Status = STATUS_INVALID_SYSTEM_SERVICE;
            goto ExitCall;
        }
    }

    /* SH-4 bring-up: the last service, for the kernel exception report */
    KiSh4LastService = SystemCallNumber;

    /* Check if this is a GUI call */
    if (Offset & SERVICE_TABLE_TEST)
    {
        /* Get the batch count and flush if necessary */
        if (NtCurrentTeb()->GdiBatchCount) KeGdiFlushUserBatch();
    }

    /* Increase system call count */
    KeGetCurrentPrcb()->KeSystemCalls++;

    /* Gather the arguments */
    ArgumentCount = DescriptorTable->Number[Id] / sizeof(ULONG);
    if (ArgumentCount > KI_SH4_MAXIMUM_SERVICE_ARGUMENTS)
    {
        /* No NT service takes that many arguments */
        Status = STATUS_INVALID_SYSTEM_SERVICE;
        goto ExitCall;
    }

    Arguments[0] = TrapFrame->R4;
    Arguments[1] = TrapFrame->R5;
    Arguments[2] = TrapFrame->R6;
    Arguments[3] = TrapFrame->R7;
    for (i = 4; i < KI_SH4_MAXIMUM_SERVICE_ARGUMENTS; i++)
        Arguments[i] = 0;

    if (ArgumentCount > 4)
    {
        StackArguments = (PULONG)TrapFrame->R15;
        _SEH2_TRY
        {
            if (KiUserTrap(TrapFrame))
            {
                ProbeForRead(StackArguments,
                             (ArgumentCount - 4) * sizeof(ULONG),
                             sizeof(ULONG));
            }

            for (i = 4; i < ArgumentCount; i++)
                Arguments[i] = StackArguments[i - 4];
        }
        _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
        {
            Status = _SEH2_GetExceptionCode();
            _SEH2_YIELD(goto ExitCall);
        }
        _SEH2_END;
    }

    /* Make the system call */
    Status = ((PKI_SH4_SYSTEM_SERVICE)DescriptorTable->Base[Id])(
        Arguments[0], Arguments[1], Arguments[2], Arguments[3],
        Arguments[4], Arguments[5], Arguments[6], Arguments[7],
        Arguments[8], Arguments[9], Arguments[10], Arguments[11],
        Arguments[12], Arguments[13], Arguments[14], Arguments[15],
        Arguments[16], Arguments[17], Arguments[18], Arguments[19]);

    /* A service must not return at raised IRQL or with APCs disabled */
    if (KeGetCurrentIrql() != PASSIVE_LEVEL)
    {
        KeBugCheckEx(IRQL_GT_ZERO_AT_SYSTEM_SERVICE,
                     (ULONG_PTR)DescriptorTable->Base[Id],
                     KeGetCurrentIrql(),
                     0,
                     0);
    }

ExitCall:
    /* Back to user mode: kernel code is done with the FPU (its registers
       hold nothing the user thread needs, see KiSh4KernelFpuTrap) */
    if (KiUserTrap(TrapFrame))
        Thread->NpxState = 0;

    /* Restore the old trap frame, previous mode and SEH chain */
    _disable();
    Thread->TrapFrame = (PKTRAP_FRAME)TrapFrame->TrapFrame;
    Thread->PreviousMode = (KPROCESSOR_MODE)TrapFrame->PreviousPreviousMode;
    KeGetPcr()->NtTib.ExceptionList = TrapFrame->ExceptionList;

    TrapFrame->R0 = (ULONG)Status;
    return TrapFrame;
}

/* trap.S */
DECLSPEC_NORETURN
VOID
KiSh4ExitTrapFrame(
    _In_ PKTRAP_FRAME TrapFrame);

/*
 * Leave a system service through its trap frame without returning to the
 * dispatcher (NtContinue, NtRaiseException, new user threads), like
 * KiServiceExit2 on i386: restore what the system service entry saved, the
 * SEH chain (reset to EXCEPTION_CHAIN_END while the service runs) and the
 * previous mode. Without this, a kernel-mode ZwContinue (RtlUnwind) would
 * resume with an empty SEH chain.
 */
DECLSPEC_NORETURN
VOID
KiExceptionExit(
    _In_ PKTRAP_FRAME TrapFrame,
    _In_ PKEXCEPTION_FRAME ExceptionFrame)
{
    UNREFERENCED_PARAMETER(ExceptionFrame);

    _disable();
    if (KiUserTrap(TrapFrame))
        KeGetCurrentThread()->NpxState = 0;
    KeGetPcr()->NtTib.ExceptionList = TrapFrame->ExceptionList;
    KeGetCurrentThread()->PreviousMode = (KPROCESSOR_MODE)TrapFrame->PreviousPreviousMode;
    KiSh4ExitTrapFrame(TrapFrame);
}

/*
 * Debug service (trapa #0x23): R4 = service, R5/R6 = arguments 1/2, R7/R1
 * = arguments 3/4 (read by kdtrap.c from the context). Dispatched as a
 * STATUS_BREAKPOINT like the x86 int 2Dh.
 */
static
VOID
KiSh4DebugService(
    _Inout_ PKTRAP_FRAME TrapFrame,
    _In_ ULONG Service)
{
    KiSh4EnableInterruptsFromTrap(TrapFrame);


    /* KiDispatchException moves the context PC back to the trapa */
    KiSh4DispatchException(TrapFrame,
                           STATUS_BREAKPOINT,
                           0,
                           TrapFrame->Spc - 2,
                           3,
                           Service,
                           TrapFrame->R5,
                           TrapFrame->R6);
}

/* DISPATCHERS ***************************************************************/

/*
 * A user gUSA sequence (see sh4/ke.h) interrupted before its end restarts
 * from its beginning when the thread resumes: the final store has not
 * happened, and its loads may be stale by then.
 */
FORCEINLINE
VOID
KiSh4RestartGusaSequence(
    _Inout_ PKTRAP_FRAME TrapFrame)
{
    ULONG Start;

    if (!KiSh4InGusaSequence(TrapFrame))
        return;

    Start = TrapFrame->R0 + (LONG)TrapFrame->R15;
    if ((TrapFrame->Spc >= Start) && (TrapFrame->Spc < TrapFrame->R0))
        TrapFrame->Spc = Start;
}

VOID
NTAPI
KiSh4ExceptionDispatch(
    _Inout_ PKTRAP_FRAME TrapFrame)
{
    ULONG_PTR Address = TrapFrame->FaultAddress;

    KiSh4RestartGusaSequence(TrapFrame);

    switch (TrapFrame->EventCode)
    {
        case SH4_EXC_INITIAL_PAGE_WRITE:
            if (KiSh4HandleInitialPageWrite(TrapFrame))
                break;
            KiSh4PageFault(TrapFrame);
            break;

        case SH4_EXC_TLB_MISS_READ:
        case SH4_EXC_TLB_MISS_WRITE:
        case SH4_EXC_TLB_PROT_READ:
        case SH4_EXC_TLB_PROT_WRITE:
            KiSh4PageFault(TrapFrame);
            break;

        case SH4_EXC_ADDRESS_READ:
        case SH4_EXC_ADDRESS_WRITE:
            KiSh4EnableInterruptsFromTrap(TrapFrame);

            /* Misaligned MOV.W/MOV.L: emulate it and resume (align.c) */
            if (KiSh4FixAlignment(TrapFrame))
                break;

            /* User code touching P1-P4 gets an address error, not a TLB
               fault: report an access violation like for any kernel page */
            if (KiUserTrap(TrapFrame) && (Address >= 0x80000000))
            {
                KiSh4DispatchException(TrapFrame,
                                       STATUS_ACCESS_VIOLATION,
                                       0,
                                       TrapFrame->Spc,
                                       2,
                                       TrapFrame->EventCode == SH4_EXC_ADDRESS_WRITE,
                                       Address,
                                       0);
            }
            else
            {
                KiSh4DispatchException(TrapFrame,
                                       STATUS_DATATYPE_MISALIGNMENT,
                                       0,
                                       TrapFrame->Spc,
                                       2,
                                       TrapFrame->EventCode == SH4_EXC_ADDRESS_WRITE,
                                       Address,
                                       0);
            }
            break;

        case SH4_EXC_ILLEGAL:
        case SH4_EXC_ILLEGAL_SLOT:
            KiSh4EnableInterruptsFromTrap(TrapFrame);
            KiSh4DispatchException(TrapFrame,
                                   STATUS_ILLEGAL_INSTRUCTION,
                                   0,
                                   TrapFrame->Spc,
                                   0, 0, 0, 0);
            break;

        case SH4_EXC_FPU_DISABLED:
        case SH4_EXC_FPU_DISABLED_SLOT:
            /* Kernel code built with FPU registers (SH4_KERNEL_FPU) */
            if (!KiUserTrap(TrapFrame))
                KiSh4KernelFpuTrap(TrapFrame);
            else
                KiSh4FpuDisabledTrap(TrapFrame);
            break;

        case SH4_EXC_USER_BREAK:
            KiSh4UserBreak(TrapFrame);
            break;

        case SH4_EXC_FPU:
            if (!KiUserTrap(TrapFrame))
                KiSh4FatalTrap(TrapFrame, TRAP_CAUSE_UNKNOWN);
            KiSh4FpuException(TrapFrame);
            break;

        case SH4_EXC_TRAPA:
            /* SPC already points after the trapa instruction */
            switch (TrapFrame->TrapaCode)
            {
                case KI_SH4_TRAPA_SYSTEM_SERVICE:
                    TrapFrame = KiSh4SystemService(TrapFrame);
                    break;

                case KI_SH4_TRAPA_CMPXCHG64:
                    KiSh4CompareExchange64(TrapFrame);
                    break;

                case KI_SH4_TRAPA_BREAKPOINT:
                    /* DbgBreakPointWithStatus passes the status in R4 */
                    KiSh4DebugService(TrapFrame, BREAKPOINT_BREAK);
                    break;

                case KI_SH4_TRAPA_DEBUG_SERVICE:
                    KiSh4DebugService(TrapFrame, TrapFrame->R4);
                    break;

                case KI_SH4_TRAPA_FAST_FAIL:
                    KiSh4EnableInterruptsFromTrap(TrapFrame);
                    KiSh4DispatchException(TrapFrame,
                                           STATUS_STACK_BUFFER_OVERRUN,
                                           EXCEPTION_NONCONTINUABLE,
                                           TrapFrame->Spc - 2,
                                           1,
                                           TrapFrame->R4,
                                           0,
                                           0);
                    break;

                default:
                    KiSh4EnableInterruptsFromTrap(TrapFrame);
                    KiSh4DispatchException(TrapFrame,
                                           STATUS_ILLEGAL_INSTRUCTION,
                                           0,
                                           TrapFrame->Spc - 2,
                                           0, 0, 0, 0);
                    break;
            }
            break;

        default:
            KiSh4FatalTrap(TrapFrame, TRAP_CAUSE_UNKNOWN);
    }

    /* Back to user mode: deliver pending user APCs first */
    _disable();
    if (KiUserTrap(TrapFrame))
        KiSh4PrepareUserReturn(TrapFrame);
}

VOID
NTAPI
KiSh4InterruptDispatch(
    _Inout_ PKTRAP_FRAME TrapFrame)
{
    PKIPCR Pcr = (PKIPCR)KeGetPcr();
    ULONG Vector = SH4_INTEVT_TO_VECTOR(TrapFrame->EventCode);
    PKSH4_INTERRUPT_ROUTINE Routine = NULL;

    KiSh4RestartGusaSequence(TrapFrame);

    if (Vector < SH4_MAXIMUM_VECTOR)
        Routine = Pcr->InterruptRoutine[Vector];

    if (!Routine)
    {
        KeBugCheckWithTf(TRAP_CAUSE_UNKNOWN,
                         TrapFrame->EventCode,
                         TrapFrame->Spc,
                         0,
                         TrapFrame->Ssr,
                         TrapFrame);
    }

    Routine(TrapFrame);

    _disable();
    if (KiUserTrap(TrapFrame))
        KiSh4PrepareUserReturn(TrapFrame);
}

/* EOF */
