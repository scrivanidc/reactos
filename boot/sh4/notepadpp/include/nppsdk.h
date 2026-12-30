/*
 * PROJECT:     ReactOS SH-4 port (Dreamcast)
 * PURPOSE:     Included first in each C++ file of Notepad++ (boot/sh4/notepadpp)
 *
 * What the program has from Visual C++ and its Windows SDK and does not
 * get from ours, mostly as its own GCC build (PowerEditor/gcc/include/
 * various.h) gives it:
 * - std::runtime_error, which Visual C++'s <exception> brings in
 * - __try and __except taken out: the ones of excpt.h are PSEH's, which
 *   want an _SEH2_END the code does not have. Buffer.cpp reads a file in
 *   one, for an access violation in Scintilla
 * - the STATUS_* codes that the EXCEPTION_* names stand for
 *   (Win32Exception.cpp): STLport's Windows configuration defines
 *   WIN32_NO_STATUS before windows.h, which then leaves them out
 * - min and max for two values of different types, as the macros of
 *   windows.h (STLport defines NOMINMAX); std::min and std::max are taken
 *   for two of one type
 * - DWL_MSGRESULT, which ReactOS's winuser.h leaves out (DWLP_MSGRESULT)
 */
#ifndef NPP_SH4_SDK_H
#define NPP_SH4_SDK_H
#include <stdexcept>
#undef __try
#undef __except
#define __try
#define __except(x) if (false)
#undef WIN32_NO_STATUS
#include <ntstatus.h>
template <class A, class B> inline A min(A a, B b) { return (a < b) ? a : (A)b; }
template <class A, class B> inline A max(A a, B b) { return (a > b) ? a : (A)b; }
#ifndef DWL_MSGRESULT
#define DWL_MSGRESULT 0
#endif
#endif
