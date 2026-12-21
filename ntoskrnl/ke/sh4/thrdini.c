/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Thread context creation, context switching and the idle loop
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Follows ke/i386/thrdini.c: KiSwapContext (ctxswitch.S) saves the
 * preserved registers in a switch frame and calls KiSwapContextEntry, which
 * switches stacks through KiSwitchThreads; KiSwapContextExit runs on the
 * new thread's stack. The FPU is switched lazily (SR.FD), so nothing here
 * touches it.
 */

#include <ntoskrnl.h>
#include "ki_sh4.h"

#define NDEBUG
#include <debug.h>

/* FUNCTIONS *****************************************************************/

/*
 * Diagnostic: name the threads that create threads while holding FPU state,
 * the ones KiInitializeContextThread used to wipe out (a few reports).
 */
static
VOID
KiSh4ReportCreatorFpu(VOID)
{
    static LONG Reports;
    PKTHREAD Creator = KeGetCurrentThread();
    PKSH4_FPU_STATE FpuState;
    ULONG i;

    if (!Creator->Teb || Reports >= 16)
        return;

    KiSh4FlushFpuState(Creator);
    FpuState = KeGetFpuState(Creator);
    for (i = 0; i < 16; i++)
    {
        if (FpuState->FRegs[i])
            break;
    }
    if (i == 16)
        return;

    Reports++;
    DbgPrint("Ke: %.16s thread %p creates a thread with FPU state in use "
             "(FPSCR %08lx, fr12-fr15 %08lx %08lx %08lx %08lx): kept\n",
             ((PEPROCESS)Creator->ApcState.Process)->ImageFileName, Creator,
             FpuState->Fpscr, FpuState->FRegs[12], FpuState->FRegs[13],
             FpuState->FRegs[14], FpuState->FRegs[15]);
}

VOID
NTAPI
KiThreadStartup(VOID)
{
    PKUINIT_FRAME InitFrame;
    PKSTART_FRAME StartFrame;

    /* Thread->KernelStack still points to the initial frame */
    InitFrame = KeGetCurrentThread()->KernelStack;
    StartFrame = &InitFrame->StartFrame;

    /* Lower to APC level */
    KfLowerIrql(APC_LEVEL);

    /* Call the system routine */
    StartFrame->SystemRoutine(StartFrame->StartRoutine, StartFrame->StartContext);

    /* If we returned, we better be a user thread */
    if (!StartFrame->UserThread)
    {
        KeBugCheck(NO_USER_MODE_CONTEXT);
    }

    /* Exit to user mode through the initial trap frame */
    KiSh4PrepareUserReturn(&InitFrame->TrapFrame);
    KiExceptionExit(&InitFrame->TrapFrame, NULL);
}

