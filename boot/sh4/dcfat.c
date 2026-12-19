/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Read-only FAT16/FAT32 file reading for the boot stub
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Just what the stub needs to load the registry hives the system keeps on
 * its disk (\ReactOS\System32\Config), the SD card or the G1 ATA disk:
 * the boot sector, directories and cluster chains. Names are matched by
 * their short (8.3) entry only, which every component of those paths has;
 * long names are skipped.
 */

#include "dcldr.h"
#include "dcfat.h"

#define DC_FAT_SECTOR_SIZE      512
#define DC_FAT_ENTRY_SIZE       32
#define DC_FAT_ATTR_VOLUME_ID   0x08
#define DC_FAT_ATTR_DIRECTORY   0x10
#define DC_FAT_ATTR_LONG_NAME   0x0F

static uint8_t DcFatSector[DC_FAT_SECTOR_SIZE] __attribute__((aligned(4)));
static uint32_t DcFatCachedSector = 0xFFFFFFFF;
static const char *DcFatLastError = "not mounted";
static DC_FAT_READ DcFatReadSectors;

static struct
{
    int Fat32;
    uint32_t SectorsPerCluster;
    uint32_t FatStart;              /* Disk sectors */
    uint32_t RootStart;             /* FAT16: the fixed root directory */
    uint32_t RootSectors;
    uint32_t RootCluster;           /* FAT32 */
    uint32_t DataStart;
    uint32_t ClusterCount;
} DcFat;

static uint16_t DcFatRead16(const uint8_t *Data)
{
    return (uint16_t)(Data[0] | (Data[1] << 8));
}

static uint32_t DcFatRead32(const uint8_t *Data)
{
    return Data[0] | (Data[1] << 8) | (Data[2] << 16) | ((uint32_t)Data[3] << 24);
}

static int DcFatFail(const char *Error)
{
    DcFatLastError = Error;
    return -1;
}

const char *DcFatError(void)
{
    return DcFatLastError;
}

/* One sector into DcFatSector */
static int DcFatLoadSector(uint32_t Sector)
{
    if (Sector == DcFatCachedSector)
        return 0;
    DcFatCachedSector = 0xFFFFFFFF;
    if (DcFatReadSectors(Sector, 1, DcFatSector) != 0)
        return DcFatFail("disk read error");
    DcFatCachedSector = Sector;
    return 0;
}

int DcFatMount(DC_FAT_READ Read, uint32_t FirstSector)
{
    uint32_t BytesPerSector, ReservedSectors, FatCount, RootEntries;
    uint32_t TotalSectors, FatSectors, DataSectors;

    DcFatReadSectors = Read;
    DcFatCachedSector = 0xFFFFFFFF;
    if (DcFatLoadSector(FirstSector) != 0)
        return -1;
    if (DcFatSector[510] != 0x55 || DcFatSector[511] != 0xAA)
        return DcFatFail("no boot sector");

    BytesPerSector = DcFatRead16(&DcFatSector[11]);
    DcFat.SectorsPerCluster = DcFatSector[13];
    ReservedSectors = DcFatRead16(&DcFatSector[14]);
    FatCount = DcFatSector[16];
    RootEntries = DcFatRead16(&DcFatSector[17]);
    TotalSectors = DcFatRead16(&DcFatSector[19]);
    if (!TotalSectors)
        TotalSectors = DcFatRead32(&DcFatSector[32]);
    FatSectors = DcFatRead16(&DcFatSector[22]);
    if (!FatSectors)
        FatSectors = DcFatRead32(&DcFatSector[36]);

    if (BytesPerSector != DC_FAT_SECTOR_SIZE || !DcFat.SectorsPerCluster ||
        (DcFat.SectorsPerCluster & (DcFat.SectorsPerCluster - 1)) ||
        !ReservedSectors || !FatCount || !FatSectors || !TotalSectors)
    {
        return DcFatFail("not a FAT volume");
    }

    DcFat.FatStart = FirstSector + ReservedSectors;
    DcFat.RootStart = DcFat.FatStart + FatCount * FatSectors;
    DcFat.RootSectors = (RootEntries * DC_FAT_ENTRY_SIZE + DC_FAT_SECTOR_SIZE - 1) / DC_FAT_SECTOR_SIZE;
    DcFat.DataStart = DcFat.RootStart + DcFat.RootSectors;
    DataSectors = TotalSectors - (ReservedSectors + FatCount * FatSectors + DcFat.RootSectors);
    DcFat.ClusterCount = DataSectors / DcFat.SectorsPerCluster;

    /* The FAT type follows from the cluster count alone */
    if (DcFat.ClusterCount < 4085)
        return DcFatFail("FAT12 volume");
    DcFat.Fat32 = (DcFat.ClusterCount >= 65525);
    DcFat.RootCluster = DcFat.Fat32 ? DcFatRead32(&DcFatSector[44]) : 0;
    if (DcFat.Fat32 && DcFat.RootCluster < 2)
        return DcFatFail("bad FAT32 root");

    DcFatLastError = "";
    return 0;
}

