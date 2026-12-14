/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Machine-dependent registry configuration
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Fills HARDWARE\DESCRIPTION\System\CentralProcessor and
 * FloatingPointProcessor, like the x86 version does from CPUID. The
 * Dreamcast CPU is fixed: a Hitachi SH7091 (SH-4) at 200 MHz with its FPU.
 * smss builds the PROCESSOR_IDENTIFIER environment variable from these keys.
 */

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

#define CMP_SH4_IDENTIFIER          "SH-4 SH7091"
#define CMP_SH4_FPU_IDENTIFIER      "SH-4 FPU"
#define CMP_SH4_VENDOR_IDENTIFIER   L"Hitachi"
#define CMP_SH4_SYSTEM_IDENTIFIER   L"Sega Dreamcast"
#define CMP_SH4_MHZ                 200

static
NTSTATUS
CmpSh4CreateProcessorNode(
    _In_ HANDLE SystemHandle,
    _In_ CONFIGURATION_TYPE Type,
    _In_ ULONG Number,
    _In_ PCHAR Identifier,
    _Inout_ PUSHORT IndexTable,
    _Out_ PHANDLE KeyHandle)
{
    CONFIGURATION_COMPONENT_DATA ConfigData;

    RtlZeroMemory(&ConfigData, sizeof(ConfigData));
    ConfigData.ComponentEntry.Class = ProcessorClass;
    ConfigData.ComponentEntry.Type = Type;
    ConfigData.ComponentEntry.Key = Number;
    ConfigData.ComponentEntry.AffinityMask = AFFINITY_MASK(Number);
    ConfigData.ComponentEntry.Identifier = Identifier;
    ConfigData.ComponentEntry.IdentifierLength = (ULONG)strlen(Identifier) + 1;

    return CmpInitializeRegistryNode(&ConfigData,
                                     SystemHandle,
                                     KeyHandle,
                                     InterfaceTypeUndefined,
                                     0xFFFFFFFF,
                                     IndexTable);
}

NTSTATUS
NTAPI
CmpInitializeMachineDependentConfiguration(IN PLOADER_PARAMETER_BLOCK LoaderBlock)
{
    UNICODE_STRING KeyName, ValueName;
    OBJECT_ATTRIBUTES ObjectAttributes;
    HANDLE SystemHandle, KeyHandle;
    USHORT IndexTable[MaximumType + 1] = {0};
    static CHAR CpuIdentifier[] = CMP_SH4_IDENTIFIER;
    static CHAR FpuIdentifier[] = CMP_SH4_FPU_IDENTIFIER;
    static WCHAR VendorIdentifier[] = CMP_SH4_VENDOR_IDENTIFIER;
    static WCHAR SystemIdentifier[] = CMP_SH4_SYSTEM_IDENTIFIER;
    ULONG Disposition, Mhz = CMP_SH4_MHZ, i;
    NTSTATUS Status;

    UNREFERENCED_PARAMETER(LoaderBlock);

    /* Open the hardware description key */
    RtlInitUnicodeString(&KeyName,
                         L"\\Registry\\Machine\\Hardware\\Description\\System");
    InitializeObjectAttributes(&ObjectAttributes,
                               &KeyName,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                               NULL,
                               NULL);
    Status = NtOpenKey(&SystemHandle, KEY_READ | KEY_WRITE, &ObjectAttributes);
    if (!NT_SUCCESS(Status))
    {
        /* The loader gave no hardware tree: nothing to add to, not fatal */
        DPRINT1("Cannot open %wZ: 0x%lx\n", &KeyName, Status);
        return STATUS_SUCCESS;
    }

    /* The machine, as System Properties shows it when there is no SMBIOS
       (a PC's "AT/AT COMPATIBLE") */
    RtlInitUnicodeString(&ValueName, L"Identifier");
    NtSetValueKey(SystemHandle,
                  &ValueName,
                  0,
                  REG_SZ,
                  SystemIdentifier,
                  sizeof(SystemIdentifier));

    /* Create the CPU key, unless the loader already described the CPUs */
    RtlInitUnicodeString(&KeyName, L"CentralProcessor");
    InitializeObjectAttributes(&ObjectAttributes,
                               &KeyName,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                               SystemHandle,
                               NULL);
    Status = NtCreateKey(&KeyHandle,
                         KEY_READ | KEY_WRITE,
                         &ObjectAttributes,
                         0,
                         NULL,
                         0,
                         &Disposition);
    if (!NT_SUCCESS(Status))
    {
        NtClose(SystemHandle);
        return Status;
    }
    NtClose(KeyHandle);

    if (Disposition != REG_CREATED_NEW_KEY)
    {
        NtClose(SystemHandle);
        return STATUS_SUCCESS;
    }

    /* Configuration data buffer for cmconfig.c */
    CmpConfigurationData = ExAllocatePoolWithTag(PagedPool,
                                                 CmpConfigurationAreaSize,
                                                 TAG_CM);
    if (!CmpConfigurationData)
    {
        NtClose(SystemHandle);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    for (i = 0; i < (ULONG)KeNumberProcessors; i++)
    {
        /* CentralProcessor\i */
        Status = CmpSh4CreateProcessorNode(SystemHandle,
                                           CentralProcessor,
                                           i,
                                           CpuIdentifier,
                                           IndexTable,
                                           &KeyHandle);
        if (!NT_SUCCESS(Status))
            break;

        RtlInitUnicodeString(&ValueName, L"VendorIdentifier");
        NtSetValueKey(KeyHandle,
                      &ValueName,
                      0,
                      REG_SZ,
                      VendorIdentifier,
                      sizeof(VendorIdentifier));

        RtlInitUnicodeString(&ValueName, L"~MHz");
        NtSetValueKey(KeyHandle, &ValueName, 0, REG_DWORD, &Mhz, sizeof(Mhz));
        NtClose(KeyHandle);

        /* FloatingPointProcessor\i */
        Status = CmpSh4CreateProcessorNode(SystemHandle,
                                           FloatingPointProcessor,
                                           i,
                                           FpuIdentifier,
                                           IndexTable,
                                           &KeyHandle);
        if (!NT_SUCCESS(Status))
            break;
        NtClose(KeyHandle);
    }

    if (!NT_SUCCESS(Status))
        DPRINT1("Cannot describe the processors: 0x%lx\n", Status);

    ExFreePoolWithTag(CmpConfigurationData, TAG_CM);
    CmpConfigurationData = NULL;
    NtClose(SystemHandle);
    return Status;
}

/* EOF */
