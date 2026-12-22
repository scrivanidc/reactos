/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Build the LOADER_PARAMETER_BLOCK and start the kernel
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Does what FreeLoader does on other platforms: loads the kernel image
 * (ntoskrnl.exe, a PE image carried by the stub, see payload.S.in) at its
 * image base, lists it in the loaded module list, and describes the
 * machine: the physical memory map, the ARC configuration tree (here just
 * the display controller with its framebuffer), the initial thread and
 * process, and the boot stacks.
 *
 * Physical memory layout handed to the kernel:
 *   0x0C000000  boot ROM work area, IP.BIN        LoaderFirmwarePermanent
 *   0x0C00C000  shared user data .. PCR            LoaderStartupPcrPage
 *   0x0C010000  boot stub (loader block, stacks)   LoaderMemoryData
 *   ...         images carried by the stub         LoaderFirmwareTemporary
 *   ...         free                               LoaderFree
 *   0x0C400000  ntoskrnl.exe                       LoaderSystemCode
 *   ...         NLS tables (ANSI, OEM, case)       LoaderNlsData
 *   ...         SYSTEM hive                        LoaderRegistryData
 *   ...         free                               LoaderFree
 *
 * The SYSTEM hive comes from the boot disk, the SD card or the G1 ATA disk
 * (\ReactOS\System32\Config\SYSTEM, or SYSTEM.ALT when the last write of
 * SYSTEM did not complete), and the kernel then keeps every hive on that
 * disk up to date. Without a boot disk or a valid hive there, the stub
 * boots with the copy it carries, MININT: the hives stay in memory and
 * every change is lost (the LiveCD way).
 */

#include <ntifs.h>
#include <ndk/ntndk.h>
#include <arc/arc.h>
#include <drivers/bootvid/framebuf.h>
#include "dcldr.h"
#include "dcfat.h"
#include "sdspi.h"

/* Kernel entry point: KiSystemStartup (ntoskrnl/ke/sh4/boot.S) */
typedef
DECLSPEC_NORETURN
VOID
(NTAPI *PDC_KERNEL_ENTRY)(
    _In_ PLOADER_PARAMETER_BLOCK LoaderBlock);

/* payload.S and dcldr.ld */
extern UCHAR DcKernelImage[];
extern UCHAR DcKernelImageEnd[];
extern UCHAR DcNlsAnsi[];
extern UCHAR DcNlsAnsiEnd[];
extern UCHAR DcNlsOem[];
extern UCHAR DcNlsOemEnd[];
extern UCHAR DcNlsCase[];
extern UCHAR DcNlsCaseEnd[];
extern UCHAR DcSystemHive[];
extern UCHAR DcSystemHiveEnd[];
extern UCHAR DcPayloadStart[] __asm__("__payload_start");
extern UCHAR DcPayloadEnd[] __asm__("__payload_end");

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
static MEMORY_ALLOCATION_DESCRIPTOR DcMemoryDescriptors[10];
static NLS_DATA_BLOCK DcNlsData;
static ARC_DISK_INFORMATION DcArcDiskInformation;
static LDR_DATA_TABLE_ENTRY DcKernelEntry;
static LDR_DATA_TABLE_ENTRY DcHalEntry;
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
static CHAR DcArcCdromDevice[] = "multi(0)disk(0)cdrom(0)";
/* The boot disk (the SD card or the G1 ATA disk), booting from its first
   partition; the kernel finds the disk by the signature and checksum of
   its first sector */
static CHAR DcArcBootDisk[] = "multi(0)disk(0)rdisk(0)";
static CHAR DcArcBootPartition[] = "multi(0)disk(0)rdisk(0)partition(1)";
static PCHAR DcArcBootDevice = DcArcCdromDevice;
static ARC_DISK_SIGNATURE DcBootDiskSignature;
static BOOLEAN DcHaveBootDisk;
static CHAR DcNtBootPath[] = "\\ReactOS\\";
/* Kernel debugger output on the screen and on the SCIF; with the SD card
   on the SCIF, the serial port is not for debugging. MININT when the
   SYSTEM hive is the carried one: the registry hives are then opened
   read-only and kept in memory. */
