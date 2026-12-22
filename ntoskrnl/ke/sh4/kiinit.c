/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Kernel initialization for SH-4
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Follows ke/arm/kiinit.c and ke/i386/kiinit.c: KiSystemStartup (boot.S)
 * -> KiInitializeSystem (PCR, MMU, HAL processor, debugger)
 * -> KiInitializeKernel (idle process and thread, ExpInitializeExecutive)
 * -> KiIdleLoop, from which the phase 1 initialization thread runs.
 */

#include <ntoskrnl.h>
#include "ki_sh4.h"

#define NDEBUG
#include <debug.h>

/* boot.S reads the kernel stack at this offset */
C_ASSERT(FIELD_OFFSET(LOADER_PARAMETER_BLOCK, KernelStack) == 0x18);

/* _enable() in intrin_sh4.h reads the IRQL mask at this address */
C_ASSERT(KIP0PCRADDRESS == __SH4_PCR_ADDRESS);

/* The boot stack must hold a normal kernel stack */
C_ASSERT(KI_SH4_BOOT_STACK_RESERVE < KERNEL_STACK_SIZE);

/* Bring-up milestones on the serial port and the early screen console */
#define KI_SH4_TRACE(Text) KiSh4EarlyPrint("[sh4] " Text "\n")

/* GLOBALS *******************************************************************/

static const CHAR KiSh4VendorString[] = "Hitachi SH4";

/* Process creation counter (Ki386PerfEnd in ps/process.c) */
ULONG ProcessCount;

/* Serial output before the kernel debugger is initialized */
static CPPORT KiSh4EarlyPort;
static BOOLEAN KiSh4EarlyPortReady;

/* Port of the boot SD card (u.Sh4.SdPort: 0 SCI, 1 SCIF), for dcsd */
ULONG KiSh4BootSdPort;

/* The boot disk as the loader named it (its MBR signature and the negated
   sum of its first sector), for dcg1: the G1 ATA disk that holds the
   system takes writes without Services\DcG1 WriteEnabled */
ULONG KiSh4BootDiskKnown;
ULONG KiSh4BootDiskSignature;
ULONG KiSh4BootDiskCheckSum;

/* FUNCTIONS *****************************************************************/

VOID
NTAPI
KiSh4EarlyPrint(
    _In_z_ PCSTR String)
{
    if (!KiSh4EarlyPortReady)
        return;

    while (*String)
    {
        if (*String == '\n')
            KdPortPutByteEx(&KiSh4EarlyPort, '\r');
        KdPortPutByteEx(&KiSh4EarlyPort, *String++);
    }
}

VOID
NTAPI
KiInitMachineDependent(VOID)
{
    /* No optional processor features to enable. Phase 1 at PASSIVE_LEVEL,
       before the built-in drivers start: check exception handling. */
    KiSh4SehSelfTest();
}

static
VOID
KiInitializePcr(
    _In_ PKIPCR Pcr,
    _In_ PKTHREAD IdleThread,
    _In_ PVOID DpcStack)
{
    PKPRCB Prcb = &Pcr->PrcbData;
    ULONG i;

    RtlZeroMemory(Pcr, sizeof(KIPCR));

    /* PCR */
    Pcr->Self = (PKPCR)Pcr;
    Pcr->CurrentPrcb = Prcb;
    Pcr->MajorVersion = PCR_MAJOR_VERSION;
    Pcr->MinorVersion = PCR_MINOR_VERSION;
    Pcr->LockArray = Prcb->LockQueue;
    Pcr->NtTib.ExceptionList = EXCEPTION_CHAIN_END;

    /* Start at PASSIVE_LEVEL with interrupts disabled (SR.IMASK stays 15,
       above the mask of the IRQL: the HAL keeps them disabled across IRQL
       changes), as on i386 where IF is clear until the idle loop */
    Pcr->CurrentIrql = PASSIVE_LEVEL;
    Pcr->IrqlSrImask = 0;
    Pcr->StallScaleFactor = INITIAL_STALL_COUNT;

    /* PRCB */
    Prcb->MajorVersion = PRCB_MAJOR_VERSION;
    Prcb->MinorVersion = PRCB_MINOR_VERSION;
    Prcb->BuildType = PRCB_BUILD_UNIPROCESSOR;
#if DBG
    Prcb->BuildType |= PRCB_BUILD_DEBUG;
#endif
    Prcb->Number = 0;
    Prcb->SetMember = 1;
    Prcb->CurrentThread = IdleThread;
    Prcb->NextThread = NULL;
    Prcb->IdleThread = IdleThread;
    Prcb->DpcStack = DpcStack;
    Prcb->CpuType = 4;
    Prcb->CpuID = 0;
    Prcb->MHz = 200;
    RtlCopyMemory(Prcb->VendorString, KiSh4VendorString, sizeof(KiSh4VendorString));

    for (i = 0; i < LockQueueMaximumLock; i++)
    {
        Prcb->LockQueue[i].Next = NULL;
        Prcb->LockQueue[i].Lock = NULL;
    }

    /* Set the PRCB for this processor */
    KiProcessorBlock[0] = Prcb;
}

