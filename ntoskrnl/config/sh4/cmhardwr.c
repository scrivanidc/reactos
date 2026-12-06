/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Machine-dependent registry configuration
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The x86 version fills HARDWARE\DESCRIPTION\System\CentralProcessor from
 * CPUID. The SH-4 has nothing to probe; the processor keys come later with
 * the rest of the Dreamcast hardware description.
 */

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

NTSTATUS
NTAPI
CmpInitializeMachineDependentConfiguration(IN PLOADER_PARAMETER_BLOCK LoaderBlock)
{
    UNREFERENCED_PARAMETER(LoaderBlock);
    return STATUS_SUCCESS;
}

/* EOF */
