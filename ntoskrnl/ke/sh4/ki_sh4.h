/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Private definitions of ke/sh4
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

#pragma once

/*
 * Context switch frame, built by KiSwapContext (ctxswitch.S) at the top of
 * the outgoing thread's stack; Thread->KernelStack points to it while the
 * thread is switched out. It holds the registers the Renesas ABI preserves
 * across calls (R8-R14, MACH, MACL) and the return address.
 */
typedef struct _KSWITCHFRAME
{
    PVOID ExceptionList;
    ULONG ApcBypassDisable;
    ULONG R8;
    ULONG R9;
    ULONG R10;
    ULONG R11;
    ULONG R12;
    ULONG R13;
    ULONG R14;
    ULONG Mach;
    ULONG Macl;
    ULONG Pr;
    KSH4_FPU_STATE KernelFpu;   /* FPU registers of kernel code that uses
                                   them (KTHREAD.NpxState, see exp.c) */
} KSWITCHFRAME, *PKSWITCHFRAME;

/* Offsets used by ctxswitch.S */
C_ASSERT(sizeof(KSWITCHFRAME) == 0xB8);
C_ASSERT(FIELD_OFFSET(KSWITCHFRAME, R8) == 0x08);
C_ASSERT(FIELD_OFFSET(KSWITCHFRAME, Pr) == 0x2C);
C_ASSERT(FIELD_OFFSET(KSWITCHFRAME, KernelFpu) == 0x30);

/*
 * User-mode callback (KeUserModeCallback, usercall.c): KiSh4CallUserMode
 * (ctxswitch.S) saves the preserved registers in a callout frame on the
 * kernel stack; the callback runs in user mode with the thread's initial
 * stack moved below that frame (FPU save area and trap frame included), so
 * its own system calls stack up below. NtCallbackReturn restores the thread
 * and resumes KiSh4CallUserMode's caller through KiSh4CallbackResume.
 * KTHREAD.CallbackStack points to the frame of the innermost callback.
 */
typedef struct _KSH4_CALLOUT_FRAME
{
    ULONG R8;                       /* Saved and restored by ctxswitch.S */
    ULONG R9;
    ULONG R10;
    ULONG R11;
    ULONG R12;
    ULONG R13;
    ULONG R14;
    ULONG Mach;
    ULONG Macl;
    ULONG Pr;
    PVOID *OutputBuffer;            /* Where NtCallbackReturn reports */
    PULONG OutputLength;
    ULONG_PTR InitialStack;         /* Thread state to restore */
    PKTRAP_FRAME TrapFrame;
    PVOID CallbackStack;
    PVOID ExceptionList;
    KPROCESSOR_MODE PreviousMode;
    BOOLEAN KernelFpuActive;
    USHORT Reserved0;
    ULONG_PTR StackBase;            /* The caller's stack, when the callback
                                       runs on a new one; else 0 */
    KSH4_FPU_STATE KernelFpu;       /* FPU registers of the kernel caller */
} KSH4_CALLOUT_FRAME, *PKSH4_CALLOUT_FRAME;

C_ASSERT(FIELD_OFFSET(KSH4_CALLOUT_FRAME, Pr) == 0x24);
C_ASSERT(FIELD_OFFSET(KSH4_CALLOUT_FRAME, KernelFpu) == 0x48);
C_ASSERT(sizeof(KSH4_CALLOUT_FRAME) == 0xD0);

/* Room KiSh4CallUserMode leaves below the frame for the callback's FPU save
   area and trap frame, which its C code must not overlap */
C_ASSERT(sizeof(KSH4_FPU_STATE) + sizeof(KTRAP_FRAME) + 8 <= 0x108);

typedef struct _KSH4_CALLBACK_INFO
{
    ULONG RoutineIndex;
    PVOID Argument;                 /* The copy on the user stack */
    ULONG ArgumentLength;
    ULONG_PTR UserStack;
    PVOID *Result;
    PULONG ResultLength;
    PVOID NewStack;                 /* Stack base to run the callback on */
} KSH4_CALLBACK_INFO, *PKSH4_CALLBACK_INFO;

NTSTATUS NTAPI KiSh4CallUserMode(_In_ PKSH4_CALLBACK_INFO Info);
DECLSPEC_NORETURN VOID NTAPI KiSh4CallbackResume(_In_ PKSH4_CALLOUT_FRAME Frame, _In_ NTSTATUS Status);

/* KTHREAD.NpxState: kernel code of the thread (win32k) owns the FPU
   registers. Cleared when the thread returns to user mode. */
#define KI_SH4_KERNEL_FPU_ACTIVE    1

VOID NTAPI KiSh4SaveFpuState(_Out_ PKSH4_FPU_STATE State);
VOID NTAPI KiSh4LoadFpuState(_In_ PKSH4_FPU_STATE State);
VOID NTAPI KiSh4ReleaseFpuOwner(VOID);

/* Arguments of KiThreadStartup, right above its switch frame */
typedef struct _KSTART_FRAME
{
    PKSYSTEM_ROUTINE SystemRoutine;
    PKSTART_ROUTINE StartRoutine;
    PVOID StartContext;
    ULONG UserThread;
} KSTART_FRAME, *PKSTART_FRAME;