static CHAR DcLoadOptions[] = "DEBUG DEBUGPORT=SCREEN DEBUGPORT=COM1 BAUDRATE=781250 SOS";
static CHAR DcLoadOptionsNoSerial[] = "DEBUG DEBUGPORT=SCREEN SOS";
static CHAR DcLoadOptionsVolatile[] = "DEBUG DEBUGPORT=SCREEN DEBUGPORT=COM1 BAUDRATE=781250 SOS MININT";
static CHAR DcLoadOptionsVolatileNoSerial[] = "DEBUG DEBUGPORT=SCREEN SOS MININT";
/* A plain boot: the kernel's boot logo and progress bar, debug output on
   the SCIF only (with the card on the SCIF, the text console stays: the
   screen is the only debug output then) */
static CHAR DcLoadOptionsLogo[] = "DEBUG DEBUGPORT=COM1 BAUDRATE=781250";
static CHAR DcLoadOptionsLogoVolatile[] = "DEBUG DEBUGPORT=COM1 BAUDRATE=781250 MININT";
static int DcVerbose = 1;
static ULONG DcSdPort;
/* First sector of the boot partition, 0 if none */
static ULONG DcBootPartitionStart;
/* Reads the boot disk; what it is, for the messages */
static DC_FAT_READ DcBootRead;
static const char *DcBootDiskName = "no disk";
/* The SYSTEM hive came from the boot disk */
static BOOLEAN DcHiveFromCard;

static WCHAR DcKernelFullName[] = L"\\SystemRoot\\system32\\ntoskrnl.exe";
static WCHAR DcKernelBaseName[] = L"ntoskrnl.exe";
static WCHAR DcHalFullName[] = L"\\SystemRoot\\system32\\hal.dll";
static WCHAR DcHalBaseName[] = L"hal.dll";

/* Where the kernel image was loaded */
static PUCHAR DcKernelBase;
static ULONG DcKernelSize;
static PDC_KERNEL_ENTRY DcKernelEntryPoint;

/* Where the NLS tables and the SYSTEM hive were copied */
static PUCHAR DcNlsBase;
static ULONG DcNlsSize;
static PUCHAR DcHiveBase;
static ULONG DcHiveSize;

DECLSPEC_NORETURN
static
VOID
DcFatal(
    _In_z_ PCSTR Message)
{
    DcConSetQuiet(0);
    DcConSetColors(DC_RGB(255, 255, 255), DC_RGB(160, 0, 0));
    DcPrintf("\nBoot loader error: %s\n", Message);
    for (;;);
}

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
    ULONG StubFirstPage = DC_PAGE(DcImageStart - (PCHAR)SH4_P1_BASE);
    ULONG PayloadFirstPage = DC_PAGE((PCHAR)DcPayloadStart - (PCHAR)SH4_P1_BASE);
    ULONG PayloadEndPage = DC_PAGE((PCHAR)DcPayloadEnd - (PCHAR)SH4_P1_BASE);
    ULONG KernelFirstPage = DC_PAGE(DcKernelBase - (PUCHAR)SH4_P1_BASE);
    ULONG KernelEndPage = DC_PAGE((DcKernelBase - (PUCHAR)SH4_P1_BASE) + DcKernelSize + PAGE_SIZE - 1);
    ULONG NlsFirstPage = DC_PAGE(DcNlsBase - (PUCHAR)SH4_P1_BASE);
    ULONG HiveFirstPage = DC_PAGE(DcHiveBase - (PUCHAR)SH4_P1_BASE);
    ULONG HiveEndPage = DC_PAGE((DcHiveBase - (PUCHAR)SH4_P1_BASE) + DcHiveSize + PAGE_SIZE - 1);
    ULONG EndPage = DC_PAGE(DC_RAM_PHYS_BASE + MemorySize);

    /* In ascending order, as the kernel expects */
    DcAddMemoryDescriptor(0, LoaderFirmwarePermanent, FirstPage, DC_FIRMWARE_PAGES);
    DcAddMemoryDescriptor(1, LoaderStartupPcrPage, FirstPage + DC_FIRMWARE_PAGES, DC_PCR_PAGES);
    DcAddMemoryDescriptor(2, LoaderMemoryData, StubFirstPage, PayloadFirstPage - StubFirstPage);
    DcAddMemoryDescriptor(3, LoaderFirmwareTemporary, PayloadFirstPage, PayloadEndPage - PayloadFirstPage);
    DcAddMemoryDescriptor(4, LoaderFree, PayloadEndPage, KernelFirstPage - PayloadEndPage);
    DcAddMemoryDescriptor(5, LoaderSystemCode, KernelFirstPage, KernelEndPage - KernelFirstPage);
    DcAddMemoryDescriptor(6, LoaderNlsData, NlsFirstPage, HiveFirstPage - NlsFirstPage);
    DcAddMemoryDescriptor(7, LoaderRegistryData, HiveFirstPage, HiveEndPage - HiveFirstPage);
    DcAddMemoryDescriptor(8, LoaderFree, HiveEndPage, EndPage - HiveEndPage);
}