VOID
NTAPI
KiInitializeKernel(IN PKPROCESS InitProcess,
                   IN PKTHREAD InitThread,
                   IN PVOID IdleStack,
                   IN PKPRCB Prcb,
                   IN CCHAR Number,
                   IN PLOADER_PARAMETER_BLOCK LoaderBlock)
{
    ULONG_PTR PageDirectory[2];
    PVOID DpcStack;
    KIRQL DummyIrql;

    /* Initialize the Power Management Support for this PRCB */
    KI_SH4_TRACE("K1 PoInitializePrcb");
    PoInitializePrcb(Prcb);

    /* The SH-4 cannot prevent execution from data pages */
    SharedUserData->NXSupportPolicy = NX_SUPPORT_POLICY_ALWAYSOFF;
    KeFeatureBits = 0;

    /* Save CPU state */
    KiSaveProcessorControlState(&Prcb->ProcessorState);

    /* Initialize spinlocks and DPC data */
    KiInitSpinLocks(Prcb, Number);

    /* Set Node Data */
    Prcb->ParentNode = KeNodeBlock[0];
    Prcb->ParentNode->ProcessorMask |= Prcb->SetMember;

    /* Set boot-level flags */
    KeProcessorArchitecture = PROCESSOR_ARCHITECTURE_SHX;
    KeProcessorLevel = 4;
    KeProcessorRevision = 0;

    /* Lower to APC_LEVEL. Every interrupt source is still masked at its
       controller (HalInitSystem phase 0 masks them, phase 1 starts the
       clock), so this does not let interrupts in yet. */
    KI_SH4_TRACE("K2 lower to APC");
    KeLowerIrql(APC_LEVEL);

    /* Initialize portable parts of the OS */
    KI_SH4_TRACE("K3 KiInitSystem");
    KiInitSystem();

    /* Initialize the Idle Process and the Process Listhead */
    InitializeListHead(&KiProcessListHead);
    PageDirectory[0] = LoaderBlock->u.Sh4.PageDirectory;
    PageDirectory[1] = 0;
    KeInitializeProcess(InitProcess,
                        0,
                        MAXULONG_PTR,
                        PageDirectory,
                        FALSE);
    InitProcess->QuantumReset = MAXCHAR;

    /* Setup the Idle Thread: its initial frame goes in the space boot.S
       left at the top of the boot stack */
    KI_SH4_TRACE("K4 idle thread");
    KeInitializeThread(InitProcess,
                       InitThread,
                       NULL,
                       NULL,
                       NULL,
                       NULL,
                       NULL,
                       IdleStack);
    InitThread->NextProcessor = Number;
    InitThread->Priority = HIGH_PRIORITY;
    InitThread->State = Running;
    InitThread->Affinity = 1 << Number;
    InitThread->WaitIrql = DISPATCH_LEVEL;
    InitProcess->ActiveProcessors |= 1 << Number;

    /* HACK for MmUpdatePageDir */
    ((PETHREAD)InitThread)->ThreadsProcess = (PEPROCESS)InitProcess;

    /* Set up the thread-related fields in the PRCB */
    Prcb->CurrentThread = InitThread;
    Prcb->NextThread = NULL;
    Prcb->IdleThread = InitThread;

    /* Initialize the Kernel Executive */
    KI_SH4_TRACE("K5 ExpInitializeExecutive");
    ExpInitializeExecutive(Number, LoaderBlock);

    /* Calculate the time reciprocal */
    KiTimeIncrementReciprocal =
        KiComputeReciprocal(KeMaximumIncrement,
                            &KiTimeIncrementShiftCount);

    /* Update DPC Values in case they got updated by the executive */
    Prcb->MaximumDpcQueueDepth = KiMaximumDpcQueueDepth;
    Prcb->MinimumDpcRate = KiMinimumDpcRate;
    Prcb->AdjustDpcThreshold = KiAdjustDpcThreshold;

    /* Allocate the DPC Stack (the boot loader's served until now) */
    DpcStack = MmCreateKernelStack(FALSE, 0);
    if (!DpcStack) KeBugCheckEx(NO_PAGES_AVAILABLE, 1, 0, 0, 0);
    Prcb->DpcStack = DpcStack;

    /* Raise to Dispatch */
    KeRaiseIrql(DISPATCH_LEVEL, &DummyIrql);

    /* Set the Idle Priority to 0. This will jump into Phase 1 */
    KeSetPriorityThread(InitThread, 0);

    /* If there's no thread scheduled, put this CPU in the Idle summary */
    KiAcquirePrcbLock(Prcb);
    if (!Prcb->NextThread) KiIdleSummary |= 1 << Number;
    KiReleasePrcbLock(Prcb);

    /* Raise back to HIGH_LEVEL and clear the PRCB for the loader block */
    KeRaiseIrql(HIGH_LEVEL, &DummyIrql);
    LoaderBlock->Prcb = 0;
}