VOID
NTAPI
KiInitializeContextThread(IN PKTHREAD Thread,
                          IN PKSYSTEM_ROUTINE SystemRoutine,
                          IN PKSTART_ROUTINE StartRoutine,
                          IN PVOID StartContext,
                          IN PCONTEXT ContextPointer)
{
    PKSH4_FPU_STATE FpuState;
    PKSTART_FRAME StartFrame;
    PKSWITCHFRAME CtxSwitchFrame;
    PKTRAP_FRAME TrapFrame;
    CONTEXT LocalContext;

    /* Check if this is a With-Context Thread */
    if (ContextPointer)
    {
        PKUINIT_FRAME InitFrame;

        InitFrame = (PKUINIT_FRAME)((ULONG_PTR)Thread->InitialStack -
                                    sizeof(KUINIT_FRAME));
        RtlZeroMemory(InitFrame, sizeof(KUINIT_FRAME));

        /* Copy over the context we got */
        RtlCopyMemory(&LocalContext, ContextPointer, sizeof(CONTEXT));

        /* Integer and control registers, sanitized for user mode. The
           status register starts with the FPU disabled: the thread does not
           own the FPU registers, and its first FPU instruction loads its
           own state (KiSh4FpuDisabledTrap). KeContextToTrapFrame keeps that
           bit; it used to be left clear, so new threads ran on the FPU
           registers of whichever thread owned them, each corrupting the
           other's (mciavi's player and the thread that created it).
           Not the FPU state either: KeContextToTrapFrame puts that in the
           save area of the current thread, which here is the creator, not
           the new thread (whose state is set up in its own frame below). */
        KiSh4ReportCreatorFpu();
        TrapFrame = &InitFrame->TrapFrame;
        TrapFrame->Ssr = KI_SH4_SR_USER_INITIAL;
        KeContextToTrapFrame(&LocalContext,
                             NULL,
                             TrapFrame,
                             (LocalContext.ContextFlags | CONTEXT_CONTROL) &
                             ~(CONTEXT_FLOATING_POINT & ~CONTEXT_SH4),
                             UserMode);

        /* GBR points to the TEB in user mode */
        TrapFrame->GBR = (ULONG)(ULONG_PTR)Thread->Teb;
        TrapFrame->PreviousMode = UserMode;
        TrapFrame->PreviousPreviousMode = UserMode;   /* KiExceptionExit */
        TrapFrame->ExceptionList = EXCEPTION_CHAIN_END;

        /* Initial FPU state, loaded the first time the thread uses it */
        FpuState = &InitFrame->FpuState;
        if ((LocalContext.ContextFlags & CONTEXT_FLOATING_POINT) == CONTEXT_FLOATING_POINT)
        {
            /* FRegs is register bank 0 whatever FPSCR.FR selects */
            FpuState->Fpscr = LocalContext.Fpscr;
            FpuState->Fpul = LocalContext.Fpul;
            RtlCopyMemory(FpuState->FRegs, LocalContext.FRegs, sizeof(FpuState->FRegs));
            RtlCopyMemory(FpuState->XFRegs, LocalContext.xFRegs, sizeof(FpuState->XFRegs));
        }
        else
        {
            FpuState->Fpscr = KI_SH4_FPSCR_INITIAL;
        }

        StartFrame = &InitFrame->StartFrame;
        CtxSwitchFrame = &InitFrame->CtxSwitchFrame;

        /* Tell the thread it will run in User Mode */
        Thread->PreviousMode = UserMode;
        StartFrame->UserThread = TRUE;
    }
    else
    {
        PKKINIT_FRAME InitFrame;

        InitFrame = (PKKINIT_FRAME)((ULONG_PTR)Thread->InitialStack -
                                    sizeof(KKINIT_FRAME));
        RtlZeroMemory(InitFrame, sizeof(KKINIT_FRAME));
        InitFrame->FpuState.Fpscr = KI_SH4_FPSCR_INITIAL;

        StartFrame = &InitFrame->StartFrame;
        CtxSwitchFrame = &InitFrame->CtxSwitchFrame;

        /* Tell the thread it will run in Kernel Mode */
        Thread->PreviousMode = KernelMode;
        StartFrame->UserThread = FALSE;
    }

    /* Now setup the remaining data for KiThreadStartup */
    StartFrame->StartContext = StartContext;
    StartFrame->StartRoutine = StartRoutine;
    StartFrame->SystemRoutine = SystemRoutine;

    /* And set up the Context Switch Frame */
    CtxSwitchFrame->Pr = (ULONG)(ULONG_PTR)KiThreadStartup;
    CtxSwitchFrame->ApcBypassDisable = TRUE;
    CtxSwitchFrame->ExceptionList = EXCEPTION_CHAIN_END;

    /* Save back the new value of the kernel stack. */
    Thread->KernelStack = (PVOID)CtxSwitchFrame;
}

DECLSPEC_NORETURN
VOID
KiIdleLoop(VOID)
{
    PKPRCB Prcb = KeGetCurrentPrcb();
    PKTHREAD OldThread, NewThread;

    /* Now loop forever */
    while (TRUE)
    {
        /* Start of the idle loop: let pending interrupts in, then mask them */
        _enable();
        YieldProcessor();
        YieldProcessor();
        _disable();

        /* Check for pending timers, pending DPCs, or pending ready threads */
        if ((Prcb->DpcData[0].DpcQueueDepth) ||
            (Prcb->TimerRequest) ||
            (Prcb->DeferredReadyListHead.Next))
        {
            /* Quiesce the DPC software interrupt */
            HalClearSoftwareInterrupt(DISPATCH_LEVEL);

            /* Handle it */
            KiRetireDpcList(Prcb);
        }

        /* Check if a new thread is scheduled for execution */
        if (Prcb->NextThread)
        {
            /* Enable interrupts */
            _enable();

            /* Capture current thread data */
            OldThread = Prcb->CurrentThread;
            NewThread = Prcb->NextThread;

            /* Set new thread data */
            Prcb->NextThread = NULL;
            Prcb->CurrentThread = NewThread;

            /* The thread is now running */
            NewThread->State = Running;

            /* Switch away from the idle thread */
            KiSwapContext(APC_LEVEL, OldThread);
        }
        else
        {
            /* Continue staying idle. Note the HAL returns with interrupts on */
            Prcb->PowerState.IdleFunction(&Prcb->PowerState);
        }
    }
}