/* Initial stack of a thread that will run in user mode. The trap frame and
   the FPU save area end at InitialStack, where KeGetTrapFrame and
   KeGetFpuState expect them. */
typedef struct _KUINIT_FRAME
{
    KSWITCHFRAME CtxSwitchFrame;
    KSTART_FRAME StartFrame;
    KTRAP_FRAME TrapFrame;
    KSH4_FPU_STATE FpuState;
} KUINIT_FRAME, *PKUINIT_FRAME;

/* Initial stack of a system thread */
typedef struct _KKINIT_FRAME
{
    KSWITCHFRAME CtxSwitchFrame;
    KSTART_FRAME StartFrame;
    KSH4_FPU_STATE FpuState;
} KKINIT_FRAME, *PKKINIT_FRAME;

C_ASSERT((sizeof(KUINIT_FRAME) & 7) == 0);
C_ASSERT((sizeof(KKINIT_FRAME) & 7) == 0);

/*
 * Space boot.S leaves free at the top of the boot stack: KeInitializeThread
 * builds the idle thread's initial frame there while the boot code still
 * runs on that stack.
 */
#define KI_SH4_BOOT_STACK_RESERVE   0x200
C_ASSERT(sizeof(KUINIT_FRAME) <= KI_SH4_BOOT_STACK_RESERVE);

/* User-mode status register: privileged bits clear, FPU disabled until the
   thread first uses it (lazy FPU switching), interrupts enabled */
#define KI_SH4_SR_USER_INITIAL      SH4_SR_FD

/* FPSCR of a new thread: round to nearest, denormals flushed to zero,
   single precision transfers */
#define KI_SH4_FPSCR_INITIAL        0x00040000

/* boot.S */
DECLSPEC_NORETURN
VOID
NTAPI
KiSystemStartup(
    _In_ PLOADER_PARAMETER_BLOCK LoaderBlock);

/* kiinit.c */
DECLSPEC_NORETURN
VOID
NTAPI
KiInitializeSystem(
    _In_ PLOADER_PARAMETER_BLOCK LoaderBlock);

VOID
NTAPI
KiSh4EarlyPrint(
    _In_z_ PCSTR String);

/* trap.S */
extern ULONG KiSh4VectorBase[];

DECLSPEC_NORETURN
VOID
KiSh4ExitTrapFrame(
    _In_ PKTRAP_FRAME TrapFrame);

/* exp.c */
VOID
NTAPI
KiSh4FlushFpuState(
    _In_ PKTHREAD Thread);

/* trapc.c */
typedef struct _KI_SH4_FAULT_RECORD
{
    ULONG Address;
    ULONG EventCode;
    ULONG Pc;
    ULONG Pr;       /* Return address: the caller, for a call through NULL */
    ULONG Pde;      /* Page directory entry in memory at fault time */
    ULONG Pte;      /* Page table entry, 0xFFFFFFFF if the PDE is invalid */
} KI_SH4_FAULT_RECORD, *PKI_SH4_FAULT_RECORD;

#define KI_SH4_FAULT_RECORDS 4
extern KI_SH4_FAULT_RECORD KiSh4FaultRecords[KI_SH4_FAULT_RECORDS];
extern ULONG KiSh4FaultRecordIndex;

/* The last data address error (align.c), for the bug check report */
typedef struct _KI_SH4_ADDRESS_ERROR
{
    ULONG EventCode;
    ULONG Pc;           /* Of the faulting instruction (in a delay slot: +2) */
    ULONG Address;      /* TEA */
    ULONG Ssr;
    USHORT Instruction;
    BOOLEAN Emulated;
} KI_SH4_ADDRESS_ERROR;

extern KI_SH4_ADDRESS_ERROR KiSh4LastAddressError;

VOID
NTAPI
KiSh4ExceptionDispatch(
    _Inout_ PKTRAP_FRAME TrapFrame);

VOID
NTAPI
KiSh4InterruptDispatch(
    _Inout_ PKTRAP_FRAME TrapFrame);

/* ctxswitch.S */
VOID
FASTCALL
KiSwitchThreads(
    _In_ PKTHREAD OldThread,
    _In_ PVOID NewKernelStack);

VOID
FASTCALL
KiRetireDpcListInDpcStack(
    _In_ PKPRCB Prcb,
    _In_ PVOID DpcStack);

/* thrdini.c */
VOID
NTAPI
KiThreadStartup(VOID);

/* exp.c */
VOID
NTAPI
KiSh4DispatchException(
    _In_ PKTRAP_FRAME TrapFrame,
    _In_ NTSTATUS Code,
    _In_ ULONG Flags,
    _In_ ULONG_PTR Address,
    _In_ ULONG ParameterCount,
    _In_ ULONG_PTR Parameter1,
    _In_ ULONG_PTR Parameter2,
    _In_ ULONG_PTR Parameter3);

/* align.c */
BOOLEAN
NTAPI
KiSh4FixAlignment(
    _Inout_ PKTRAP_FRAME TrapFrame);

/* sehtest.c */
VOID
NTAPI
KiSh4SehSelfTest(VOID);

/* usercall.c */
VOID
NTAPI
KiSh4CheckUserFpuEnable(
    _Inout_ PKTRAP_FRAME TrapFrame);

VOID
NTAPI
KiSh4PrepareUserReturn(
    _Inout_ PKTRAP_FRAME TrapFrame);
