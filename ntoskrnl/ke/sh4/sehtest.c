/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Boot-time self-test of structured exception handling
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Runs in phase 1 at PASSIVE_LEVEL (KiInitMachineDependent), before the
 * built-in drivers start, and checks the PSEH2 runtime (sdk/lib/pseh/sh4)
 * together with the kernel dispatcher and RtlUnwind:
 *
 *   1  ExRaiseStatus caught by an __except with a filter expression
 *   2  a __finally runs while an exception unwinds through it
 *   3  a kernel-mode page fault (access violation) is caught
 *   4  nested try blocks: the inner filter declines, the outer one catches
 *   5  locals changed inside the __try are seen in the __except block
 *
 * A failure bug checks with KMODE_EXCEPTION_NOT_HANDLED when nothing
 * catches; otherwise the result line lists the tests that passed.
 */

#include <ntoskrnl.h>
#include "ki_sh4.h"

#define NDEBUG
#include <debug.h>

#define KI_SEH_TEST_STATUS      ((NTSTATUS)0xE0534831)  /* "SH1" */
#define KI_SEH_TEST_ALL         0x1F

static volatile ULONG KiSh4SehFinallyCount;

static
DECLSPEC_NOINLINE
VOID
KiSh4SehRaise(
    _In_ NTSTATUS Status)
{
    ExRaiseStatus(Status);
}

static
DECLSPEC_NOINLINE
VOID
KiSh4SehRaiseThroughFinally(VOID)
{
    _SEH2_TRY
    {
        KiSh4SehRaise(KI_SEH_TEST_STATUS);
    }
    _SEH2_FINALLY
    {
        KiSh4SehFinallyCount++;
    }
    _SEH2_END;
}

static
DECLSPEC_NOINLINE
NTSTATUS
KiSh4SehNestedFilters(VOID)
{
    NTSTATUS Status = STATUS_SUCCESS;

    _SEH2_TRY
    {
        _SEH2_TRY
        {
            KiSh4SehRaise(STATUS_INVALID_PARAMETER);
        }
        _SEH2_EXCEPT((_SEH2_GetExceptionCode() == KI_SEH_TEST_STATUS) ?
                     EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH)
        {
            Status = STATUS_UNSUCCESSFUL;
        }
        _SEH2_END;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = _SEH2_GetExceptionCode();
    }
    _SEH2_END;

    return Status;
}

VOID
NTAPI
KiSh4SehSelfTest(VOID)
{
    volatile ULONG Progress = 0;
    NTSTATUS Status;
    ULONG Passed = 0;

    /* 1: raise and catch, with a filter that reads the exception code */
    DPRINT1("SEH self-test 1\n");
    Status = STATUS_SUCCESS;
    _SEH2_TRY
    {
        KiSh4SehRaise(KI_SEH_TEST_STATUS);
    }
    _SEH2_EXCEPT((_SEH2_GetExceptionCode() == KI_SEH_TEST_STATUS) ?
                 EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH)
    {
        Status = _SEH2_GetExceptionCode();
    }
    _SEH2_END;
    if (Status == KI_SEH_TEST_STATUS)
        Passed |= 0x01;

    /* 2: a __finally on the way */
    DPRINT1("SEH self-test 2 (%02lx)\n", Passed);
    KiSh4SehFinallyCount = 0;
    Status = STATUS_SUCCESS;
    _SEH2_TRY
    {
        KiSh4SehRaiseThroughFinally();
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = _SEH2_GetExceptionCode();
    }
    _SEH2_END;
    if ((Status == KI_SEH_TEST_STATUS) && (KiSh4SehFinallyCount == 1))
        Passed |= 0x02;

    /* 3: a page fault on an address nothing maps */
    DPRINT1("SEH self-test 3 (%02lx)\n", Passed);
    Status = STATUS_SUCCESS;
    _SEH2_TRY
    {
        (VOID)*(volatile ULONG *)0x10;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = _SEH2_GetExceptionCode();
    }
    _SEH2_END;
    if (Status == STATUS_ACCESS_VIOLATION)
        Passed |= 0x04;

    /* 4: the inner filter declines, the outer handler catches */
    DPRINT1("SEH self-test 4 (%02lx)\n", Passed);
    if (KiSh4SehNestedFilters() == STATUS_INVALID_PARAMETER)
        Passed |= 0x08;

    /* 5: the __except block sees what the __try block stored */
    DPRINT1("SEH self-test 5 (%02lx)\n", Passed);
    _SEH2_TRY
    {
        Progress = 1;
        KiSh4SehRaise(KI_SEH_TEST_STATUS);
        Progress = 2;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Progress += 10;
    }
    _SEH2_END;
    if (Progress == 11)
        Passed |= 0x10;

    DPRINT1("SEH self-test: %s (passed %02lx of %02lx)\n",
            (Passed == KI_SEH_TEST_ALL) ? "OK" : "FAILED",
            Passed,
            (ULONG)KI_SEH_TEST_ALL);

    /* Also straight to the serial port (DbgPrint does not reach it yet) */
    {
        CHAR Buffer[64];

        sprintf(Buffer, "[sh4] SEH self-test: %s (passed %02lx of %02lx)\n",
                (Passed == KI_SEH_TEST_ALL) ? "OK" : "FAILED",
                Passed,
                (ULONG)KI_SEH_TEST_ALL);
        KiSh4EarlyPrint(Buffer);
    }
}

/* EOF */