static
PIMAGE_NT_HEADERS
DcImageNtHeaders(
    _In_ PVOID Image)
{
    PIMAGE_DOS_HEADER DosHeader = Image;
    PIMAGE_NT_HEADERS NtHeaders;

    if (DosHeader->e_magic != IMAGE_DOS_SIGNATURE)
        return NULL;

    NtHeaders = (PIMAGE_NT_HEADERS)((PUCHAR)Image + DosHeader->e_lfanew);
    if (NtHeaders->Signature != IMAGE_NT_SIGNATURE)
        return NULL;

    return NtHeaders;
}

/* Runs from uncached P2: the instruction cache cannot be invalidated by code
   it holds */
__attribute__((noinline))
static
VOID
DcInvalidateIcacheUncached(VOID)
{
    *(volatile ULONG *)SH4_REG_CCR |= SH4_CCR_ICI;

    /* At least 8 instructions before going back to P1 */
    __asm__ __volatile__("nop; nop; nop; nop; nop; nop; nop; nop");
}

/* Write the loaded code to memory and drop stale instructions */
static
VOID
DcSyncInstructionCache(
    _In_ PVOID Start,
    _In_ ULONG Size)
{
    ULONG_PTR Line = (ULONG_PTR)Start & ~(SH4_CACHE_LINE_SIZE - 1);
    ULONG_PTR End = (ULONG_PTR)Start + Size;

    for (; Line < End; Line += SH4_CACHE_LINE_SIZE)
        __asm__ __volatile__("ocbwb @%0" : : "r"(Line) : "memory");

    ((VOID (*)(VOID))SH4_P2((ULONG_PTR)DcInvalidateIcacheUncached))();
}

/*
 * Load ntoskrnl.exe at its image base. The image is linked there, so its
 * base relocations are not needed.
 */