/* The next cluster of a chain, or 0 at its end or on an error */
static uint32_t DcFatNextCluster(uint32_t Cluster)
{
    uint32_t Offset = Cluster * (DcFat.Fat32 ? 4 : 2);
    uint32_t Next;

    if (DcFatLoadSector(DcFat.FatStart + Offset / DC_FAT_SECTOR_SIZE) != 0)
        return 0;
    if (DcFat.Fat32)
    {
        Next = DcFatRead32(&DcFatSector[Offset % DC_FAT_SECTOR_SIZE]) & 0x0FFFFFFF;
        if (Next >= 0x0FFFFFF7)
            return 0;
    }
    else
    {
        Next = DcFatRead16(&DcFatSector[Offset % DC_FAT_SECTOR_SIZE]);
        if (Next >= 0xFFF7)
            return 0;
    }
    if (Next < 2 || Next >= DcFat.ClusterCount + 2)
        return 0;
    return Next;
}

static uint32_t DcFatClusterSector(uint32_t Cluster)
{
    return DcFat.DataStart + (Cluster - 2) * DcFat.SectorsPerCluster;
}

/* "SYSTEM.ALT" -> "SYSTEM  ALT", upper case; 0 if it is no 8.3 name */
static int DcFatShortName(const char *Component, unsigned Length, char Name[11])
{
    unsigned i, Out = 0, Limit = 8;
    char c;

    for (i = 0; i < 11; i++)
        Name[i] = ' ';
    for (i = 0; i < Length; i++)
    {
        c = Component[i];
        if (c == '.')
        {
            /* One dot, not first: the extension follows */
            if (Limit == 11 || i == 0)
                return 0;
            Out = 8;
            Limit = 11;
            continue;
        }
        /* At most 8 name and 3 extension characters */
        if (Out >= Limit)
            return 0;
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
        Name[Out++] = c;
    }
    return Length > 0;
}

/* Look for Name in a directory: the FAT16 root (Cluster 0) or a cluster
   chain. 0 and the entry's cluster, size and attributes on success. */
