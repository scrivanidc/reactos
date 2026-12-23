/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Data imported from ntoskrnl by drivers loaded from disk
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Forced-included (-include) into kernel modules other than ntoskrnl.exe
 * itself (win32k...). sh-elf GCC ignores __declspec(dllimport), so a driver
 * referring to an exported variable directly would need the variable in its
 * own image. Each name below becomes (*__imp_Name): the header declarations
 * then declare __imp_Name, the import address table slot that
 * boot/sh4/pe/gen-idata.py defines, and every use reads the variable
 * through it, as dllimport does.
 *
 * The object types the WDK headers already redirect with
 * __CREATE_NTOS_DATA_IMPORT_ALIAS (PsProcessType...) are not listed: their
 * declarations name the slot itself.
 */

#pragma once

#define ExDesktopObjectType         (*__imp_ExDesktopObjectType)
#define ExWindowStationObjectType   (*__imp_ExWindowStationObjectType)
#define KeNumberProcessors          (*__imp_KeNumberProcessors)
#define KeTickCount                 (*__imp_KeTickCount)
#define LpcPortObjectType           (*__imp_LpcPortObjectType)
#define MmHighestUserAddress        (*__imp_MmHighestUserAddress)
#define MmSystemRangeStart          (*__imp_MmSystemRangeStart)
#define MmUserProbeAddress          (*__imp_MmUserProbeAddress)
#define PsJobType                   (*__imp_PsJobType)
#define SeExports                   (*__imp_SeExports)