DECLSPEC_NORETURN
VOID
NTAPI
KiInitializeSystem(
    _In_ PLOADER_PARAMETER_BLOCK LoaderBlock)
{
    PKIPCR Pcr = (PKIPCR)KeGetPcr();
    PKTHREAD InitialThread = (PKTHREAD)LoaderBlock->Thread;
    PKPROCESS InitialProcess = (PKPROCESS)LoaderBlock->Process;
    PKTHREAD Thread;

    /* Serial debug output first, so everything after it can be traced (it
       also goes to the boot stub's screen console, see kd/sh4/kdserial.c) */
    KeLoaderBlock = LoaderBlock;
    KiSh4BootSdPort = LoaderBlock->u.Sh4.SdPort;
    if (LoaderBlock->ArcDiskInformation &&
        !IsListEmpty(&LoaderBlock->ArcDiskInformation->DiskSignatureListHead))
    {
        PARC_DISK_SIGNATURE BootDisk =
            CONTAINING_RECORD(LoaderBlock->ArcDiskInformation->DiskSignatureListHead.Flink,
                              ARC_DISK_SIGNATURE, ListEntry);

        KiSh4BootDiskSignature = BootDisk->Signature;
        KiSh4BootDiskCheckSum = BootDisk->CheckSum;
        KiSh4BootDiskKnown = TRUE;
    }
    if (KiSh4BootSdPort == 0)
    {
        KiSh4EarlyPort.BaudRate = 0;    /* The default rate (kdserial.c) */
        KiSh4EarlyPortReady = KdPortInitializeEx(&KiSh4EarlyPort, 0);
    }
    /* Else the SD card owns the serial port's pins: no serial output */
    KiSh4EarlyPrint("\nntoskrnl: KiSystemStartup on SH-4\n");

    /* Take over the exception vectors (the boot ROM ones lived in what is
       now the PCR page) and disable the FPU in kernel mode: any stray
       floating point instruction now traps instead of corrupting the FPU
       state of a user thread */
    __sh4_write_vbr((ULONG_PTR)KiSh4VectorBase);
    __sh4_write_sr(__sh4_read_sr() | SH4_SR_FD);

    /* Address translation on. The loader built the page directory through
       the cache; the TLB-miss handler reads page tables uncached through P2
       (TTB holds the P2 address), so write them out first. The kernel keeps
       running from untranslated P1. */
    KiSh4FlushDcache();
    KiSh4EnableMmu((PVOID)SH4_P2(LoaderBlock->u.Sh4.PageDirectory));

    /* Save the loader block */
    KeLoaderBlock = LoaderBlock;

    /* Initialize the PCR and the PRCB of the boot processor. The loader's
       interrupt stack serves as DPC stack until the real one exists. */
    KiInitializePcr(Pcr, InitialThread, (PVOID)LoaderBlock->u.Sh4.InterruptStack);
    Pcr->InitialKernelStack = LoaderBlock->KernelStack - sizeof(KSH4_FPU_STATE);

    /* Kernel-mode GBR: the PCR NT_TIB (SEH chain, NtCurrentTeb) */
    __sh4_write_gbr((ULONG)(ULONG_PTR)&Pcr->NtTib);

    /* The shared user data page starts empty (times count from zero) */
    RtlZeroMemory((PVOID)KI_USER_SHARED_DATA, PAGE_SIZE);

    /* Make the initial thread part of the initial process */
    InitializeListHead(&InitialThread->ApcState.ApcListHead[KernelMode]);
    InitialThread->ApcState.Process = InitialProcess;

    /* Initialize the processor with the HAL */
    HalInitializeProcessor(0, LoaderBlock);

    /* Set active processors */
    KeActiveProcessors |= Pcr->PrcbData.SetMember;
    KeNumberProcessors++;

    /* Initialize the debugging system */
    KI_SH4_TRACE("S1 KdInitSystem");
    KdInitSystem(0, KeLoaderBlock);

    /* Check for break-in */
    KI_SH4_TRACE("S2 break-in poll");
    if (KdPollBreakIn()) DbgBreakPointWithStatus(DBG_STATUS_CONTROL_C);

    /* Raise to HIGH_LEVEL */
    KI_SH4_TRACE("S3 raise to HIGH");
    KfRaiseIrql(HIGH_LEVEL);

    /* Initialize the rest of the kernel now */
    KiInitializeKernel(InitialProcess,
                       InitialThread,
                       (PVOID)LoaderBlock->KernelStack,
                       &Pcr->PrcbData,
                       0,
                       KeLoaderBlock);

    /* Set the priority of this thread to 0 */
    Thread = KeGetCurrentThread();
    Thread->Priority = 0;

    /* Force interrupts enabled and lower IRQL back to DISPATCH_LEVEL */
    _enable();
    KfLowerIrql(DISPATCH_LEVEL);

    /* Set the right wait IRQL */
    Thread->WaitIrql = DISPATCH_LEVEL;

    /* Jump into the idle loop */
    KI_SH4_TRACE("S4 idle loop");
    KiIdleLoop();
}

/* EOF */
