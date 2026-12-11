/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     SH-4 parts of the full msvcrt.dll
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * - system and _wsystem: a C version of dll/win32/msvcrt/reactos/system.cpp
 *   (the SH-4 toolchain builds no C++ in user mode yet).
 * - __CxxFrameHandler and handle_fpieee_flt: the architecture-specific
 *   except_<arch>.c of each other architecture provides them. The C++ code
 *   of the SH-4 port is built by GCC, whose exceptions do not go through
 *   the MSVC C++ frame handler, so nothing calls it; floating point
 *   exceptions are masked (FPSCR enable bits clear).
 */

#include <setjmp.h>
#include <stdarg.h>
#include <fpieee.h>
#include <process.h>
#include <stdlib.h>
#include <errno.h>
#include <io.h>

#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#include "msvcrt.h"
#include "excpt.h"
#include "wine/debug.h"

#include "cppexcept.h"

WINE_DEFAULT_DEBUG_CHANNEL(seh);

/*********************************************************************
 *              system (MSVCRT.@)
 */
int CDECL system(const char *command)
{
    const char *comspec = getenv("COMSPEC");
    const char *arguments[4];
    int saved_errno, result;

    /* No command: whether %COMSPEC% is set and exists */
    if (!command)
        return comspec && _access(comspec, 0) == 0;

    arguments[0] = comspec;
    arguments[1] = "/c";
    arguments[2] = command;
    arguments[3] = NULL;

    if (comspec)
    {
        saved_errno = errno;
        errno = 0;
        result = (int)_spawnve(_P_WAIT, arguments[0], arguments, NULL);
        if (result != -1)
        {
            errno = saved_errno;
            return result;
        }
        if (errno != ENOENT && errno != EACCES)
            return result;
        errno = saved_errno;
    }

    /* Try again with cmd.exe on the path */
    arguments[0] = "cmd.exe";
    return (int)_spawnvpe(_P_WAIT, arguments[0], arguments, NULL);
}

/*********************************************************************
 *              _wsystem (MSVCRT.@)
 */
int CDECL _wsystem(const wchar_t *command)
{
    const wchar_t *comspec = _wgetenv(L"COMSPEC");
    const wchar_t *arguments[4];
    int saved_errno, result;

    if (!command)
        return comspec && _waccess(comspec, 0) == 0;

    arguments[0] = comspec;
    arguments[1] = L"/c";
    arguments[2] = command;
    arguments[3] = NULL;

    if (comspec)
    {
        saved_errno = errno;
        errno = 0;
        result = (int)_wspawnve(_P_WAIT, arguments[0], arguments, NULL);
        if (result != -1)
        {
            errno = saved_errno;
            return result;
        }
        if (errno != ENOENT && errno != EACCES)
            return result;
        errno = saved_errno;
    }

    arguments[0] = L"cmd.exe";
    return (int)_wspawnvpe(_P_WAIT, arguments[0], arguments, NULL);
}

/*********************************************************************
 *              __CxxFrameHandler (MSVCRT.@)
 */
EXCEPTION_DISPOSITION CDECL __CxxFrameHandler(EXCEPTION_RECORD *rec, ULONG_PTR frame,
                                              CONTEXT *context, void *dispatch)
{
    FIXME("(%p %Ix %p %p) no MSVC C++ exceptions on SH-4\n", rec, frame, context, dispatch);
    return ExceptionContinueSearch;
}

/*********************************************************************
 *              handle_fpieee_flt
 */
int handle_fpieee_flt(__msvcrt_ulong exception_code, EXCEPTION_POINTERS *ep,
                      int (__cdecl *handler)(_FPIEEE_RECORD*))
{
    FIXME("(%lx %p %p)\n", exception_code, ep, handler);
    return EXCEPTION_CONTINUE_SEARCH;
}