/* Switch the address space: new page directory (TTB holds its uncached P2
   address for the TLB-miss handler) and a clean TLB (ASIDs are not used
   yet, every process runs with ASID 0) */
static
VOID
KiSh4SwitchAddressSpace(
    _In_ PKPROCESS NewProcess)
{
    KeSh4WriteControlRegister(SH4_REG_TTB,
                              SH4_P2(NewProcess->DirectoryTableBase[0]));
    KiSh4FlushTlb();
}

BOOLEAN
FASTCALL
KiSwapContextExit(IN PKTHREAD OldThread,
                  IN PKSWITCHFRAME SwitchFrame)
{
    PKIPCR Pcr = (PKIPCR)KeGetPcr();
    PKPROCESS OldProcess, NewProcess;
    PKTHREAD NewThread;

    /* We are on the new thread stack now */
    NewThread = Pcr->PrcbData.CurrentThread;

    /* Now we are the new thread. Check if it's in a new process */
    OldProcess = OldThread->ApcState.Process;
    NewProcess = NewThread->ApcState.Process;
    if (OldProcess != NewProcess)
    {
        KiSh4SwitchAddressSpace(NewProcess);
    }

    /* Kernel code of the new thread was using the FPU: give it back its
       registers (saving the user state they may hold since) */
    if (NewThread->NpxState == KI_SH4_KERNEL_FPU_ACTIVE)
    {
        KiSh4ReleaseFpuOwner();
        KiSh4LoadFpuState(&SwitchFrame->KernelFpu);
    }

    /* Traps from user mode build their frame right below the FPU save area */
    Pcr->InitialKernelStack = (ULONG)(ULONG_PTR)KeGetFpuState(NewThread);

    /* Kernel-mode NtCurrentTeb() reads the TEB from the PCR NT_TIB (GBR) */
    Pcr->NtTib.Self = (PNT_TIB)NewThread->Teb;

    /* Increase thread context switches */
    NewThread->ContextSwitches++;

    /* Load data from switch frame */
    Pcr->NtTib.ExceptionList = SwitchFrame->ExceptionList;

    /* DPCs shouldn't be active */
    if (Pcr->PrcbData.DpcRoutineActive)
    {
        /* Crash the machine */
        KeBugCheckEx(ATTEMPTED_SWITCH_FROM_DPC,
                     (ULONG_PTR)OldThread,
                     (ULONG_PTR)NewThread,
                     (ULONG_PTR)OldThread->InitialStack,
                     0);
    }

    /* Kernel APCs may be pending */
    if (NewThread->ApcState.KernelApcPending)
    {
        /* Are APCs enabled? */
        if (!NewThread->SpecialApcDisable)
        {
            /* Request APC delivery */
            if (SwitchFrame->ApcBypassDisable)
                HalRequestSoftwareInterrupt(APC_LEVEL);
            else
                return TRUE;
        }
    }

    /* Return stating that no kernel APCs are pending*/
    return FALSE;
}

VOID
FASTCALL
KiSwapContextEntry(IN PKSWITCHFRAME SwitchFrame,
                   IN PKTHREAD OldThread,
                   IN KIRQL WaitIrql)
{
    PKIPCR Pcr = (PKIPCR)KeGetPcr();
    PKTHREAD NewThread;

    /* Save APC bypass disable and the exception list */
    SwitchFrame->ApcBypassDisable = WaitIrql;
    SwitchFrame->ExceptionList = Pcr->NtTib.ExceptionList;

    /* The FPU registers of kernel code that uses them (see exp.c) */
    if (OldThread->NpxState == KI_SH4_KERNEL_FPU_ACTIVE)
        KiSh4SaveFpuState(&SwitchFrame->KernelFpu);

    /* Increase context switch count */
    Pcr->PrcbData.KeContextSwitches++;

    /* Get the new thread, set the old thread's kernel stack */
    NewThread = Pcr->PrcbData.CurrentThread;
    OldThread->KernelStack = SwitchFrame;

    /* Set swapbusy to false for the new thread */
    NewThread->SwapBusy = FALSE;

    /* Do the switch */
    KiSwitchThreads(OldThread, NewThread->KernelStack);
}

