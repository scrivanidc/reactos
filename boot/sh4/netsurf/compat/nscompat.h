/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     POSIX and C runtime declarations for NetSurf, its libraries
 *              and libcurl that the ReactOS headers or msvcrt lack
 *              (compat.c)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Included in every source file of boot/sh4/netsurf (-include). msvcrt
 * here exports what XP's does: the secure routines curl calls (Vista's)
 * are in compat.c; _stati64 and _fstati64 are exported but not declared.
 */

#ifndef _SH4_NSCOMPAT_H_
#define _SH4_NSCOMPAT_H_

/* What the NetSurf build system defines for GCC (makefiles/Makefile.gcc) */
#define _ALIGNED __attribute__((aligned))
#define STMTEXPR 1

#include <stddef.h>
#include <stdio.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>

int strcasecmp(const char *s1, const char *s2);
int strncasecmp(const char *s1, const char *s2, size_t n);

int __cdecl _stati64(const char *path, struct _stati64 *buffer);
int __cdecl _fstati64(int fd, struct _stati64 *buffer);

int gmtime_s(struct tm *tm, const time_t *t);
int strerror_s(char *buffer, size_t size, int error);
int freopen_s(FILE **file, const char *path, const char *mode, FILE *stream);

#endif /* _SH4_NSCOMPAT_H_ */
