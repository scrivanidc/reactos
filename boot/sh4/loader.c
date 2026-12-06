/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Build the LOADER_PARAMETER_BLOCK and start the kernel
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Phase 1b links the kernel into the boot image, so "loading" it only means
 * describing the machine the way FreeLoader does on other platforms: the
 * physical memory map, the ARC configuration tree (here just the display
 * controller with its framebuffer), the initial thread and process, and
 * the boot stacks.
 */

#include <ntifs.h>
#include <ndk/ntndk.h>
#include <arc/arc.h>
#include <drivers/bootvid/framebuf.h>
#include "dcldr.h"

/* ntoskrnl/ke/sh4/boot.S */
DECLSPEC_NORETURN
VOID
NTAPI
KiSystemStartup(
    _In_ PLOADER_PARAMETER_BLOCK LoaderBlock);

#define DC_STACK_SIZE   KERNEL_STACK_SIZE
#define DC_PAGE(Physical) ((ULONG)(Physical) >> PAGE_SHIFT)

/* Pages below the boot image (0x0C000000-0x0C00FFFF) */
#define DC_FIRMWARE_PAGES   12  /* Boot ROM work area and IP.BIN */
#define DC_PCR_PAGES        4   /* KUSER_SHARED_DATA (0xC00C) .. KPCR (0xC00F) */

C_ASSERT(KI_USER_SHARED_DATA == SH4_P1(DC_RAM_PHYS_BASE + (DC_FIRMWARE_PAGES * PAGE_SIZE)));
C_ASSERT(KIP0PCRADDRESS == SH4_P1(DC_RAM_PHYS_BASE + ((DC_FIRMWARE_PAGES + DC_PCR_PAGES - 1) * PAGE_SIZE)));

/* Configuration data of the display controller: resource list with the
   video RAM, followed by the framebuffer description */
typedef struct _DC_DISPLAY_CONFIGURATION_DATA
{
    CM_PARTIAL_RESOURCE_LIST List;
    CM_PARTIAL_RESOURCE_DESCRIPTOR DeviceSpecific;
    CM_FRAMEBUF_DEVICE_DATA Framebuffer;
} DC_DISPLAY_CONFIGURATION_DATA;

C_ASSERT(FIELD_OFFSET(DC_DISPLAY_CONFIGURATION_DATA, DeviceSpecific) ==
         FIELD_OFFSET(CM_PARTIAL_RESOURCE_LIST, PartialDescriptors[1]));

static LOADER_PARAMETER_BLOCK DcLoaderBlock;
static LOADER_PARAMETER_EXTENSION DcLoaderExtension;
static MEMORY_ALLOCATION_DESCRIPTOR DcMemoryDescriptors[4];
static CONFIGURATION_COMPONENT_DATA DcSystemComponent;
static CONFIGURATION_COMPONENT_DATA DcDisplayComponent;
static DC_DISPLAY_CONFIGURATION_DATA DcDisplayData;
static ETHREAD DcInitialThread;
static EPROCESS DcInitialProcess;
static UCHAR DcKernelStack[DC_STACK_SIZE] __attribute__((aligned(PAGE_SIZE)));
static UCHAR DcInterruptStack[DC_STACK_SIZE] __attribute__((aligned(PAGE_SIZE)));
static UCHAR DcPanicStack[DC_STACK_SIZE] __attribute__((aligned(PAGE_SIZE)));
/* 16 KB alignment gives the page directory cache color 0, the color of its
   self-mapped address PDE_BASE (0xC0300000) */
static MMPTE DcPageDirectory[PAGE_SIZE / sizeof(MMPTE)] __attribute__((aligned(4 * PAGE_SIZE)));

static CHAR DcSystemIdentifier[] = "Sega Dreamcast";
static CHAR DcDisplayIdentifier[] = "PowerVR2 (Holly) framebuffer";
static CHAR DcArcBootDevice[] = "multi(0)disk(0)cdrom(0)";
static CHAR DcNtBootPath[] = "\\ReactOS\\";
static CHAR DcLoadOptions[] = "";

