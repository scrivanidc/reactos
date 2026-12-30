/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     C++ exceptions of the user-mode modules
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

/*
 * A module built with exceptions (sh4_accessory EXCEPTIONS) links the
 * libsupc++ of the toolchain, as a MinGW module links its own: the throw,
 * the catch, the personality routine, the run-time type information,
 * operator new and std::bad_alloc are GCC's, and the DWARF unwinder of
 * libgcc walks the frames. Both are built for newlib and KallistiOS
 * threads; this file gives them what they ask of KallistiOS, on Win32,
 * and the archive is copied with two newlib names moved (CMakeLists.txt):
 * write is msvcrt's _write (the message of a pure virtual call) and
 * getenv is Sh4CxxEhGetenv.
 *
 * Each module has its own copy of the runtime and of the unwinder, which
 * knows the unwind tables of that module only (crtinit_sh4.c registers
 * them): an exception must be caught in the module that throws it, as
 * across a window procedure it must anyway.
 */

#include <exception>
#include <typeinfo>
#include <cxxabi.h>
#include <stddef.h>
#include <windef.h>
#include <winbase.h>
#include <winuser.h>

extern "C" int __cdecl _write(int Handle, const void *Buffer, unsigned int Count);
extern "C" int __cdecl _snprintf(char *Buffer, size_t Count, const char *Format, ...);
extern "C" int __cdecl strcmp(const char *String1, const char *String2);
extern "C" void __cdecl abort(void);

/*
 * The KallistiOS mutex (kos/mutex.h), as libgcc and libsupc++ were built
 * against it: 12 bytes, constant-initialized { type, NULL, 0 }. Holder is
 * the thread id of the owner; a recursive one counts its locks. The locks
 * are short (the unwinder's list of modules, the low-memory pool of
 * exception objects, the atomic counters of exception_ptr): a thread that
 * finds one taken yields, then sleeps.
 */
#define SH4_KOS_MUTEX_RECURSIVE 3

typedef struct _SH4_KOS_MUTEX
{
    unsigned int Type;
    PVOID volatile Holder;
    int Count;
} SH4_KOS_MUTEX;

typedef struct _SH4_KOS_COND
{
    int Dummy;
} SH4_KOS_COND;

extern "C"
int
mutex_lock_timed(
    SH4_KOS_MUTEX *Mutex,
    unsigned int Timeout)
{
    PVOID Self = (PVOID)(ULONG_PTR)GetCurrentThreadId();
    ULONG Spins = 0;

    UNREFERENCED_PARAMETER(Timeout);
    if (Mutex->Holder == Self && Mutex->Type == SH4_KOS_MUTEX_RECURSIVE)
    {
        Mutex->Count++;
        return 0;
    }
    while (InterlockedCompareExchangePointer(&Mutex->Holder, Self, NULL) != NULL)
        Sleep(++Spins < 16 ? 0 : 1);
    Mutex->Count = 1;
    return 0;
}

extern "C"
int
mutex_unlock(
    SH4_KOS_MUTEX *Mutex)
{
    if (--Mutex->Count > 0)
        return 0;
    Mutex->Count = 0;
    InterlockedExchangePointer(&Mutex->Holder, NULL);
    return 0;
}

/*
 * The condition of the local static guards (guard.cc): a thread waits
 * while another constructs the object, then checks the guard again, so a
 * wait that only lets the others run for a moment is enough.
 */
extern "C"
int
cond_wait(
    SH4_KOS_COND *Condition,
    SH4_KOS_MUTEX *Mutex)
{
    int Count = Mutex->Count;

    UNREFERENCED_PARAMETER(Condition);
    Mutex->Count = 0;
    InterlockedExchangePointer(&Mutex->Holder, NULL);
    Sleep(1);
    mutex_lock_timed(Mutex, 0);
    Mutex->Count = Count;
    return 0;
}

extern "C"
int
cond_broadcast(
    SH4_KOS_COND *Condition)
{
    UNREFERENCED_PARAMETER(Condition);
    return 0;
}

/* 0: not run, 1: running, 2: done */
extern "C"
int
kthread_once(
    volatile int *Once,
    void (*Routine)(void))
{
    if (*Once == 2)
        return 0;
    if (InterlockedCompareExchange((volatile LONG *)Once, 1, 0) == 0)
    {
        Routine();
        InterlockedExchange((volatile LONG *)Once, 2);
        return 0;
    }
    while (*Once != 2)
        Sleep(1);
    return 0;
}

