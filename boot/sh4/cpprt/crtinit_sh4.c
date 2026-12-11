/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Global constructors and destructors of a user-mode module
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

/*
 * Linked into each C++ module, as the MinGW CRT startup code is. sh-elf-gcc
 * puts the global constructors in .ctors, which the PE linker script
 * gathers between __CTOR_LIST__ (-1) and a 0; they run from the last one
 * to the first, as GCC orders them. The destructors of the global and
 * local static objects are registered with __cxa_atexit, with the
 * module's __dso_handle, and run in reverse order when the module
 * terminates.
 *
 * _DllMainCRTStartup is the entry point of a C++ DLL: it runs the
 * constructors before DllMain and the destructors after it.
 */

#include <windef.h>
#include <winbase.h>

typedef void (*SH4_CRT_CONSTRUCTOR)(void);

typedef struct _SH4_CRT_EXIT_ENTRY
{
    struct _SH4_CRT_EXIT_ENTRY *Next;
    void (*Function)(void *);
    void *Argument;
} SH4_CRT_EXIT_ENTRY, *PSH4_CRT_EXIT_ENTRY;

extern SH4_CRT_CONSTRUCTOR __CTOR_LIST__[];

void *__dso_handle = &__dso_handle;

static PSH4_CRT_EXIT_ENTRY volatile Sh4CrtExitList;
static BOOL Sh4CrtInitialized;

int
__cxa_atexit(
    void (*Function)(void *),
    void *Argument,
    void *Dso)
{
    PSH4_CRT_EXIT_ENTRY Entry, Head;

    UNREFERENCED_PARAMETER(Dso);
    Entry = HeapAlloc(GetProcessHeap(), 0, sizeof(*Entry));
    if (!Entry)
        return -1;
    Entry->Function = Function;
    Entry->Argument = Argument;
    do
    {
        Head = Sh4CrtExitList;
        Entry->Next = Head;
    } while (InterlockedCompareExchangePointer((PVOID volatile *)&Sh4CrtExitList,
                                               Entry, Head) != Head);
    return 0;
}

VOID
Sh4CrtInitialize(VOID)
{
    ULONG Count = 0;

    if (Sh4CrtInitialized)
        return;
    Sh4CrtInitialized = TRUE;

    while (__CTOR_LIST__[Count + 1])
        Count++;
    while (Count)
        __CTOR_LIST__[Count--]();
}

VOID
Sh4CrtTerminate(VOID)
{
    PSH4_CRT_EXIT_ENTRY Entry, Next;

    /* Destructors registered while these run come in the next round */
    for (;;)
    {
        Entry = InterlockedExchangePointer((PVOID volatile *)&Sh4CrtExitList, NULL);
        if (!Entry)
            break;
        for (; Entry; Entry = Next)
        {
            Next = Entry->Next;
            Entry->Function(Entry->Argument);
            HeapFree(GetProcessHeap(), 0, Entry);
        }
    }
}

BOOL WINAPI DllMain(HINSTANCE Instance, DWORD Reason, LPVOID Reserved);

BOOL
WINAPI
_DllMainCRTStartup(
    HINSTANCE Instance,
    DWORD Reason,
    LPVOID Reserved)
{
    BOOL Result;

    if (Reason == DLL_PROCESS_ATTACH)
    {
        Sh4CrtInitialize();
        Result = DllMain(Instance, Reason, Reserved);
        if (!Result)
            Sh4CrtTerminate();
        return Result;
    }

    Result = DllMain(Instance, Reason, Reserved);
    if (Reason == DLL_PROCESS_DETACH)
        Sh4CrtTerminate();
    return Result;
}
