#
# msvcrt.dll for SH-4: the C runtime of the programs built so far (cmd.exe)
#
# The string, memory, conversion and formatting routines are ntdll's
# (forwarders). msvcrt_sh4.c has the heap, errno, the directory routines
# and the stdio subset; the full Wine-based msvcrt (dll/win32/msvcrt) is
# not built. Add an entry here when a program needs one more.
#

# Heap
@ cdecl malloc(long)
@ cdecl free(ptr)
@ cdecl realloc(ptr long)
@ cdecl calloc(long long)

# errno
@ cdecl _errno()

# Directories and drives
@ cdecl _getdrive()
@ cdecl _wchdir(wstr)
@ cdecl _wgetcwd(wstr long)
@ cdecl _wgetdcwd(long wstr long)

# stdio: read-only text files, no pipes
@ cdecl _wfopen(wstr wstr)
@ cdecl fclose(ptr)
@ cdecl fgetws(ptr long ptr)
@ cdecl _wpopen(wstr wstr)
@ cdecl _pclose(ptr)

# Strings
@ cdecl _wcsdup(wstr)
@ cdecl _wcsnset(wstr long long)
@ cdecl wcstok(wstr wstr)
@ cdecl vswprintf(ptr wstr ptr)
# The name the headers give it before NT6 (see msvcrt.spec)
@ cdecl _vswprintf(ptr wstr ptr) vswprintf
@ cdecl rand()
@ cdecl srand(long)

# From ntdll
@ cdecl _itow(long ptr long) ntdll._itow
@ varargs _snprintf(ptr long str) ntdll._snprintf
@ varargs _snwprintf(ptr long wstr) ntdll._snwprintf
@ cdecl _vsnprintf(ptr long str ptr) ntdll._vsnprintf
@ cdecl _vsnwprintf(ptr long wstr ptr) ntdll._vsnwprintf
@ cdecl _wcsicmp(wstr wstr) ntdll._wcsicmp
@ cdecl _wcslwr(wstr) ntdll._wcslwr
@ cdecl _wcsnicmp(wstr wstr long) ntdll._wcsnicmp
@ cdecl _wcsupr(wstr) ntdll._wcsupr
@ cdecl _wtoi(wstr) ntdll._wtoi
@ cdecl _wtol(wstr) ntdll._wtol
@ cdecl bsearch(ptr ptr long long ptr) ntdll.bsearch
@ cdecl isalnum(long) ntdll.isalnum
@ cdecl isalpha(long) ntdll.isalpha
@ cdecl iswctype(long long) ntdll.iswctype
@ cdecl memchr(ptr long long) ntdll.memchr
@ cdecl memcmp(ptr ptr long) ntdll.memcmp
@ cdecl memcpy(ptr ptr long) ntdll.memcpy
@ cdecl memmove(ptr ptr long) ntdll.memmove
@ cdecl memset(ptr long long) ntdll.memset
@ cdecl qsort(ptr long long ptr) ntdll.qsort
@ varargs sprintf(ptr str) ntdll.sprintf
@ cdecl strchr(str long) ntdll.strchr
@ cdecl strcmp(str str) ntdll.strcmp
@ cdecl strcpy(ptr str) ntdll.strcpy
@ cdecl strcspn(str str) ntdll.strcspn
@ cdecl strlen(str) ntdll.strlen
@ varargs swprintf(ptr wstr) ntdll.swprintf
@ cdecl towlower(long) ntdll.towlower
@ cdecl towupper(long) ntdll.towupper
@ cdecl wcscat(wstr wstr) ntdll.wcscat
@ cdecl wcschr(wstr long) ntdll.wcschr
@ cdecl wcscmp(wstr wstr) ntdll.wcscmp
@ cdecl wcscpy(ptr wstr) ntdll.wcscpy
@ cdecl wcscspn(wstr wstr) ntdll.wcscspn
@ cdecl wcslen(wstr) ntdll.wcslen
@ cdecl wcsncat(wstr wstr long) ntdll.wcsncat
@ cdecl wcsncmp(wstr wstr long) ntdll.wcsncmp
@ cdecl wcsncpy(ptr wstr long) ntdll.wcsncpy
@ cdecl wcspbrk(wstr wstr) ntdll.wcspbrk
@ cdecl wcsrchr(wstr long) ntdll.wcsrchr
@ cdecl wcsspn(wstr wstr) ntdll.wcsspn
@ cdecl wcsstr(wstr wstr) ntdll.wcsstr
@ cdecl wcstol(wstr ptr long) ntdll.wcstol
@ cdecl wcstoul(wstr ptr long) ntdll.wcstoul
