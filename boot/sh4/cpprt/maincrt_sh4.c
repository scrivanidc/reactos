/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Entry point of an ANSI C++ console program (main)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

/*
 * boot/sh4/msvcrt/maincrt.c with the global constructors (crtinit_sh4.c):
 * msvcrt.dll splits the command line, the constructors run, then main,
 * then the destructors, and exit() flushes what the program wrote.
 */

#include <stdlib.h>
#include <windef.h>

int __cdecl main(int argc, char **argv, char **envp);
void __cdecl __getmainargs(int *argc, char ***argv, char ***envp, int expand_wildcards,
                           int *new_mode);
void __cdecl mainCRTStartup(void);
VOID Sh4CrtInitialize(VOID);
VOID Sh4CrtTerminate(VOID);

void __cdecl mainCRTStartup(void)
{
    int Argc, NewMode = 0, Result;
    char **Argv, **Envp;

    __getmainargs(&Argc, &Argv, &Envp, 0, &NewMode);
    Sh4CrtInitialize();
    Result = main(Argc, Argv, Envp);
    Sh4CrtTerminate();
    exit(Result);
}