static
VOID
DcLoadKernelImage(VOID)
{
    PUCHAR File = DcKernelImage;
    PIMAGE_NT_HEADERS NtHeaders = DcImageNtHeaders(File);
    PIMAGE_SECTION_HEADER Section;
    PUCHAR Base;
    ULONG Size, Length, i;

    if (!NtHeaders)
        DcFatal("ntoskrnl.exe is not a PE image");
    if ((NtHeaders->FileHeader.Machine != IMAGE_FILE_MACHINE_SH3) &&
        (NtHeaders->FileHeader.Machine != IMAGE_FILE_MACHINE_SH4))
        DcFatal("ntoskrnl.exe is not an SH image");

    Base = (PUCHAR)NtHeaders->OptionalHeader.ImageBase;
    Size = NtHeaders->OptionalHeader.SizeOfImage;
    if ((Base < DcPayloadEnd) ||
        (Base + Size > (PUCHAR)SH4_P1(DC_RAM_PHYS_BASE + DcLoaderBlock.u.Sh4.PhysicalMemorySize)))
        DcFatal("ntoskrnl.exe image base overlaps the boot stub");

    DcPrintf("Loading ntoskrnl.exe at %p (%u KB)...\n", Base, Size / 1024);

    /* Headers, then each section; uninitialized data stays zero */
    memset(Base, 0, Size);
    memcpy(Base, File, NtHeaders->OptionalHeader.SizeOfHeaders);
    Section = IMAGE_FIRST_SECTION(NtHeaders);
    for (i = 0; i < NtHeaders->FileHeader.NumberOfSections; i++, Section++)
    {
        Length = Section->SizeOfRawData;
        if (Section->Misc.VirtualSize && (Length > Section->Misc.VirtualSize))
            Length = Section->Misc.VirtualSize;
        if (Section->VirtualAddress + Length > Size)
            DcFatal("ntoskrnl.exe has a section outside its image");
        if (Length)
            memcpy(Base + Section->VirtualAddress, File + Section->PointerToRawData, Length);
    }

    DcSyncInstructionCache(Base, Size);

    DcKernelBase = Base;
    DcKernelSize = Size;
    DcKernelEntryPoint = (PDC_KERNEL_ENTRY)(Base + NtHeaders->OptionalHeader.AddressOfEntryPoint);
}

/* Copy a carried file to page-aligned memory, return the next free page */
static
PUCHAR
DcCopyFile(
    _In_ PUCHAR Destination,
    _In_ PUCHAR Start,
    _In_ PUCHAR End,
    _Out_ PVOID *Copy)
{
    ULONG Size = (ULONG)(End - Start);

    memcpy(Destination, Start, Size);
    *Copy = Destination;
    return Destination + ROUND_TO_PAGES(Size);
}

/* Hive base block fields (sdk/lib/cmlib/hivedata.h, HBASE_BLOCK) */
#define DC_HIVE_BLOCK_SIZE      0x1000
#define DC_HIVE_SIGNATURE       0x66676572      /* "regf" */
#define DC_HIVE_BOOT_RECOVER    0xFFC           /* HBASE_BLOCK.BootRecover */

/* As HvpVerifyHiveHeader: a primary hive whose last write completed; the
   size the hive takes, 0 if it is not one */
static
ULONG
DcCheckHive(
    _In_ PUCHAR Hive,
    _In_ ULONG FileSize)
{
    PULONG Header = (PULONG)Hive;
    ULONG Sum = 0, Length, i;

    for (i = 0; i < 127; i++)
        Sum ^= Header[i];
    if (Sum == (ULONG)-1)
        Sum = (ULONG)-2;
    if (Sum == 0)
        Sum = 1;

    Length = Header[10];                        /* Length */
    if (Header[0] != DC_HIVE_SIGNATURE ||
        Header[1] != Header[2] ||               /* Sequence1, Sequence2 */
        Header[5] != 1 || Header[6] < 3 ||      /* Major, Minor */
        Header[7] != 0 ||                       /* Type: primary */
        Header[8] != 1 ||                       /* Format: memory */
        Header[11] != 1 ||                      /* Cluster */
        Header[127] != Sum ||                   /* CheckSum */
        !Length || (Length % DC_HIVE_BLOCK_SIZE) ||
        Length > FileSize - DC_HIVE_BLOCK_SIZE)
    {
        return 0;
    }
    return DC_HIVE_BLOCK_SIZE + Length;
}

/* Read one hive file of the boot disk to Destination; its size, 0 if it is
   missing or not a complete primary hive. Only the hive is read: the file
   can be much larger (the kernel never makes a hive file smaller), and
   only the hive has to fit below Limit. */
