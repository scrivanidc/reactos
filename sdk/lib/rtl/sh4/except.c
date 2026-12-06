/*
 * PROJECT:     ReactOS Run-Time Library
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Frame-based exception handling helpers for SH-4
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * SH-4 uses the i386 frame-based SEH model (RtlDispatchException and
 * RtlUnwind come from i386/except.c). GBR points to an NT_TIB in both
 * modes: the TEB in user mode, the PCR NtTib in kernel mode, like the fs
 * segment on i386. So the registration list is ((PNT_TIB)GBR)->ExceptionList
 * wherever this library runs.
 */

#include <rtl.h>

#define NDEBUG
#include <debug.h>

PEXCEPTION_REGISTRATION_RECORD
NTAPI
RtlpGetExceptionList(VOID)
{
    return ((PNT_TIB)__sh4_read_gbr())->ExceptionList;
}

VOID
NTAPI
RtlpSetExceptionList(
    PEXCEPTION_REGISTRATION_RECORD NewExceptionList)
{
    ((PNT_TIB)__sh4_read_gbr())->ExceptionList = NewExceptionList;
}

/*
 * The i386 versions wrap the handler call in a protector frame that turns
 * an exception raised by the handler itself into ExceptionNestedException.
 * Here the handler is called directly: a nested exception is dispatched
 * from the start of the chain instead, which still finds every handler.
 */
EXCEPTION_DISPOSITION
NTAPI
RtlpExecuteHandlerForException(
    PEXCEPTION_RECORD ExceptionRecord,
    PEXCEPTION_REGISTRATION_RECORD RegistrationFrame,
    PCONTEXT Context,
    PVOID DispatcherContext,
    PEXCEPTION_ROUTINE ExceptionHandler)
{
    return ExceptionHandler(ExceptionRecord, RegistrationFrame, Context, DispatcherContext);
}

EXCEPTION_DISPOSITION
NTAPI
RtlpExecuteHandlerForUnwind(
    PEXCEPTION_RECORD ExceptionRecord,
    PEXCEPTION_REGISTRATION_RECORD RegistrationFrame,
    PCONTEXT Context,
    PVOID DispatcherContext,
    PEXCEPTION_ROUTINE ExceptionHandler)
{
    return ExceptionHandler(ExceptionRecord, RegistrationFrame, Context, DispatcherContext);
}

/* EOF */
