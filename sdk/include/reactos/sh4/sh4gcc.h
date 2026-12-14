/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Predefined macros that MinGW GCC provides and sh-elf GCC lacks
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * toolchain-sh4.cmake force-includes this header in every compilation unit
 * (-include), so the ReactOS headers see the same environment as with a
 * MinGW compiler.
 */

#ifndef _SH4GCC_H_
#define _SH4GCC_H_

/* Target identification normally predefined by MinGW */
#define _WIN32 1
#define __WIN32 1
#define __WIN32__ 1
#define __MSVCRT__ 1
#define _INTEGRAL_MAX_BITS 64

#ifndef __ASSEMBLER__

/* Calling conventions: SH-4 has a single one (arguments in r4-r7) */
#define __stdcall
#define _stdcall
#define __cdecl
#define _cdecl
#define __fastcall
#define _fastcall
#define __thiscall

#define __declspec(x) __attribute__((x))

/* __declspec(selectany) definitions (DEFINE_GUID...) may appear in several
   objects; ELF has no COMDAT selection, weak definitions behave the same */
#define selectany weak

/* COM interfaces keep the alignment of their vtable pointer. shlobj.h
   declares shobjidl.h's interfaces under pack(1), which in GCC makes them
   classes of alignment 1: as base classes of an object they landed at odd
   offsets (IInputObject 41 bytes into CInternetToolbar), and the
   interface pointers given out were odd. x86 runs that, SH-4 faults on
   the first call through them. DECLSPEC_NOVTABLE is in every interface
   declaration (MIDL_INTERFACE, DECLARE_INTERFACE*) and only there; data
   structures keep the packing of their headers. */
#ifdef __cplusplus
#define DECLSPEC_NOVTABLE __attribute__((aligned(4)))
#endif

/* __int8 ... __int64 come from _mingw.h (with 8-byte aligned __int64) */

#endif /* !__ASSEMBLER__ */

#endif /* _SH4GCC_H_ */
