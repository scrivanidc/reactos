/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The POSIX names doomgeneric uses that the C runtime spells
 *              its own way (included before every Doom source file)
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

#ifndef _SH4_DOOMCOMPAT_H_
#define _SH4_DOOMCOMPAT_H_

#include <string.h>

#define strcasecmp _stricmp
#define strncasecmp _strnicmp

#endif /* _SH4_DOOMCOMPAT_H_ */
