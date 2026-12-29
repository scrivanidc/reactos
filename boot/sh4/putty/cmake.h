/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     PuTTY's build configuration (its cmake/cmake.h.in), for the
 *              ReactOS SDK and the SH-4 toolchain
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * What PuTTY's own CMake build would find with the ReactOS headers: no
 * x86 or Arm crypto instructions, and none of the Unix features.
 * inttypes.h declares strtoumax, which msvcrt does not export: PuTTY's
 * windows/utils/strtoumax.c (on _strtoui64) is built for it. NO_GSSAPI
 * is a compile definition (CMakeLists.txt), as in PuTTY's own build.
 */

#define HAVE_COUNTOF 0

#define HAVE_WINRESRC_H 1
#define HAVE_WINRES_H 0
#define HAVE_WIN_H 0
#define HAVE_NO_STDINT_H 0
#define HAVE_AFUNIX_H 0
#define HAVE_GCP_RESULTSW 1
#define HAVE_ADDDLLDIRECTORY 0
#define HAVE_GETNAMEDPIPECLIENTPROCESSID 0
#define HAVE_SETDEFAULTDLLDIRECTORIES 0
#define HAVE_STRTOUMAX 1
#define HAVE_DWMAPI_H 0

#define HAVE_ASM_HWCAP_H 0
#define HAVE_SYS_AUXV_H 0
#define HAVE_SYS_SYSCTL_H 0
#define HAVE_SYS_TYPES_H 0
#define HAVE_GLOB_H 0
#define HAVE_UTMP_H 0
#define HAVE_FUTIMES 0
#define HAVE_GETADDRINFO 0
#define HAVE_POSIX_OPENPT 0
#define HAVE_PTSNAME 0
#define HAVE_SETRESUID 0
#define HAVE_SETRESGID 0
#define HAVE_STRSIGNAL 0
#define HAVE_UPDWTMPX 0
#define HAVE_FSTATAT 0
#define HAVE_DIRFD 0
#define HAVE_SETPWENT 0
#define HAVE_ENDPWENT 0
#define HAVE_GETAUXVAL 0
#define HAVE_ELF_AUX_INFO 0
#define HAVE_SYSCTLBYNAME 0
#define HAVE_CLOCK_MONOTONIC 0
#define HAVE_CLOCK_GETTIME 0
#define HAVE_SO_PEERCRED 0
#define HAVE_NULLARY_SETPGRP 0
#define HAVE_BINARY_SETPGRP 0
#define HAVE_PANGO_FONT_FAMILY_IS_MONOSPACE 0
#define HAVE_PANGO_FONT_MAP_LIST_FAMILIES 0
#define HAVE_G_APPLICATION_DEFAULT_FLAGS 0

#define HAVE_AES_NI 0
#define HAVE_SHA_NI 0
#define HAVE_SHAINTRIN_H 0
#define HAVE_CLMUL 0
#define HAVE_NEON_CRYPTO 0
#define HAVE_NEON_PMULL 0
#define HAVE_NEON_VADDQ_P128 0
#define HAVE_NEON_SHA512 0
#define HAVE_NEON_SHA512_INTRINSICS 0
#define USE_ARM64_NEON_H 0
#define HAVE_ARM_DIT 0
