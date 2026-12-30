/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Checks of the C++ exceptions of the user-mode modules
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

/*
 * cxxtest.exe, in the console: each check prints PASS or FAIL, then the
 * counts. "cxxtest terminate" throws an exception nobody catches, to see
 * the message of std::terminate (cxxeh_sh4.cpp).
 */

#include <exception>
#include <new>
#include <typeinfo>
#include <stdio.h>
#include <string.h>
#include <windef.h>
#include <winbase.h>

static int Passed, Failed;

static void Check(const char *Name, bool Ok)
{
    printf("%s  %s\n", Ok ? "PASS" : "FAIL", Name);
    if (Ok)
        Passed++;
    else
        Failed++;
}

/* An exception of our own */
class TestError : public std::exception
{
public:
    explicit TestError(int Code) : m_Code(Code) { }
    virtual const char *what() const throw() { return "TestError"; }
    int m_Code;
};

/* Counts the objects alive, to see the destructors run while unwinding */
static int Alive;
struct Tracker
{
    Tracker() { Alive++; }
    ~Tracker() { Alive--; }
};

static void ThrowDeep(int Depth)
{
    Tracker T;
    if (Depth == 0)
        throw TestError(42);
    ThrowDeep(Depth - 1);
}

static int RethrowInner()
{
    try
    {
        throw 7;
    }
    catch (int)
    {
        throw;
    }
    return 0;
}

struct Base
{
    virtual ~Base() { }
    virtual void Fail() { throw TestError(1); }
};
struct Derived : Base
{
    virtual void Fail() { throw TestError(2); }
};
struct Other : Base
{
};

/* A member whose constructor throws: the members built before it go away */
struct ThrowsOnBuild
{
    ThrowsOnBuild() { throw TestError(3); }
};
struct Holder
{
    Tracker First;
    ThrowsOnBuild Second;
};

/* A local static whose constructor throws the first time */
static int StaticAttempts;
struct FlakyStatic
{
    FlakyStatic()
    {
        if (++StaticAttempts == 1)
            throw TestError(4);
    }
};
static bool UseFlakyStatic()
{
    static FlakyStatic Instance;
    return true;
}

/* Sees whether an exception is on its way when it goes away */
static bool UnwindingSeen;
struct UnwindWatcher
{
    ~UnwindWatcher() { UnwindingSeen = std::uncaught_exception(); }
};

/* Two threads throwing at the same time */
static DWORD WINAPI ThrowingThread(LPVOID Parameter)
{
    int Count = 0, i;

    for (i = 0; i < 500; i++)
    {
        try
        {
            ThrowDeep(3);
        }
        catch (const TestError &Error)
        {
            if (Error.m_Code == 42)
                Count++;
        }
    }
    *(int *)Parameter = Count;
    return 0;
}

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "terminate") == 0)
    {
        printf("Throwing an exception nobody catches...\n");
        throw TestError(99);
    }

    printf("C++ exceptions on the SH-4 (cxxtest)\n\n");

    {
        bool Ok = false;
        try { throw 5; } catch (int Value) { Ok = (Value == 5); }
        Check("throw int, catch int", Ok);
    }
    {
        bool Ok = false;
        try { throw TestError(9); }
        catch (const std::exception &Error) { Ok = (strcmp(Error.what(), "TestError") == 0); }
        Check("catch by base class std::exception, what()", Ok);
    }
    {
        bool Ok = false;
        Alive = 0;
        try { ThrowDeep(5); }
        catch (const TestError &Error) { Ok = (Error.m_Code == 42 && Alive == 0); }
        Check("destructors of 6 frames run while unwinding", Ok);
    }
    {
        bool Ok = false;
        try { RethrowInner(); } catch (int Value) { Ok = (Value == 7); }
        Check("rethrow (throw;) to the outer handler", Ok);
    }
    {
        bool Ok = false;
        try { throw 1.5; } catch (int) { } catch (...) { Ok = true; }
        Check("catch (...) after a handler that does not match", Ok);
    }
    {
        int Code = 0;
        Base *Object = new Derived;
        try { Object->Fail(); } catch (const TestError &Error) { Code = Error.m_Code; }
        delete Object;
        Check("throw from a virtual function", Code == 2);
    }
    {
        bool Ok = false;
        try
        {
            /*
             * Through volatile: GCC drops a new/delete pair whose block
             * nothing reads (-fallocation-dce), and the allocation with it
             */
            static char *volatile Sink;
            volatile size_t Size = 0x7FFFFFF0;
            Sink = new char[Size];
            delete[] Sink;
        }
        catch (const std::bad_alloc &)
        {
            Ok = true;
        }
        Check("std::bad_alloc from operator new", Ok);
    }
    {
        bool Ok = false;
        char *Block = new (std::nothrow) char[0x7FFFFFF0];
        Ok = (Block == NULL);
        delete[] Block;
        Check("new (std::nothrow) returns NULL", Ok);
    }
    {
        bool Ok = false;
        Other Object;
        Base &Reference = Object;
        try { (void)dynamic_cast<Derived &>(Reference); }
        catch (const std::bad_cast &) { Ok = true; }
        Base *Pointer = &Object;
        Check("dynamic_cast: std::bad_cast, and NULL for a pointer",
              Ok && dynamic_cast<Derived *>(Pointer) == NULL);
    }
    {
        bool Ok = false;
        Alive = 0;
        try { Holder H; (void)H; } catch (const TestError &Error) { Ok = (Error.m_Code == 3 && Alive == 0); }
        Check("constructor that throws: the members built go away", Ok);
    }
    {
        bool Ok = false;
        try { UseFlakyStatic(); } catch (const TestError &Error) { Ok = (Error.m_Code == 4); }
        Ok = Ok && UseFlakyStatic() && StaticAttempts == 2;
        Check("local static: constructed again after its constructor threw", Ok);
    }
    {
        bool Ok = false;
        UnwindingSeen = false;
        try { UnwindWatcher W; throw TestError(8); }
        catch (const TestError &Error) { Ok = (Error.m_Code == 8 && UnwindingSeen); }
        Check("std::uncaught_exception() while unwinding", Ok && !std::uncaught_exception());
    }
    {
        int First = 0, Second = 0;
        HANDLE Threads[2];
        Threads[0] = CreateThread(NULL, 0, ThrowingThread, &First, 0, NULL);
        Threads[1] = CreateThread(NULL, 0, ThrowingThread, &Second, 0, NULL);
        WaitForMultipleObjects(2, Threads, TRUE, INFINITE);
        CloseHandle(Threads[0]);
        CloseHandle(Threads[1]);
        Check("two threads, 500 exceptions each", First == 500 && Second == 500);
    }
    {
        DWORD Start = GetTickCount(), Elapsed;
        int i, Count = 0;
        for (i = 0; i < 1000; i++)
        {
            try { ThrowDeep(0); } catch (const TestError &) { Count++; }
        }
        Elapsed = GetTickCount() - Start;
        Check("1000 exceptions in a row", Count == 1000);
        printf("      %lu ms for 1000 throws and catches\n", Elapsed);
    }

    printf("\n%d passed, %d failed\n", Passed, Failed);
    return Failed ? 1 : 0;
}