static
VOID
DcAddMemoryDescriptor(
    _In_ ULONG Index,
    _In_ TYPE_OF_MEMORY Type,
    _In_ ULONG BasePage,
    _In_ ULONG PageCount)
{
    PMEMORY_ALLOCATION_DESCRIPTOR Descriptor = &DcMemoryDescriptors[Index];

    Descriptor->MemoryType = Type;
    Descriptor->BasePage = BasePage;
    Descriptor->PageCount = PageCount;
    InsertTailList(&DcLoaderBlock.MemoryDescriptorListHead, &Descriptor->ListEntry);
}

static
VOID
DcBuildMemoryMap(
    _In_ ULONG MemorySize)
{
    ULONG FirstPage = DC_PAGE(DC_RAM_PHYS_BASE);
    ULONG ImageFirstPage = DC_PAGE(DcImageStart - (PCHAR)SH4_P1_BASE);
    ULONG ImageEndPage = DC_PAGE((DcImageEnd - (PCHAR)SH4_P1_BASE) + PAGE_SIZE - 1);
    ULONG EndPage = DC_PAGE(DC_RAM_PHYS_BASE + MemorySize);

    DcAddMemoryDescriptor(0, LoaderFirmwarePermanent, FirstPage, DC_FIRMWARE_PAGES);
    DcAddMemoryDescriptor(1, LoaderStartupPcrPage, FirstPage + DC_FIRMWARE_PAGES, DC_PCR_PAGES);
    DcAddMemoryDescriptor(2, LoaderSystemCode, ImageFirstPage, ImageEndPage - ImageFirstPage);
    DcAddMemoryDescriptor(3, LoaderFree, ImageEndPage, EndPage - ImageEndPage);
}

/*
 * Initial page directory, as NT loaders provide it: empty except for the
 * self map, so the page tables appear at PTE_BASE (0xC0000000) once the
 * kernel turns translation on. Kernel images stay in untranslated P1.
 */
static
ULONG
DcBuildPageDirectory(VOID)
{
    ULONG Physical = (ULONG)(ULONG_PTR)DcPageDirectory & SH4_PHYS_MASK;
    PMMPTE SelfMap = &DcPageDirectory[PTE_BASE >> PDI_SHIFT];

    SelfMap->u.Long = 0;
    SelfMap->u.Hard.Valid = 1;
    SelfMap->u.Hard.Write = 1;          /* Kernel read/write, no user access */
    SelfMap->u.Hard.Dirty = 1;
    SelfMap->u.Hard.Cached = 0;         /* Page tables are accessed uncached */
    SelfMap->u.Hard.Global = 1;         /* Same in every address space */
    SelfMap->u.Hard.Size0 = 1;          /* 4 KB page */
    SelfMap->u.Hard.PageFrameNumber = Physical >> PAGE_SHIFT;

    return Physical;
}

static
VOID
DcBuildConfigurationTree(
    _In_ const DC_VIDEO_MODE *Mode)
{
    PCONFIGURATION_COMPONENT System = &DcSystemComponent.ComponentEntry;
    PCONFIGURATION_COMPONENT Display = &DcDisplayComponent.ComponentEntry;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR VideoRam = &DcDisplayData.List.PartialDescriptors[0];
    PCM_FRAMEBUF_DEVICE_DATA Framebuffer = &DcDisplayData.Framebuffer;

    /* Root of the tree */
    System->Class = SystemClass;
    System->Type = MaximumType;
    System->Version = 1;
    System->Identifier = DcSystemIdentifier;
    System->IdentifierLength = sizeof(DcSystemIdentifier);
    DcSystemComponent.Child = &DcDisplayComponent;

    /* The display controller sits directly under the root: no bus adapter,
       so its addresses are used without translation */
    Display->Class = ControllerClass;
    Display->Type = DisplayController;
    Display->Flags = Output | ConsoleOut;
    Display->Version = 1;
    Display->Identifier = DcDisplayIdentifier;
    Display->IdentifierLength = sizeof(DcDisplayIdentifier);
    Display->ConfigurationDataLength = sizeof(DcDisplayData);
    DcDisplayComponent.Parent = &DcSystemComponent;
    DcDisplayComponent.ConfigurationData = &DcDisplayData;

    /* Resource list version 1.2 = framebuffer configuration data */
    DcDisplayData.List.Version = 1;
    DcDisplayData.List.Revision = 2;
    DcDisplayData.List.Count = 2;

    VideoRam->Type = CmResourceTypeMemory;
    VideoRam->ShareDisposition = CmResourceShareDeviceExclusive;
    VideoRam->Flags = CM_RESOURCE_MEMORY_READ_WRITE;
    VideoRam->u.Memory.Start.QuadPart = PVR_VRAM_PHYS_BASE;
    VideoRam->u.Memory.Length = PVR_VRAM_SIZE;

    DcDisplayData.DeviceSpecific.Type = CmResourceTypeDeviceSpecific;
    DcDisplayData.DeviceSpecific.ShareDisposition = CmResourceShareUndetermined;
    DcDisplayData.DeviceSpecific.u.DeviceSpecificData.DataSize = sizeof(CM_FRAMEBUF_DEVICE_DATA);

    Framebuffer->Version = 2;
    Framebuffer->Revision = 0;
    Framebuffer->FrameBufferOffset = Mode->FrameBufferPhys - PVR_VRAM_PHYS_BASE;
    Framebuffer->ScreenWidth = Mode->Width;
    Framebuffer->ScreenHeight = Mode->Height;
    Framebuffer->PixelsPerScanLine = Mode->Pitch / Mode->BytesPerPixel;
    Framebuffer->BitsPerPixel = Mode->BytesPerPixel * 8;
    Framebuffer->PixelMasks.RedMask = 0x00FF0000;
    Framebuffer->PixelMasks.GreenMask = 0x0000FF00;
    Framebuffer->PixelMasks.BlueMask = 0x000000FF;
    Framebuffer->PixelMasks.ReservedMask = 0xFF000000;
}

