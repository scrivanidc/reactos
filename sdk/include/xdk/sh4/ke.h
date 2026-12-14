$if (_WDMDDK_)
/** Kernel definitions for SH-4 (Sega Dreamcast) **/
/* See PORTING-SH4.md for the design behind these values. */

/* Interrupt request levels: SR.IMASK is the hardware IRQL. Levels 3-15 map
   1:1 to IMASK; PASSIVE, APC and DISPATCH run with IMASK 0. */
#define PASSIVE_LEVEL           0
#define LOW_LEVEL               0
#define APC_LEVEL               1
#define DISPATCH_LEVEL          2
#define CLOCK_LEVEL             13
#define IPI_LEVEL               14
#define DRS_LEVEL               14
#define POWER_LEVEL             14
#define PROFILE_LEVEL           15
#define HIGH_LEVEL              15

/* The PCR and the kernel view of the shared user data live in unmapped,
   cached P1 memory (uniprocessor). The shared data page has the same cache
   color (address bits 12-13) as its user mapping at 0x7FFE0000. */
#define KIP0PCRADDRESS          0x8C00F000
#define KI_USER_SHARED_DATA     0x8C00C000
#define SharedUserData          ((KUSER_SHARED_DATA * const)KI_USER_SHARED_DATA)

#define PAGE_SIZE               0x1000
#define PAGE_SHIFT              12L

typedef struct _KFLOATING_SAVE
{
    ULONG Reserved;
} KFLOATING_SAVE, *PKFLOATING_SAVE;

extern NTKERNELAPI volatile KSYSTEM_TIME KeTickCount;

/* The SH-4 has no pause hint; uniprocessor, so a compiler barrier suffices */
FORCEINLINE
VOID
YieldProcessor(
    VOID)
{
    _ReadWriteBarrier();
}

#define MemoryBarrier()         _ReadWriteBarrier()
#define PreFetchCacheLine(l,a)  __sh4_pref((const void *) (a))
#define PrefetchForWrite(p)     __sh4_pref((const void *) (p))
#define ReadForWriteAccess(p)   (*(p))

FORCEINLINE
VOID
KeMemoryBarrier(
    VOID)
{
    _ReadWriteBarrier();
}

#define KeMemoryBarrierWithoutFence() _ReadWriteBarrier()

_IRQL_requires_max_(HIGH_LEVEL)
_IRQL_saves_
NTHALAPI
KIRQL
NTAPI
KeGetCurrentIrql(
    VOID);

_IRQL_requires_max_(HIGH_LEVEL)
NTHALAPI
VOID
FASTCALL
KfLowerIrql(
    _In_ _IRQL_restores_ _Notliteral_ KIRQL NewIrql);
#define KeLowerIrql(a) KfLowerIrql(a)

_IRQL_requires_max_(HIGH_LEVEL)
_IRQL_raises_(NewIrql)
_IRQL_saves_
NTHALAPI
KIRQL
FASTCALL
KfRaiseIrql(
    _In_ KIRQL NewIrql);
#define KeRaiseIrql(a,b) *(b) = KfRaiseIrql(a)

_IRQL_requires_max_(DISPATCH_LEVEL)
_IRQL_saves_
_IRQL_raises_(DISPATCH_LEVEL)
NTHALAPI
KIRQL
NTAPI
KeRaiseIrqlToDpcLevel(VOID);

NTHALAPI
KIRQL
NTAPI
KeRaiseIrqlToSynchLevel(VOID);

_Requires_lock_not_held_(*SpinLock)
_Acquires_lock_(*SpinLock)
_IRQL_requires_max_(DISPATCH_LEVEL)
_IRQL_saves_
_IRQL_raises_(DISPATCH_LEVEL)
NTHALAPI
KIRQL
FASTCALL
KfAcquireSpinLock(
  _Inout_ PKSPIN_LOCK SpinLock);
#define KeAcquireSpinLock(a,b) *(b) = KfAcquireSpinLock(a)