static
ULONG
DcReadCardHive(
    _In_ PCSTR Path,
    _In_ PUCHAR Destination,
    _In_ PUCHAR Limit)
{
    DC_FAT_FILE File;
    ULONG Size;

    if (DcFatOpen(Path, &File) != 0)
    {
        DcPrintf("%s: %s\n", Path, DcFatError());
        return 0;
    }
    if (File.Size < DC_HIVE_BLOCK_SIZE || (ULONG)(Limit - Destination) < DC_HIVE_BLOCK_SIZE)
    {
        DcPrintf("%s: size %u\n", Path, File.Size);
        return 0;
    }
    if (DcFatRead(&File, Destination, DC_HIVE_BLOCK_SIZE) != 0)
    {
        DcPrintf("%s: %s\n", Path, DcFatError());
        return 0;
    }
    Size = DcCheckHive(Destination, File.Size);
    if (!Size)
    {
        DcPrintf("%s: incomplete or not a hive\n", Path);
        return 0;
    }
    if (Size > (ULONG)(Limit - Destination))
    {
        DcPrintf("%s: hive of %u KB, room for %u KB\n", Path, Size / 1024,
                 (ULONG)(Limit - Destination) / 1024);
        return 0;
    }
    if (DcFatRead(&File, Destination, Size) != 0)
    {
        DcPrintf("%s: %s\n", Path, DcFatError());
        return 0;
    }
    return Size;
}

/*
 * The SYSTEM hive of the boot disk. The kernel writes SYSTEM, then SYSTEM.ALT
 * (its copy), so when SYSTEM was left half written, SYSTEM.ALT holds the
 * state before; the kernel is then told to write SYSTEM out in full (it
 * does that for a hive the loader recovered).
 */
static
ULONG
DcLoadCardHive(
    _In_ PUCHAR Destination,
    _In_ PUCHAR Limit)
{
    ULONG Size;

    if (!DcBootPartitionStart || !DcBootRead)
        return 0;
    if (DcFatMount(DcBootRead, DcBootPartitionStart) != 0)
    {
        DcPrintf("Boot partition: %s\n", DcFatError());
        return 0;
    }

    Size = DcReadCardHive("ReactOS\\System32\\Config\\SYSTEM", Destination, Limit);
    if (Size)
    {
        *(PULONG)(Destination + DC_HIVE_BOOT_RECOVER) = 0;     /* HBOOT_NO_BOOT_RECOVER */
        return Size;
    }

    Size = DcReadCardHive("ReactOS\\System32\\Config\\SYSTEM.ALT", Destination, Limit);
    if (Size)
    {
        /* HBOOT_BOOT_RECOVERED_BY_HIVE_LOG: the value the kernel checks */
        *(PULONG)(Destination + DC_HIVE_BOOT_RECOVER) = 1;
        DcPrintf("SYSTEM hive taken from SYSTEM.ALT\n");
    }
    return Size;
}

/*
 * The NLS tables go right after the kernel image in one LoaderNlsData
 * block (as with NTLDR: ANSI, OEM and case tables, each page-aligned), the
 * SYSTEM hive after them.
 */
