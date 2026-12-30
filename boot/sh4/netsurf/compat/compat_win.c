/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     What MinGW's CRT (libmingwex) and msvcrt of Vista add, for
 *              NetSurf and libcurl: gettimeofday, the dirent functions on
 *              _findfirst, the secure string and file routines
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The dirent functions follow MinGW's dirent.c (public domain, Colin
 * Peters): the DIR of sdk/include/crt/dirent.h holds the search.
 */

#include <errno.h>
#include <io.h>
#include <share.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <dirent.h>
#include <sys/time.h>
#include <windef.h>
#include <winbase.h>

#ifndef STRUNCATE
#define STRUNCATE 80
#endif

int __cdecl gettimeofday(struct timeval *__restrict__ tv, void *__restrict__ tz)
{
    FILETIME ft;
    ULONGLONG t;

    (void)tz;
    if (!tv)
        return 0;
    GetSystemTimeAsFileTime(&ft);
    t = ((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    t = t / 10 - 11644473600000000ULL; /* 1601 to 1970, in microseconds */
    tv->tv_sec = (long)(t / 1000000);
    tv->tv_usec = (long)(t % 1000000);
    return 0;
}

/* msvcrt's _findfirst fills a _finddata_t of 32-bit times (Wine's headers),
 * the SDK's io.h declares it with a 64-bit time_t: the search goes through
 * _findfirst32 and _findnext32, their _finddata32_t (the smaller of the two)
 * kept in the DIR's dd_dta */
#define DIR_DTA32(dir) ((struct _finddata32_t *)&(dir)->dd_dta)

DIR * __cdecl opendir(const char *path)
{
    DIR *dir;
    size_t length;

    if (!path || !*path)
    {
        errno = ENOENT;
        return NULL;
    }
    length = strlen(path);
    dir = malloc(sizeof(DIR) + length + 2);
    if (!dir)
    {
        errno = ENOMEM;
        return NULL;
    }
    memcpy(dir->dd_name, path, length);
    if (path[length - 1] != '/' && path[length - 1] != '\\')
        dir->dd_name[length++] = '\\';
    dir->dd_name[length++] = '*';
    dir->dd_name[length] = '\0';
    dir->dd_handle = -1;
    dir->dd_stat = 0;
    dir->dd_dir.d_ino = 0;
    dir->dd_dir.d_reclen = 0;
    dir->dd_dir.d_namlen = 0;
    dir->dd_dir.d_name = DIR_DTA32(dir)->name;

    /* The directory must exist (_findfirst says so on the first read) */
    dir->dd_handle = (long)_findfirst32(dir->dd_name, DIR_DTA32(dir));
    if (dir->dd_handle == -1)
    {
        free(dir);
        errno = ENOENT;
        return NULL;
    }
    return dir;
}

struct dirent * __cdecl readdir(DIR *dir)
{
    if (!dir)
    {
        errno = EFAULT;
        return NULL;
    }
    if (dir->dd_stat < 0)
        return NULL;
    if (dir->dd_stat > 0)
    {
        if (_findnext32(dir->dd_handle, DIR_DTA32(dir)))
        {
            dir->dd_stat = -1;
            return NULL;
        }
    }
    dir->dd_stat++;
    dir->dd_dir.d_namlen = (unsigned short)strlen(DIR_DTA32(dir)->name);
    dir->dd_dir.d_name = DIR_DTA32(dir)->name;
    return &dir->dd_dir;
}

int __cdecl closedir(DIR *dir)
{
    int result = 0;

    if (!dir)
    {
        errno = EFAULT;
        return -1;
    }
    if (dir->dd_handle != -1)
        result = _findclose(dir->dd_handle);
    free(dir);
    return result;
}

void __cdecl rewinddir(DIR *dir)
{
    if (!dir)
        return;
    if (dir->dd_handle != -1)
        _findclose(dir->dd_handle);
    dir->dd_handle = (long)_findfirst32(dir->dd_name, DIR_DTA32(dir));
    dir->dd_stat = 0;
}

errno_t __cdecl strncpy_s(char *dest, size_t size, const char *src, size_t count)
{
    size_t length;

    if (!dest || !size)
        return EINVAL;
    if (!src)
    {
        dest[0] = '\0';
        return EINVAL;
    }
    length = strlen(src);
    if (count != _TRUNCATE && count < length)
        length = count;
    if (length >= size)
    {
        if (count != _TRUNCATE)
        {
            dest[0] = '\0';
            return ERANGE;
        }
        memcpy(dest, src, size - 1);
        dest[size - 1] = '\0';
        return STRUNCATE;
    }
    memcpy(dest, src, length);
    dest[length] = '\0';
    return 0;
}

errno_t __cdecl wcsncpy_s(wchar_t *dest, size_t size, const wchar_t *src, size_t count)
{
    size_t length;

    if (!dest || !size)
        return EINVAL;
    if (!src)
    {
        dest[0] = L'\0';
        return EINVAL;
    }
    length = wcslen(src);
    if (count != _TRUNCATE && count < length)
        length = count;
    if (length >= size)
    {
        if (count != _TRUNCATE)
        {
            dest[0] = L'\0';
            return ERANGE;
        }
        memcpy(dest, src, (size - 1) * sizeof(wchar_t));
        dest[size - 1] = L'\0';
        return STRUNCATE;
    }
    memcpy(dest, src, length * sizeof(wchar_t));
    dest[length] = L'\0';
    return 0;
}

errno_t __cdecl wcscpy_s(wchar_t *dest, size_t size, const wchar_t *src)
{
    return wcsncpy_s(dest, size, src, size);
}

errno_t __cdecl mbstowcs_s(size_t *converted, wchar_t *dest, size_t size,
                           const char *src, size_t count)
{
    size_t limit, n;

    if (converted)
        *converted = 0;
    if (!src)
        return EINVAL;
    if (!dest)
    {
        n = mbstowcs(NULL, src, 0);
        if (n == (size_t)-1)
            return EILSEQ;
        if (converted)
            *converted = n + 1;
        return 0;
    }
    if (!size)
        return EINVAL;
    limit = (count == _TRUNCATE || count >= size) ? size - 1 : count;
    n = mbstowcs(dest, src, limit);
    if (n == (size_t)-1)
    {
        dest[0] = L'\0';
        return EILSEQ;
    }
    dest[n] = L'\0';
    if (converted)
        *converted = n + 1;
    return 0;
}

errno_t __cdecl wcstombs_s(size_t *converted, char *dest, size_t size,
                           const wchar_t *src, size_t count)
{
    size_t limit, n;

    if (converted)
        *converted = 0;
    if (!src)
        return EINVAL;
    if (!dest)
    {
        n = wcstombs(NULL, src, 0);
        if (n == (size_t)-1)
            return EILSEQ;
        if (converted)
            *converted = n + 1;
        return 0;
    }
    if (!size)
        return EINVAL;
    limit = (count == _TRUNCATE || count >= size) ? size - 1 : count;
    n = wcstombs(dest, src, limit);
    if (n == (size_t)-1)
    {
        dest[0] = '\0';
        return EILSEQ;
    }
    dest[n] = '\0';
    if (converted)
        *converted = n + 1;
    return 0;
}

errno_t __cdecl _sopen_s(int *handle, const char *path, int flags, int share, int mode)
{
    if (!handle)
        return EINVAL;
    *handle = _sopen(path, flags, share, mode);
    return *handle == -1 ? errno : 0;
}

/* Files on the card are far below 2 GB */
int __cdecl _fseeki64(FILE *stream, __int64 offset, int origin)
{
    if (offset > 0x7FFFFFFF || offset < -0x7FFFFFFF - 1)
    {
        errno = EINVAL;
        return -1;
    }
    return fseek(stream, (long)offset, origin);
}
