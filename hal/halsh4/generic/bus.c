/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Bus address translation
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Every Dreamcast device (Holly, AICA, G1/G2 buses, on-chip peripherals) is
 * memory mapped in the 29-bit physical address space: bus addresses are
 * physical addresses and there is no I/O port space.
 */

#include <hal.h>

BOOLEAN
NTAPI
HalTranslateBusAddress(
    _In_ INTERFACE_TYPE InterfaceType,
    _In_ ULONG BusNumber,
    _In_ PHYSICAL_ADDRESS BusAddress,
    _Inout_ PULONG AddressSpace,
    _Out_ PPHYSICAL_ADDRESS TranslatedAddress)
{
    UNREFERENCED_PARAMETER(BusNumber);

    /* Only the internal bus exists */
    if ((InterfaceType != Internal) && (InterfaceType != InterfaceTypeUndefined))
        return FALSE;

    /* Port I/O does not exist on SH-4 */
    if (*AddressSpace != 0)
        return FALSE;

    /* The physical address space is 29 bits wide */
    if (BusAddress.QuadPart > SH4_PHYS_MASK)
        return FALSE;

    *TranslatedAddress = BusAddress;
    return TRUE;
}

BOOLEAN
NTAPI
HalpFindBusAddressTranslation(
    _In_ PHYSICAL_ADDRESS BusAddress,
    _Inout_ PULONG AddressSpace,
    _Out_ PPHYSICAL_ADDRESS TranslatedAddress,
    _Inout_ PULONG_PTR Context,
    _In_ BOOLEAN NextBus)
{
    /* There is a single bus: only the first query can succeed */
    if (NextBus && (*Context != 0))
        return FALSE;

    *Context = 1;
    return HalTranslateBusAddress(Internal, 0, BusAddress, AddressSpace, TranslatedAddress);
}

/* EOF */