_Requires_lock_held_(*SpinLock)
_Releases_lock_(*SpinLock)
_IRQL_requires_(DISPATCH_LEVEL)
NTHALAPI
VOID
FASTCALL
KfReleaseSpinLock(
  _Inout_ PKSPIN_LOCK SpinLock,
  _In_ _IRQL_restores_ KIRQL NewIrql);
#define KeReleaseSpinLock(a,b) KfReleaseSpinLock(a,b)

_Requires_lock_not_held_(*SpinLock)
_Acquires_lock_(*SpinLock)
_IRQL_requires_min_(DISPATCH_LEVEL)
NTKERNELAPI
VOID
FASTCALL
KefAcquireSpinLockAtDpcLevel(
  _Inout_ PKSPIN_LOCK SpinLock);
#define KeAcquireSpinLockAtDpcLevel(SpinLock) KefAcquireSpinLockAtDpcLevel(SpinLock)

_Requires_lock_held_(*SpinLock)
_Releases_lock_(*SpinLock)
_IRQL_requires_min_(DISPATCH_LEVEL)
NTKERNELAPI
VOID
FASTCALL
KefReleaseSpinLockFromDpcLevel(
  _Inout_ PKSPIN_LOCK SpinLock);
#define KeReleaseSpinLockFromDpcLevel(SpinLock) KefReleaseSpinLockFromDpcLevel(SpinLock)

NTSYSAPI
PKTHREAD
NTAPI
KeGetCurrentThread(VOID);

/* Kernel-mode floating point use is not supported yet: the FPU state of
   user threads is switched lazily through SR.FD. */
_Always_(_Post_satisfies_(return<=0))
_Must_inspect_result_
_IRQL_requires_max_(DISPATCH_LEVEL)
_Kernel_float_saved_
_At_(*FloatSave, _Kernel_requires_resource_not_held_(FloatState) _Kernel_acquires_resource_(FloatState))
FORCEINLINE
NTSTATUS
KeSaveFloatingPointState(
    _Out_ PKFLOATING_SAVE FloatSave)
{
    UNREFERENCED_PARAMETER(FloatSave);
    return STATUS_SUCCESS;
}

_Success_(1)
_Kernel_float_restored_
_At_(*FloatSave, _Kernel_requires_resource_held_(FloatState) _Kernel_releases_resource_(FloatState))
FORCEINLINE
NTSTATUS
KeRestoreFloatingPointState(
    _In_ PKFLOATING_SAVE FloatSave)
{
    UNREFERENCED_PARAMETER(FloatSave);
    return STATUS_SUCCESS;
}

/* DMA on the Dreamcast is not cache coherent: this writes back or
   invalidates the operand cache lines of the buffer */
VOID
KeFlushIoBuffers(
    _In_ PMDL Mdl,
    _In_ BOOLEAN ReadOperation,
    _In_ BOOLEAN DmaOperation);

#define DbgRaiseAssertionFailure() __debugbreak()

FORCEINLINE
VOID
_KeQueryTickCount(
  OUT PLARGE_INTEGER CurrentCount)
{
  for (;;) {
#ifdef NONAMELESSUNION
    CurrentCount->s.HighPart = KeTickCount.High1Time;
    CurrentCount->s.LowPart = KeTickCount.LowPart;
    if (CurrentCount->s.HighPart == KeTickCount.High2Time) break;
#else
    CurrentCount->HighPart = KeTickCount.High1Time;
    CurrentCount->LowPart = KeTickCount.LowPart;
    if (CurrentCount->HighPart == KeTickCount.High2Time) break;
#endif
    YieldProcessor();
  }
}
#define KeQueryTickCount(CurrentCount) _KeQueryTickCount(CurrentCount)

$endif (_WDMDDK_)
$if (_NTDDK_)

#define PAUSE_PROCESSOR YieldProcessor();

#define KERNEL_STACK_SIZE         0x3000
/* GUI threads: 16 KB. SH-4 kernel stacks are physically contiguous and
   committed in full, and 16 MB of RAM rarely has a longer free run: where
   x86 grows the stack before a user-mode callback, SH-4 runs the callback
   on a new stack of this size (KeUserModeCallback, ke/sh4/usercall.c) */
