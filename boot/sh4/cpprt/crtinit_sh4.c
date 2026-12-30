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
 * The entry points that run them are in dllcrt_sh4.c (a DLL) and
 * wwinmaincrt_sh4.c (a Unicode GUI program), apart from these, so that a
 * module pulls only its own from the archive.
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

/*
 * The C++ exceptions (cxxeh_sh4.cpp): in the modules built with them
 * (sh4_um_crtinit_eh, SH4_CRT_EH), the unwind tables of the module, from
 * Sh4EhFrameBegin (the linker script, gen-ldscript.py) to a 0, go to the
 * unwinder of libgcc before the constructors run and leave it after the
 * destructors. (The PE linker does not leave a weak reference null.)
 */
#ifdef SH4_CRT_EH
extern const char Sh4EhFrameBegin[];
void __register_frame_info(const void *Begin, void *Object);
void *__deregister_frame_info(const void *Begin);
/* The unwinder's struct object (unwind-dw2-fde.h, seven words in GCC 15) */
static void *Sh4CrtEhObject[16];
static BOOL Sh4CrtEhRegistered;
#endif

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

#ifdef SH4_CRT_EH
    __register_frame_info(Sh4EhFrameBegin, Sh4CrtEhObject);
    Sh4CrtEhRegistered = TRUE;
#endif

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

#ifdef SH4_CRT_EH
    if (Sh4CrtEhRegistered)
    {
        Sh4CrtEhRegistered = FALSE;
        __deregister_frame_info(Sh4EhFrameBegin);
    }
#endif
}