/*
 * Thread keys: the exceptions caught by each thread (eh_globals.cc). The
 * destructor, which would free a thread's 8 bytes when it ends, is not
 * kept.
 */
extern "C"
int
kthread_key_create(
    int *Key,
    void (*Destructor)(void *))
{
    DWORD Index = TlsAlloc();

    UNREFERENCED_PARAMETER(Destructor);
    if (Index == TLS_OUT_OF_INDEXES)
        return -1;
    *Key = (int)Index;
    return 0;
}

extern "C"
int
kthread_key_delete(
    int Key)
{
    return TlsFree((DWORD)Key) ? 0 : -1;
}

extern "C"
void *
kthread_getspecific(
    int Key)
{
    return TlsGetValue((DWORD)Key);
}

extern "C"
int
kthread_setspecific(
    int Key,
    const void *Value)
{
    return TlsSetValue((DWORD)Key, (PVOID)Value) ? 0 : -1;
}

/*
 * eh_alloc.cc reads its tunables from the environment: the pool that
 * holds the exception objects thrown when the heap is exhausted (a
 * std::bad_alloc) is made for 4 of them, not the default 64, a few KB of
 * each module's heap on a 16 MB console.
 */
extern "C"
char *
Sh4CxxEhGetenv(
    const char *Name)
{
    static char Tunables[] = "glibcxx.eh_pool.obj_count=4";

    if (strcmp(Name, "GLIBCXX_TUNABLES") == 0)
        return Tunables;
    return NULL;
}

/*
 * std::terminate (an exception nobody catches, one thrown while unwinding
 * or out of a noexcept function): libsupc++'s default handler,
 * __gnu_cxx::__verbose_terminate_handler, writes to newlib's stderr. This
 * one takes its name (eh_terminate.cc refers to it), so the module, which
 * links this file whole, never pulls vterminate.o: it names the exception
 * on the debug output (the serial log) and on stderr, shows it in a
 * message box when the program has no console, and aborts.
 */
static
void
Sh4CxxShowTerminate(
    const char *Text)
{
    typedef int (WINAPI *MESSAGE_BOX)(HWND, LPCSTR, LPCSTR, UINT);
    HMODULE User32;
    MESSAGE_BOX MessageBoxFunction;
    char Path[MAX_PATH];

    OutputDebugStringA(Text);
    OutputDebugStringA("\n");
    _write(2, Text, (unsigned int)lstrlenA(Text));
    _write(2, "\n", 1);
    if (GetStdHandle(STD_ERROR_HANDLE) && GetFileType(GetStdHandle(STD_ERROR_HANDLE)) == FILE_TYPE_CHAR)
        return;
    User32 = LoadLibraryA("user32.dll");
    if (!User32)
        return;
    MessageBoxFunction = (MESSAGE_BOX)GetProcAddress(User32, "MessageBoxA");
    if (!MessageBoxFunction)
        return;
    if (!GetModuleFileNameA(NULL, Path, sizeof(Path)))
        lstrcpyA(Path, "C++ program");
    MessageBoxFunction(NULL, Text, Path, MB_OK | MB_ICONERROR | MB_TASKMODAL);
}

namespace __gnu_cxx
{
void
__verbose_terminate_handler()
{
    char Text[320];
    std::type_info *Type = abi::__cxa_current_exception_type();

    if (!Type)
    {
        Sh4CxxShowTerminate("C++: std::terminate called without an active exception");
    }
    else
    {
        const char *Name = Type->name();

        if (*Name == '*')
            Name++;
        try
        {
            throw;
        }
        catch (const std::exception &Exception)
        {
            _snprintf(Text, sizeof(Text) - 1,
                      "C++: the program ended on an exception it did not catch: %s (%s)",
                      Exception.what(), Name);
        }
        catch (...)
        {
            _snprintf(Text, sizeof(Text) - 1,
                      "C++: the program ended on an exception it did not catch, of type %s",
                      Name);
        }
        Text[sizeof(Text) - 1] = '\0';
        Sh4CxxShowTerminate(Text);
    }
    abort();
}
}

/* The handler std::terminate calls (eh_term_handler.cc, defined here first) */
namespace __cxxabiv1
{
    std::terminate_handler __terminate_handler = __gnu_cxx::__verbose_terminate_handler;
}