#define KERNEL_LARGE_STACK_SIZE   0x4000
#define KERNEL_LARGE_STACK_COMMIT KERNEL_STACK_SIZE

#define KERNEL_MCA_EXCEPTION_STACK_SIZE 0x2000

#define EXCEPTION_READ_FAULT    0
#define EXCEPTION_WRITE_FAULT   1
#define EXCEPTION_EXECUTE_FAULT 8

/* The following flags control the contents of the CONTEXT structure.
   The layout is modeled on the Windows CE SHx CONTEXT. */
#define CONTEXT_SH4             0x000000C0L
#define CONTEXT_CONTROL         (CONTEXT_SH4 | 0x00000001L)
#define CONTEXT_INTEGER         (CONTEXT_SH4 | 0x00000002L)
#define CONTEXT_FLOATING_POINT  (CONTEXT_SH4 | 0x00000004L)
#define CONTEXT_DEBUG_REGISTERS (CONTEXT_SH4 | 0x00000008L)
#define CONTEXT_FULL            (CONTEXT_CONTROL | CONTEXT_INTEGER | CONTEXT_FLOATING_POINT)

typedef struct _CONTEXT
{
    ULONG ContextFlags;

    /* CONTEXT_INTEGER */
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
    ULONG MACH;
    ULONG MACL;
    ULONG GBR;

    /* CONTEXT_CONTROL */
    ULONG R14;      /* Frame pointer */
    ULONG R15;      /* Stack pointer */
    ULONG PR;       /* Procedure (return address) register */
    ULONG Fir;      /* Program counter */
    ULONG Psr;      /* Status register */

    /* CONTEXT_FLOATING_POINT */
    ULONG Fpscr;
    ULONG Fpul;
    ULONG FRegs[16];
    ULONG xFRegs[16];

    /* CONTEXT_DEBUG_REGISTERS (user break controller channels A and B) */
    ULONG BarA;
    ULONG BasrA;
    ULONG BamrA;
    ULONG BbrA;
    ULONG BarB;
    ULONG BasrB;
    ULONG BamrB;
    ULONG BbrB;
    ULONG BdrB;
    ULONG BdmrB;
    ULONG Brcr;
} CONTEXT;

#define PCR_MINOR_VERSION 1
#define PCR_MAJOR_VERSION 1

typedef struct _KPCR
{
    /* SR.IMASK bits (SR[7:4]) matching CurrentIrql. Must stay the first
       field: _enable() in intrin_sh4.h reads it at KIP0PCRADDRESS. */
    ULONG IrqlSrImask;
    KIRQL CurrentIrql;
    UCHAR SecondLevelCacheAssociativity;
    USHORT InterruptPad;
    _ANONYMOUS_UNION union
    {
        USHORT SoftwareInterruptPending; // Software Interrupt Pending Flag
        struct
        {
            UCHAR ApcInterrupt;          // 0x01 if APC int pending
            UCHAR DispatchInterrupt;     // 0x01 if dispatch int pending
        };
    };
    USHORT MajorVersion;
    USHORT MinorVersion;
    struct _KPCR *Self;
    struct _KPRCB *CurrentPrcb;
    PKSPIN_LOCK_QUEUE LockArray;
    NT_TIB NtTib;                       // Kernel-mode exception list
    ULONG StallScaleFactor;
    ULONG SecondLevelCacheSize;
    ULONG KernelReserved[16];
    ULONG HalReserved[32];
    PVOID KdVersionBlock;
} KPCR, *PKPCR;

FORCEINLINE
PKPCR
KeGetPcr(VOID)
{
    return (PKPCR)KIP0PCRADDRESS;
}

#if (NTDDI_VERSION < NTDDI_WIN7) || !defined(NT_PROCESSOR_GROUPS)
FORCEINLINE
ULONG
KeGetCurrentProcessorNumber(VOID)
{
    /* The Dreamcast has a single processor */
    return 0;
}
#endif /* (NTDDI_VERSION < NTDDI_WIN7) || !defined(NT_PROCESSOR_GROUPS) */

$endif (_NTDDK_)