static
VOID
DcLoadBootData(VOID)
{
    PUCHAR Next = DcKernelBase + ROUND_TO_PAGES(DcKernelSize);
    PVOID Hive;

    DcNlsBase = Next;
    Next = DcCopyFile(Next, DcNlsAnsi, DcNlsAnsiEnd, &DcNlsData.AnsiCodePageData);
    Next = DcCopyFile(Next, DcNlsOem, DcNlsOemEnd, &DcNlsData.OemCodePageData);
    Next = DcCopyFile(Next, DcNlsCase, DcNlsCaseEnd, &DcNlsData.UnicodeCodePageData);
    DcNlsSize = (ULONG)(Next - DcNlsBase);

    /* The boot disk's hive, or the carried one; keep half of the memory free */
    DcHiveBase = Next;
    DcHiveSize = DcLoadCardHive(Next, (PUCHAR)SH4_P1(DC_RAM_PHYS_BASE +
                                                     DcLoaderBlock.u.Sh4.PhysicalMemorySize / 2));
    DcHiveFromCard = (DcHiveSize != 0);
    if (DcHiveFromCard)
    {
        Next += ROUND_TO_PAGES(DcHiveSize);
    }
    else
    {
        DcHiveSize = (ULONG)(DcSystemHiveEnd - DcSystemHive);
        Next = DcCopyFile(Next, DcSystemHive, DcSystemHiveEnd, &Hive);
    }

    if (Next > (PUCHAR)SH4_P1(DC_RAM_PHYS_BASE + DcLoaderBlock.u.Sh4.PhysicalMemorySize))
        DcFatal("not enough memory for the boot data");

    DcPrintf("NLS tables: %u KB, SYSTEM hive: %u KB, %s%s\n", DcNlsSize / 1024, DcHiveSize / 1024,
             DcHiveFromCard ? "registry kept, from the " : "carried (MININT, registry not kept)",
             DcHiveFromCard ? DcBootDiskName : "");

    DcLoaderBlock.NlsData = &DcNlsData;

    /* The disk signature list: the boot disk, if any */
    InitializeListHead(&DcArcDiskInformation.DiskSignatureListHead);
    if (DcHaveBootDisk)
    {
        InsertTailList(&DcArcDiskInformation.DiskSignatureListHead,
                       &DcBootDiskSignature.ListEntry);
    }
    DcLoaderBlock.ArcDiskInformation = &DcArcDiskInformation;
    DcLoaderBlock.RegistryBase = DcHiveBase;
    DcLoaderBlock.RegistryLength = DcHiveSize;
}

void DcLdrSetSdPort(int Port)
{
    DcSdPort = (ULONG)Port;
}

void DcLdrSetVerbose(int Verbose)
{
    DcVerbose = Verbose;
}

/* The disk drivers (dcsd, dcg1) number the primary partitions that are in
   use and not extended from 1, in table order: the system boots from the
   first one */
uint32_t DcLdrFirstPartition(const uint8_t *MasterBootRecord)
{
    const UCHAR *Entry;
    ULONG i;

    if (MasterBootRecord[510] != 0x55 || MasterBootRecord[511] != 0xAA)
        return 0;
    for (i = 0; i < 4; i++)
    {
        Entry = &MasterBootRecord[446 + i * 16];
        if (Entry[4] && Entry[4] != 0x05 && Entry[4] != 0x0F && Entry[4] != 0x85)
            return Entry[8] | (Entry[9] << 8) | (Entry[10] << 16) | ((ULONG)Entry[11] << 24);
    }
    return 0;
}

void DcLdrSetBootDisk(const uint8_t *MasterBootRecord, DC_FAT_READ Read, const char *Name)
{
    ULONG CheckSum = 0, i;

    DcBootRead = Read;
    DcBootDiskName = Name;
    DcArcBootDevice = DcArcCdromDevice;
    DcBootPartitionStart = 0;

    /* The kernel matches the disk by its signature and by this checksum:
       the 32-bit sum of the first sector, negated */
    for (i = 0; i < 512; i += 4)
    {
        CheckSum += MasterBootRecord[i] | (MasterBootRecord[i + 1] << 8) |
                    (MasterBootRecord[i + 2] << 16) | ((ULONG)MasterBootRecord[i + 3] << 24);
    }

    DcBootDiskSignature.Signature = MasterBootRecord[440] | (MasterBootRecord[441] << 8) |
                                    (MasterBootRecord[442] << 16) |
                                    ((ULONG)MasterBootRecord[443] << 24);
    DcBootDiskSignature.ArcName = DcArcBootDisk;
    DcBootDiskSignature.CheckSum = ~CheckSum + 1;
    DcBootDiskSignature.ValidPartitionTable = TRUE;
    DcHaveBootDisk = TRUE;

    DcBootPartitionStart = DcLdrFirstPartition(MasterBootRecord);
    if (DcBootPartitionStart)
        DcArcBootDevice = DcArcBootPartition;
}

