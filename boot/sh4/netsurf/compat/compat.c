/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     POSIX and C runtime routines NetSurf, its libraries and
 *              libcurl use that msvcrt does not export (nscompat.h)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

#include <errno.h>
#include <stdlib.h>
#include <string.h>

int strcasecmp(const char *s1, const char *s2)
{
    return _stricmp(s1, s2);
}

int strncasecmp(const char *s1, const char *s2, size_t n)
{
    return _strnicmp(s1, s2, n);
}

/* Vista's secure routines, on the plain ones (one thread calls each: the
 * results of gmtime and strerror are per thread in msvcrt) */
int gmtime_s(struct tm *tm, const time_t *t)
{
    struct tm *result;

    if (!tm || !t)
        return EINVAL;
    result = gmtime(t);
    if (!result)
        return EINVAL;
    *tm = *result;
    return 0;
}

int strerror_s(char *buffer, size_t size, int error)
{
    const char *text;
    size_t length;

    if (!buffer || !size)
        return EINVAL;
    text = strerror(error);
    if (!text)
        text = "Unknown error";
    length = strlen(text);
    if (length >= size)
        length = size - 1;
    memcpy(buffer, text, length);
    buffer[length] = '\0';
    return 0;
}

int freopen_s(FILE **file, const char *path, const char *mode, FILE *stream)
{
    if (!file)
        return EINVAL;
    *file = freopen(path, mode, stream);
    return *file ? 0 : errno;
}

/* atexit is msvcrt's private one (MinGW's CRT has its own): the
 * functions run with the module's destructors, when WinMain returns
 * (boot/sh4/cpprt) */
extern void *__dso_handle;
int __cxa_atexit(void (*function)(void *), void *argument, void *dso);

int __cdecl atexit(void (__cdecl *function)(void))
{
    return __cxa_atexit((void (*)(void *))function, NULL, &__dso_handle);
}

float __cdecl strtof(const char *string, char **end)
{
    return (float)strtod(string, end);
}
