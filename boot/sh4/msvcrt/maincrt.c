/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Entry point of the ANSI console programs (main)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * What msvcrtex's mainCRTStartup does, reduced to the arguments: msvcrt.dll
 * splits the command line (__getmainargs), main runs, and exit() ends the
 * process, so the C runtime flushes what the program wrote with stdio
 * (sort.exe writes its output through stdout).
 */

#include <stdlib.h>

int __cdecl main(int argc, char **argv, char **envp);
void __cdecl __getmainargs(int *argc, char ***argv, char ***envp, int expand_wildcards,
                           int *new_mode);
void __cdecl mainCRTStartup(void);

void __cdecl mainCRTStartup(void)
{
    int Argc, NewMode = 0;
    char **Argv, **Envp;

    __getmainargs(&Argc, &Argv, &Envp, 0, &NewMode);
    exit(main(Argc, Argv, Envp));
}
