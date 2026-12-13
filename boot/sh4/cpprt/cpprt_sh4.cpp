/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     C++ runtime support of the user-mode modules
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

/*
 * The other GCC builds link sdk/lib/cpprt (__cxa_pure_virtual) with the
 * libsupc++ of the MinGW toolchain, which runs on msvcrt. The libsupc++
 * of the SH-4 toolchain is built for newlib and KallistiOS threads, so
 * what the modules need of it is here. They are built without exceptions
 * and RTTI, as upstream builds them: operator new and delete on msvcrt's
 * heap, the guards of the local static objects and the deleted virtual
 * function handler. A failed allocation raises STATUS_NO_MEMORY, the SEH
 * counterpart of std::bad_alloc.
 */

#include <stddef.h>
#include <windef.h>
#include <winbase.h>
#include <new>

#ifndef STATUS_NO_MEMORY
#define STATUS_NO_MEMORY ((DWORD)0xC0000017L)
#endif
#ifndef STATUS_POSSIBLE_DEADLOCK
#define STATUS_POSSIBLE_DEADLOCK ((DWORD)0xC0000194L)
#endif

extern "C" void *__cdecl malloc(size_t Size);
extern "C" void __cdecl free(void *Block);

namespace std
{
    const nothrow_t nothrow = nothrow_t();
}

static
void *
Sh4CppAllocate(size_t Size)
{
    void *Block = malloc(Size ? Size : 1);

    if (!Block)
        RaiseException(STATUS_NO_MEMORY, EXCEPTION_NONCONTINUABLE, 0, NULL);
    return Block;
}

void *operator new(size_t Size)
{
    return Sh4CppAllocate(Size);
}

void *operator new[](size_t Size)
{
    return Sh4CppAllocate(Size);
}

void *operator new(size_t Size, const std::nothrow_t &) throw()
{
    return malloc(Size ? Size : 1);
}

void *operator new[](size_t Size, const std::nothrow_t &) throw()
{
    return malloc(Size ? Size : 1);
}

void operator delete(void *Block) throw()
{
    free(Block);
}

void operator delete[](void *Block) throw()
{
    free(Block);
}

void operator delete(void *Block, size_t) throw()
{
    free(Block);
}

void operator delete[](void *Block, size_t) throw()
{
    free(Block);
}

void operator delete(void *Block, const std::nothrow_t &) throw()
{
    free(Block);
}

void operator delete[](void *Block, const std::nothrow_t &) throw()
{
    free(Block);
}

/*
 * Guards of the local static objects (Itanium C++ ABI): the first byte is
 * set once the object is constructed; the second word holds the thread
 * constructing it, which makes the other threads wait.
 */
typedef struct _SH4_CXX_GUARD
{
    volatile UCHAR Done;
    UCHAR Reserved[3];
    volatile LONG Owner;
} SH4_CXX_GUARD;

extern "C"
int
__cxa_guard_acquire(
    SH4_CXX_GUARD *Guard)
{
    LONG Thread = (LONG)GetCurrentThreadId();
    LONG Owner;

    for (;;)
    {
        if (Guard->Done)
            return 0;
        Owner = InterlockedCompareExchange(&Guard->Owner, Thread, 0);
        if (Owner == 0)
        {
            /* Constructed by another thread in the meantime */
            if (Guard->Done)
            {
                InterlockedExchange(&Guard->Owner, 0);
                return 0;
            }
            return 1;
        }
        /* The constructor needs its own object: no way out */
        if (Owner == Thread)
            RaiseException(STATUS_POSSIBLE_DEADLOCK, EXCEPTION_NONCONTINUABLE, 0, NULL);
        Sleep(1);
    }
}

extern "C"
void
__cxa_guard_release(
    SH4_CXX_GUARD *Guard)
{
    Guard->Done = 1;
    InterlockedExchange(&Guard->Owner, 0);
}

extern "C"
void
__cxa_guard_abort(
    SH4_CXX_GUARD *Guard)
{
    InterlockedExchange(&Guard->Owner, 0);
}

/*
 * The vtable entries of pure and deleted virtual functions. GCC writes
 * them as weak references to the C names (___cxa_pure_virtual in the
 * object), which do not pull an archive member: sh4_pe_module asks the
 * linker for __cxa_pure_virtual (sdk/lib/cpprt) when it links this
 * runtime. The linker messages show the names without the "_" of the C
 * names; these bare-name aliases are kept for code that uses them.
 */
extern "C" void __cxa_pure_virtual(void);
extern "C" void Sh4CxxPureVirtual(void) __asm__("__cxa_pure_virtual");
extern "C" void Sh4CxxDeletedVirtual(void) __asm__("__cxa_deleted_virtual");

extern "C"
void
Sh4CxxPureVirtual(void)
{
    __cxa_pure_virtual();
}

extern "C"
void
Sh4CxxDeletedVirtual(void)
{
    __debugbreak();
}

/* new[] with a negative or too large element count */
extern "C"
void
__cxa_throw_bad_array_new_length(void)
{
    RaiseException(STATUS_NO_MEMORY, EXCEPTION_NONCONTINUABLE, 0, NULL);
}