static int DcFatFindEntry(uint32_t Cluster, const char Name[11],
                          uint32_t *EntryCluster, uint32_t *EntrySize, uint8_t *Attributes)
{
    uint32_t Sector, SectorCount, i, Entry;
    const uint8_t *Data;
    int FixedRoot = (Cluster == 0);

    for (;;)
    {
        Sector = FixedRoot ? DcFat.RootStart : DcFatClusterSector(Cluster);
        SectorCount = FixedRoot ? DcFat.RootSectors : DcFat.SectorsPerCluster;
        for (i = 0; i < SectorCount; i++)
        {
            if (DcFatLoadSector(Sector + i) != 0)
                return -1;
            for (Entry = 0; Entry < DC_FAT_SECTOR_SIZE; Entry += DC_FAT_ENTRY_SIZE)
            {
                Data = &DcFatSector[Entry];
                if (Data[0] == 0x00)
                    return DcFatFail("file not found");
                if (Data[0] == 0xE5 || Data[11] == DC_FAT_ATTR_LONG_NAME ||
                    (Data[11] & DC_FAT_ATTR_VOLUME_ID))
                {
                    continue;
                }
                if (memcmp(Data, Name, 11) != 0)
                    continue;
                *EntryCluster = DcFatRead16(&Data[26]);
                if (DcFat.Fat32)
                    *EntryCluster |= (uint32_t)DcFatRead16(&Data[20]) << 16;
                *EntrySize = DcFatRead32(&Data[28]);
                *Attributes = Data[11];
                return 0;
            }
        }
        if (FixedRoot)
            return DcFatFail("file not found");
        Cluster = DcFatNextCluster(Cluster);
        if (!Cluster)
            return DcFatFail("file not found");
    }
}

int DcFatOpen(const char *Path, DC_FAT_FILE *File)
{
    uint32_t Cluster = DcFat.Fat32 ? DcFat.RootCluster : 0;
    uint32_t Size = 0;
    uint8_t Attributes = DC_FAT_ATTR_DIRECTORY;
    const char *End;
    char Name[11];

    while (*Path == '\\')
        Path++;
    while (*Path)
    {
        if (!(Attributes & DC_FAT_ATTR_DIRECTORY))
            return DcFatFail("not a directory");
        for (End = Path; *End && *End != '\\'; End++)
            ;
        if (!DcFatShortName(Path, (unsigned)(End - Path), Name))
            return DcFatFail("not a short name");
        if (DcFatFindEntry(Cluster, Name, &Cluster, &Size, &Attributes) != 0)
            return -1;
        /* A subdirectory pointing at the root has cluster 0 */
        if (!Cluster && (Attributes & DC_FAT_ATTR_DIRECTORY) && DcFat.Fat32)
            Cluster = DcFat.RootCluster;
        Path = End;
        while (*Path == '\\')
            Path++;
    }
    if (Attributes & DC_FAT_ATTR_DIRECTORY)
        return DcFatFail("is a directory");

    File->FirstCluster = Cluster;
    File->Size = Size;
    return 0;
}

int DcFatRead(const DC_FAT_FILE *File, void *Buffer, uint32_t Size)
{
    uint8_t *Out = Buffer;
    uint32_t Cluster = File->FirstCluster;
    uint32_t ClusterBytes = DcFat.SectorsPerCluster * DC_FAT_SECTOR_SIZE;
    uint32_t Whole;

    if (Size > File->Size)
        Size = File->Size;
    while (Size)
    {
        if (Cluster < 2 || Cluster >= DcFat.ClusterCount + 2)
            return DcFatFail("broken cluster chain");

        /* Whole sectors straight to the buffer, a last partial one through
           the sector buffer */
        Whole = (Size >= ClusterBytes) ? DcFat.SectorsPerCluster : Size / DC_FAT_SECTOR_SIZE;
        if (Whole && DcFatReadSectors(DcFatClusterSector(Cluster), Whole, Out) != 0)
            return DcFatFail("disk read error");
        Out += Whole * DC_FAT_SECTOR_SIZE;
        Size -= Whole * DC_FAT_SECTOR_SIZE;
        if (Size && Size < DC_FAT_SECTOR_SIZE)
        {
            if (DcFatLoadSector(DcFatClusterSector(Cluster) + Whole) != 0)
                return -1;
            memcpy(Out, DcFatSector, Size);
            Size = 0;
        }
        if (Size)
            Cluster = DcFatNextCluster(Cluster);
    }
    return 0;
}

/* EOF */