static
VOID
DcInitUnicodeString(
    _Out_ PUNICODE_STRING String,
    _In_ PWSTR Buffer,
    _In_ ULONG Size)
{
    String->Buffer = Buffer;
    String->MaximumLength = (USHORT)Size;
    String->Length = (USHORT)(Size - sizeof(WCHAR));
}

/* List an image in the loaded module list */
static
VOID
DcAddLoadedModule(
    _Out_ PLDR_DATA_TABLE_ENTRY Entry,
    _In_ PWSTR FullName,
    _In_ ULONG FullNameSize,
    _In_ PWSTR BaseName,
    _In_ ULONG BaseNameSize,
    _In_ ULONG Flags)
{
    PIMAGE_NT_HEADERS NtHeaders = DcImageNtHeaders(DcKernelBase);

    Entry->DllBase = DcKernelBase;
    Entry->EntryPoint = (PVOID)DcKernelEntryPoint;
    Entry->SizeOfImage = DcKernelSize;
    Entry->CheckSum = NtHeaders->OptionalHeader.CheckSum;
    Entry->Flags = Flags;
    Entry->LoadCount = 1;
    DcInitUnicodeString(&Entry->FullDllName, FullName, FullNameSize);
    DcInitUnicodeString(&Entry->BaseDllName, BaseName, BaseNameSize);
    InsertTailList(&DcLoaderBlock.LoadOrderListHead, &Entry->InLoadOrderLinks);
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
    LoaderBlock->u.Sh4.PhysicalMemorySize = MemorySize;

    /* The kernel image holds the HAL as well (one image for now) */
    DcLoadKernelImage();
    DcAddLoadedModule(&DcKernelEntry,
                      DcKernelFullName, sizeof(DcKernelFullName),
                      DcKernelBaseName, sizeof(DcKernelBaseName),
                      LDRP_ENTRY_PROCESSED);
    DcAddLoadedModule(&DcHalEntry,
                      DcHalFullName, sizeof(DcHalFullName),
                      DcHalBaseName, sizeof(DcHalBaseName),
                      LDRP_IMAGE_DLL | LDRP_ENTRY_PROCESSED);
    DcLoadBootData();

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
    if (DcSdPort == DC_SD_PORT_SCIF)
        LoaderBlock->LoadOptions = DcHiveFromCard ? DcLoadOptionsNoSerial : DcLoadOptionsVolatileNoSerial;
    else if (DcVerbose)
        LoaderBlock->LoadOptions = DcHiveFromCard ? DcLoadOptions : DcLoadOptionsVolatile;
    else
        LoaderBlock->LoadOptions = DcHiveFromCard ? DcLoadOptionsLogo : DcLoadOptionsLogoVolatile;

    DcLoaderExtension.Size = sizeof(LOADER_PARAMETER_EXTENSION);
    DcLoaderExtension.MajorVersion = 5;
    DcLoaderExtension.MinorVersion = 2;

    /* Pages from physical 0 to the end of the boot images (KSEG0_BASE +
       physical address, as on x86; the kernel sizes its boot image area
       from it) */
    DcLoaderExtension.LoaderPagesSpanned =
        DC_PAGE((DcHiveBase - (PUCHAR)SH4_P1_BASE) + DcHiveSize + PAGE_SIZE - 1);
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
    /* The kernel echoes its phase 0 messages on the stub's console only on
       the text screen (not over the clean one) */
    if (DcVerbose || DcSdPort == DC_SD_PORT_SCIF)
        LoaderBlock->u.Sh4.EarlyConsolePutChar = (ULONG)(ULONG_PTR)DcConPutChar;
    LoaderBlock->u.Sh4.SdPort = DcSdPort;

    DcPrintf("Starting the kernel at %p\n", DcKernelEntryPoint);
    DcKernelEntryPoint(LoaderBlock);
}

/* EOF */