VOID
NTAPI
KiDispatchInterrupt(VOID)
{
    PKIPCR Pcr = (PKIPCR)KeGetPcr();
    PKPRCB Prcb = &Pcr->PrcbData;
    PVOID OldHandler;
    PKTHREAD NewThread, OldThread;

    /* Disable interrupts */
    _disable();

    /* Check for pending timers, pending DPCs, or pending ready threads */
    if ((Prcb->DpcData[0].DpcQueueDepth) ||
        (Prcb->TimerRequest) ||
        (Prcb->DeferredReadyListHead.Next))
    {
        /* Switch to safe execution context */
        OldHandler = Pcr->NtTib.ExceptionList;
        Pcr->NtTib.ExceptionList = EXCEPTION_CHAIN_END;

        /* Retire DPCs while under the DPC stack */
        KiRetireDpcListInDpcStack(Prcb, Prcb->DpcStack);

        /* Restore context */
        Pcr->NtTib.ExceptionList = OldHandler;
    }

    /* Re-enable interrupts */
    _enable();

    /* Check for quantum end */
    if (Prcb->QuantumEnd)
    {
        /* Handle quantum end */
        Prcb->QuantumEnd = FALSE;
        KiQuantumEnd();
    }
    else if (Prcb->NextThread)
    {
        /* Acquire the PRCB lock */
        KiAcquirePrcbLock(Prcb);

        /* Capture current thread data */
        OldThread = Prcb->CurrentThread;
        NewThread = Prcb->NextThread;

        /* Set new thread data */
        Prcb->NextThread = NULL;
        Prcb->CurrentThread = NewThread;

        /* The thread is now running */
        NewThread->State = Running;
        OldThread->WaitReason = WrDispatchInt;

        /* Make the old thread ready */
        KxQueueReadyThread(OldThread, Prcb);

        /* Swap to the new thread */
        KiSwapContext(APC_LEVEL, OldThread);
    }
}

/* mm/ARM3/miarm.h: the size of the large stacks Mm allocates */
extern ULONG MmLargeStackSize;

/*
 * Copy the current kernel stack to a new one and move the thread there
 * (PsConvertToGuiThread). KeSwitchKernelStack (ctxswitch.S) then moves the
 * stack pointer.
 */
PVOID
NTAPI
KiSwitchKernelStack(IN PVOID StackBase,
                    IN PVOID StackLimit)
{
    PKTHREAD Thread = KeGetCurrentThread();
    PKIPCR Pcr = (PKIPCR)KeGetPcr();
    PVOID OldStackBase = Thread->StackBase;
    SIZE_T StackSize;
    LONG_PTR Offset;
    BOOLEAN Enable;

    /* Copy the current stack contents to the new stack */
    StackSize = (ULONG_PTR)Thread->StackBase - Thread->StackLimit;
    ASSERT(StackSize <= (ULONG_PTR)StackBase - (ULONG_PTR)StackLimit);
    RtlCopyMemory((PUCHAR)StackBase - StackSize,
                  (PVOID)Thread->StackLimit,
                  StackSize);

    Offset = (PUCHAR)StackBase - (PUCHAR)OldStackBase;

    Enable = KeDisableInterrupts();

    /* Everything that points into the stack moves with it */
    if (Thread->TrapFrame)
        Thread->TrapFrame = (PKTRAP_FRAME)((PUCHAR)Thread->TrapFrame + Offset);
    Thread->InitialStack = (PUCHAR)Thread->InitialStack + Offset;
    Thread->StackBase = StackBase;
    /* The caller (PsConvertToGuiThread) gives the limit of the committed
       part, as large stacks grow on demand elsewhere (MmGrowKernelStack);
       SH-4 kernel stacks are physically contiguous and committed in full,
       so all of the large stack is usable (KeUserModeCallback checks it) */
    UNREFERENCED_PARAMETER(StackLimit);
    Thread->StackLimit = (ULONG_PTR)StackBase - MmLargeStackSize;
    Thread->LargeStack = TRUE;
    Pcr->InitialKernelStack += Offset;

    KeRestoreInterrupts(Enable);

    return OldStackBase;
}

VOID
NTAPI
KiSwapProcess(IN PKPROCESS NewProcess,
              IN PKPROCESS OldProcess)
{
    UNREFERENCED_PARAMETER(OldProcess);

    KiSh4SwitchAddressSpace(NewProcess);
}

/* EOF */
