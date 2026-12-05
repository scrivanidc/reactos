/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Kernel initialization for SH-4
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Follows the structure of ke/arm/kiinit.c (KiInitializeSystem ->
 * KiInitializePcr -> HAL). Phase 1b stops after the HAL and the boot video
 * driver are up; phase 2 continues with KiInitializeKernel.
 */

#include <ntoskrnl.h>
#include "ki_sh4.h"

#define NDEBUG
#include <debug.h>

/* boot.S reads the kernel stack at this offset */
C_ASSERT(FIELD_OFFSET(LOADER_PARAMETER_BLOCK, KernelStack) == 0x18);

/* _enable() in intrin_sh4.h reads the IRQL mask at this address */
C_ASSERT(KIP0PCRADDRESS == __SH4_PCR_ADDRESS);

static const CHAR KiSh4VendorString[] = "Hitachi SH4";

static
VOID
KiSh4SetIrql(
    _In_ PKIPCR Pcr,
    _In_ KIRQL NewIrql)
{
    ULONG Imask;

    /* PASSIVE, APC and DISPATCH run with IMASK 0; higher IRQLs map 1:1 */
    Imask = (NewIrql > DISPATCH_LEVEL) ? NewIrql : 0;

    Pcr->CurrentIrql = NewIrql;
    Pcr->IrqlSrImask = Imask << SH4_SR_IMASK_SHIFT;
    __sh4_write_sr((__sh4_read_sr() & ~SH4_SR_IMASK) | Pcr->IrqlSrImask);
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
    Pcr->CurrentIrql = HIGH_LEVEL;
    Pcr->IrqlSrImask = SH4_SR_IMASK;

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

    /* Serial debug output first, so everything after it can be traced */
    KiSh4SerialInitialize();
    KiSh4SerialPutString("\r\nntoskrnl: KiSystemStartup on SH-4\r\n");

    /* Take over the exception vectors (the boot ROM ones lived in what is
       now the PCR page) and disable the FPU in kernel mode: any stray
       floating point instruction now traps instead of corrupting the FPU
       state of a user thread */
    __sh4_write_vbr((ULONG_PTR)KiSh4VectorBase);
    __sh4_write_sr(__sh4_read_sr() | SH4_SR_FD);

    /* Address translation on: P0/U0 and P3 now go through the page tables
       of the loader's page directory (TTB), refilled by the TLB-miss
       vector; the kernel keeps running from untranslated P1 */
    KiSh4EnableMmu((PVOID)SH4_P1(LoaderBlock->u.Sh4.PageDirectory));

    KeLoaderBlock = LoaderBlock;

    /* Initialize the PCR and the PRCB of the boot processor */
    KiInitializePcr(Pcr, InitialThread, (PVOID)LoaderBlock->u.Sh4.InterruptStack);
    Pcr->SecondLevelCacheSize = 0;
    Pcr->InitialKernelStack = LoaderBlock->KernelStack;

    /* The shared user data page starts empty (times count from zero) */
    RtlZeroMemory((PVOID)KI_USER_SHARED_DATA, PAGE_SIZE);

    /* Make the initial thread part of the initial process */
    InitializeListHead(&InitialThread->ApcState.ApcListHead[KernelMode]);
    InitializeListHead(&InitialThread->ApcState.ApcListHead[UserMode]);
    InitialThread->ApcState.Process = InitialProcess;
    InitialProcess->DirectoryTableBase[0] = LoaderBlock->u.Sh4.PageDirectory;

    /* Bring up the HAL */
    HalInitializeProcessor(0, LoaderBlock);
    HalInitSystem(0, LoaderBlock);

    /* Every interrupt source is now masked at its controller: run at
       PASSIVE_LEVEL like the phase 1 initialization thread would */
    KiSh4SetIrql(Pcr, PASSIVE_LEVEL);

    /* The current bring-up stage ends here: show what works */
    KiSh4BringupReport(LoaderBlock);
}

/* EOF */
