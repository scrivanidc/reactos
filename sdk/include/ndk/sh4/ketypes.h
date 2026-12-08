/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     SH-4 type definitions for the Kernel services
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The KPRCB follows the i386 NT 5.2 layout that the generic ReactOS kernel
 * code is written against, without the x86-only members. KIPCR extends the
 * public KPCR of xdk/sh4/ke.h and holds the KPRCB, all in one page at
 * KIP0PCRADDRESS (P1, uniprocessor).
 */

#ifndef _SH4_KETYPES_H
#define _SH4_KETYPES_H

#ifdef __cplusplus
extern "C" {
#endif

//
// CPU Vendors
//
typedef enum
{
    CPU_UNKNOWN = 0,
    CPU_HITACHI = 1,
} CPU_VENDORS;

//
// SH-4 has no x86 LDT; keep the type for the generic system call tables
//
#define LDT_ENTRY               ULONG

//
// Initial user-mode SR: register bank 0, interrupts enabled (IMASK 0), FPU
// off until the first floating point instruction (lazy FPU switching);
// FPSCR: single precision, round to nearest, denormals flushed to zero
//
#define SH4_SR_USER_INITIAL     0x00008000
#define SH4_FPSCR_USER_INITIAL  0x00040000

//
// IPI Types (the Dreamcast is uniprocessor, but the generic code uses them)
//
#define IPI_APC                 1
#define IPI_DPC                 2
#define IPI_FREEZE              4
#define IPI_PACKET_READY        8
#define IPI_SYNCH_REQUEST       16

//
// PRCB Flags
//
#define PRCB_MINOR_VERSION      1
#define PRCB_MAJOR_VERSION      1
#define PRCB_BUILD_DEBUG        1
#define PRCB_BUILD_UNIPROCESSOR 2

//
// HAL Variables
//
#define INITIAL_STALL_COUNT     100
#define MM_HAL_VA_START         0xDFC00000  // Top 4 MB of P3
#define MM_HAL_VA_END           0xDFFFFFFF

//
// Static Kernel-Mode Address start (P1, see xdk/sh4/mm.h)
//
#define KSEG0_BASE              0x80000000

//
// Synchronization-level IRQL
//
#define SYNCH_LEVEL             DISPATCH_LEVEL

//
// Double fault stack size
//
#define DOUBLE_FAULT_STACK_SIZE 0x3000

//
// Number of pool lookaside lists per pool in the PRCB
//
#define NUMBER_POOL_LOOKASIDE_LISTS 32

//
// trapa vectors used by the port (must match intrin_sh4.h)
//
#define KI_SH4_TRAPA_SYSTEM_SERVICE 0x20
#define KI_SH4_TRAPA_CMPXCHG64      0x21
#define KI_SH4_TRAPA_BREAKPOINT     0x22
#define KI_SH4_TRAPA_DEBUG_SERVICE  0x23
#define KI_SH4_TRAPA_FAST_FAIL      0x24

//
// Interrupt vectors: INTEVT codes 0x200-0xFE0 in steps of 0x20
//
#define SH4_MAXIMUM_VECTOR          128
#define SH4_INTEVT_TO_VECTOR(Code)  (((Code) - 0x200) >> 5)

//
// Structure for CPUID info (no CPUID instruction on SH-4)
//
typedef union _CPU_INFO
{
    ULONG Dummy;
} CPU_INFO, *PCPU_INFO;

//
// FPU state: FPSCR, FPUL and both banks of 16 single-precision registers
//
typedef struct _KSH4_FPU_STATE
{
    ULONG Fpscr;
    ULONG Fpul;
    ULONG FRegs[16];
    ULONG XFRegs[16];
} KSH4_FPU_STATE, *PKSH4_FPU_STATE;

//
// Trap Frame: built by the exception entry for every exception, interrupt
// and system call. It holds the complete integer state of the interrupted
// code; the FPU state is switched lazily (SR.FD).
//
typedef struct _KTRAP_FRAME
{
    ULONG R0;
    ULONG R1;
    ULONG R2;
    ULONG R3;
    ULONG R4;
    ULONG R5;
    ULONG R6;
    ULONG R7;
    ULONG R8;
    ULONG R9;
    ULONG R10;
    ULONG R11;
    ULONG R12;
    ULONG R13;
    ULONG R14;
    ULONG R15;          // Stack pointer of the interrupted code
    ULONG PR;
    ULONG MACH;
    ULONG MACL;
    ULONG GBR;
    ULONG Spc;          // Saved program counter (SPC)
    ULONG Ssr;          // Saved status register (SSR)
    ULONG EventCode;    // EXPEVT or INTEVT
    ULONG FaultAddress; // TEA for address errors and TLB faults
    ULONG TrapaCode;    // TRA >> 2 for trapa
    struct _EXCEPTION_REGISTRATION_RECORD *ExceptionList;
    ULONG PreviousPreviousMode;
    KIRQL PreviousIrql;
    KPROCESSOR_MODE PreviousMode;
    BOOLEAN ExceptionActive;
    UCHAR Reserved;
    ULONG TrapFrame;    // Previous trap frame of the thread (callbacks)
    ULONG Reserved2;
} KTRAP_FRAME, *PKTRAP_FRAME;

#ifndef NTOS_MODE_USER

//
// Interrupt routine called by the trap handler for one vector. It runs
// with interrupts masked (SR.IMASK = 15) at the IRQL of the interrupted
// code, and raises the IRQL itself (HalBeginSystemInterrupt).
//
typedef
VOID
(NTAPI *PKSH4_INTERRUPT_ROUTINE)(
    _In_ PKTRAP_FRAME TrapFrame);

//
// Exception Frame: the callee-saved state (R8-R14, PR, FR12-FR15) for
// exception dispatching and context switching
//
typedef struct _KEXCEPTION_FRAME
{
    ULONG R8;
    ULONG R9;
    ULONG R10;
    ULONG R11;
    ULONG R12;
    ULONG R13;
    ULONG R14;
    ULONG PR;
    ULONG Fr12;
    ULONG Fr13;
    ULONG Fr14;
    ULONG Fr15;
    ULONG Fpscr;
    ULONG Reserved;
} KEXCEPTION_FRAME, *PKEXCEPTION_FRAME;

//
// Special Registers Structure (outside of CONTEXT)
//
typedef struct _KSPECIAL_REGISTERS
{
    ULONG Sr;
    ULONG Vbr;
    ULONG Ttb;
    ULONG Pteh;
    ULONG Mmucr;
    ULONG Ccr;
    ULONG Qacr0;
    ULONG Qacr1;
    ULONG Reserved[8];
} KSPECIAL_REGISTERS, *PKSPECIAL_REGISTERS;

//
// Processor State Data
//
typedef struct _KPROCESSOR_STATE
{
    CONTEXT ContextFrame;
    KSPECIAL_REGISTERS SpecialRegisters;
} KPROCESSOR_STATE, *PKPROCESSOR_STATE;

//
// Processor Region Control Block
//
typedef struct _KPRCB
{
    USHORT MinorVersion;
    USHORT MajorVersion;
    struct _KTHREAD *CurrentThread;
    struct _KTHREAD *NextThread;
    struct _KTHREAD *IdleThread;
    UCHAR Number;
    UCHAR Reserved;
    USHORT BuildType;
    KAFFINITY SetMember;
    UCHAR CpuType;
    UCHAR CpuID;
    USHORT CpuStep;
    KPROCESSOR_STATE ProcessorState;
    ULONG KernelReserved[16];
    ULONG HalReserved[16];
    KSPIN_LOCK_QUEUE LockQueue[LockQueueMaximumLock];
    struct _KTHREAD *FpuThread;     // Thread owning the FPU registers
    ULONG InterruptCount;
    ULONG KernelTime;
    ULONG UserTime;
    ULONG DpcTime;
    ULONG DebugDpcTime;
    ULONG InterruptTime;
    ULONG AdjustDpcThreshold;
    ULONG PageColor;
    UCHAR SkipTick;
    UCHAR DebuggerSavedIRQL;
    UCHAR NodeColor;
    UCHAR Spare1;
    ULONG NodeShiftedColor;
    struct _KNODE *ParentNode;
    ULONG MultiThreadProcessorSet;
    struct _KPRCB *MultiThreadSetMaster;
    ULONG SecondaryColorMask;
    LONG Sleeping;
    ULONG CcFastReadNoWait;
    ULONG CcFastReadWait;
    ULONG CcFastReadNotPossible;
    ULONG CcCopyReadNoWait;
    ULONG CcCopyReadWait;
    ULONG CcCopyReadNoWaitMiss;
    ULONG KeAlignmentFixupCount;
    ULONG KeContextSwitches;
    ULONG KeDcacheFlushCount;
    ULONG KeExceptionDispatchCount;
    ULONG KeFirstLevelTbFills;
    ULONG KeFloatingEmulationCount;
    ULONG KeIcacheFlushCount;
    ULONG KeSecondLevelTbFills;
    ULONG KeSystemCalls;
    volatile ULONG IoReadOperationCount;
    volatile ULONG IoWriteOperationCount;
    volatile ULONG IoOtherOperationCount;
    LARGE_INTEGER IoReadTransferCount;
    LARGE_INTEGER IoWriteTransferCount;
    LARGE_INTEGER IoOtherTransferCount;
    ULONG SpareCounter1[8];
    PP_LOOKASIDE_LIST PPLookasideList[16];
    PP_LOOKASIDE_LIST PPNPagedLookasideList[NUMBER_POOL_LOOKASIDE_LISTS];
    PP_LOOKASIDE_LIST PPPagedLookasideList[NUMBER_POOL_LOOKASIDE_LISTS];
    volatile ULONG PacketBarrier;
    volatile ULONG ReverseStall;
    PVOID IpiFrame;
    volatile PVOID CurrentPacket[3];
    volatile ULONG TargetSet;
    volatile PKIPI_WORKER WorkerRoutine;
    volatile ULONG IpiFrozen;
    volatile ULONG RequestSummary;
    volatile struct _KPRCB *SignalDone;
    struct _KDPC_DATA DpcData[2];
    PVOID DpcStack;
    ULONG MaximumDpcQueueDepth;
    ULONG DpcRequestRate;
    ULONG MinimumDpcRate;
    volatile UCHAR DpcInterruptRequested;
    volatile UCHAR DpcThreadRequested;
    volatile UCHAR DpcRoutineActive;
    volatile UCHAR DpcThreadActive;
    ULONG PrcbLock;
    ULONG DpcLastCount;
    volatile ULONG TimerHand;
    volatile ULONG TimerRequest;
    PVOID DpcThread;
    KEVENT DpcEvent;
    UCHAR ThreadDpcEnable;
    volatile BOOLEAN QuantumEnd;
    UCHAR PrcbPad50;
    volatile UCHAR IdleSchedule;
    LONG DpcSetEventRequest;
    LONG TickOffset;
    KDPC CallDpc;
    LIST_ENTRY WaitListHead;
    ULONG ReadySummary;
    ULONG QueueIndex;
    LIST_ENTRY DispatcherReadyListHead[32];
    SINGLE_LIST_ENTRY DeferredReadyListHead;
    PVOID ChainedInterruptList;
    LONG LookasideIrpFloat;
    volatile LONG MmPageFaultCount;
    volatile LONG MmCopyOnWriteCount;
    volatile LONG MmTransitionCount;
    volatile LONG MmCacheTransitionCount;
    volatile LONG MmDemandZeroCount;
    volatile LONG MmPageReadCount;
    volatile LONG MmPageReadIoCount;
    volatile LONG MmCacheReadCount;
    volatile LONG MmCacheIoCount;
    volatile LONG MmDirtyPagesWriteCount;
    volatile LONG MmDirtyWriteIoCount;
    volatile LONG MmMappedPagesWriteCount;
    volatile LONG MmMappedWriteIoCount;
    CHAR VendorString[13];
    UCHAR Spare2[3];
    ULONG MHz;
    ULONG FeatureBits;
    volatile LARGE_INTEGER IsrTime;
    PROCESSOR_POWER_STATE PowerState;
    ULONGLONG StartCycles;
    ULONGLONG CycleTime;
} KPRCB, *PKPRCB;

//
// Processor Control Region: the public KPCR (xdk/sh4/ke.h) followed by the
// PRCB. Keep the leading members identical to KPCR.
//
typedef struct _KIPCR
{
    ULONG IrqlSrImask;
    KIRQL CurrentIrql;
    UCHAR SecondLevelCacheAssociativity;
    USHORT InterruptPad;
    union
    {
        USHORT SoftwareInterruptPending;
        struct
        {
            UCHAR ApcInterrupt;
            UCHAR DispatchInterrupt;
        };
    };
    USHORT MajorVersion;
    USHORT MinorVersion;
    struct _KPCR *Self;
    struct _KPRCB *CurrentPrcb;
    PKSPIN_LOCK_QUEUE LockArray;
    NT_TIB NtTib;
    ULONG StallScaleFactor;
    ULONG SecondLevelCacheSize;
    ULONG KernelReserved[16];
    ULONG HalReserved[32];
    PVOID KdVersionBlock;
    ULONG InitialKernelStack;   // Stack used for traps from user mode
    PKSH4_INTERRUPT_ROUTINE InterruptRoutine[SH4_MAXIMUM_VECTOR];
    KPRCB PrcbData;
} KIPCR, *PKIPCR;

C_ASSERT(FIELD_OFFSET(KIPCR, IrqlSrImask) == 0);
C_ASSERT(FIELD_OFFSET(KIPCR, CurrentIrql) == FIELD_OFFSET(KPCR, CurrentIrql));
C_ASSERT(FIELD_OFFSET(KIPCR, CurrentPrcb) == FIELD_OFFSET(KPCR, CurrentPrcb));
C_ASSERT(FIELD_OFFSET(KIPCR, KdVersionBlock) == FIELD_OFFSET(KPCR, KdVersionBlock));
C_ASSERT(sizeof(KIPCR) <= PAGE_SIZE);

//
// Macro to get current KPRCB
//
FORCEINLINE
struct _KPRCB *
KeGetCurrentPrcb(VOID)
{
    return KeGetPcr()->CurrentPrcb;
}

//
// Just read it from the PCR
//
#define KeGetCurrentIrql()             KeGetPcr()->CurrentIrql
#define _KeGetCurrentThread()          KeGetCurrentPrcb()->CurrentThread
#define _KeIsExecutingDpc()            (KeGetCurrentPrcb()->DpcRoutineActive != 0)

#endif /* !NTOS_MODE_USER */

#ifdef __cplusplus
}; // extern "C"
#endif

#endif /* _SH4_KETYPES_H */