void DcLdrStartKernel(const DC_VIDEO_MODE *Mode, uint32_t MemorySize, uint32_t BootRomVbr)
{
    PLOADER_PARAMETER_BLOCK LoaderBlock = &DcLoaderBlock;

    InitializeListHead(&LoaderBlock->LoadOrderListHead);
    InitializeListHead(&LoaderBlock->MemoryDescriptorListHead);
    InitializeListHead(&LoaderBlock->BootDriverListHead);

    DcBuildMemoryMap(MemorySize);
    DcBuildConfigurationTree(Mode);

    LoaderBlock->KernelStack = (ULONG_PTR)&DcKernelStack[DC_STACK_SIZE];
    LoaderBlock->Thread = (ULONG_PTR)&DcInitialThread;
    LoaderBlock->Process = (ULONG_PTR)&DcInitialProcess;
    LoaderBlock->Prcb = (ULONG_PTR)&((PKIPCR)KIP0PCRADDRESS)->PrcbData;
    LoaderBlock->ConfigurationRoot = &DcSystemComponent;
    LoaderBlock->ArcBootDeviceName = DcArcBootDevice;
    LoaderBlock->ArcHalDeviceName = DcArcBootDevice;
    LoaderBlock->NtBootPathName = DcNtBootPath;
    LoaderBlock->NtHalPathName = DcNtBootPath;
    LoaderBlock->LoadOptions = DcLoadOptions;

    DcLoaderExtension.Size = sizeof(LOADER_PARAMETER_EXTENSION);
    DcLoaderExtension.MajorVersion = 5;
    DcLoaderExtension.MinorVersion = 2;
    LoaderBlock->Extension = &DcLoaderExtension;

    LoaderBlock->u.Sh4.InterruptStack = (ULONG)&DcInterruptStack[DC_STACK_SIZE];
    LoaderBlock->u.Sh4.PanicStack = (ULONG)&DcPanicStack[DC_STACK_SIZE];
    LoaderBlock->u.Sh4.FirstLevelDcacheSize = 16 * 1024;
    LoaderBlock->u.Sh4.FirstLevelDcacheFillSize = SH4_CACHE_LINE_SIZE;
    LoaderBlock->u.Sh4.FirstLevelIcacheSize = 8 * 1024;
    LoaderBlock->u.Sh4.FirstLevelIcacheFillSize = SH4_CACHE_LINE_SIZE;
    LoaderBlock->u.Sh4.PhysicalMemorySize = MemorySize;
    LoaderBlock->u.Sh4.VideoCable = (ULONG)Mode->Cable;
    LoaderBlock->u.Sh4.BootRomVbr = BootRomVbr;
    LoaderBlock->u.Sh4.PageDirectory = DcBuildPageDirectory();

    KiSystemStartup(LoaderBlock);
}

/* EOF */
