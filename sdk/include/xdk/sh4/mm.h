$if (_NTDDK_)
/** Memory layout for SH-4 (Sega Dreamcast) **/
/* Two-level page tables with 4 KB pages, self-mapped at the start of P3
   (same layout as i386 without PAE). The TLB is refilled by software from
   these tables. See PORTING-SH4.md. */

#define PTI_SHIFT 12
#define PDI_SHIFT 22
#define PDE_BASE 0xC0300000
#define PTE_BASE 0xC0000000
#define PDE_TOP  0xC0300FFF
#define PTE_TOP  0xC03FFFFF

extern NTKERNELAPI PVOID MmHighestUserAddress;
extern NTKERNELAPI PVOID MmSystemRangeStart;
extern NTKERNELAPI ULONG MmUserProbeAddress;

#define MM_HIGHEST_USER_ADDRESS MmHighestUserAddress
#define MM_SYSTEM_RANGE_START MmSystemRangeStart
#if defined(_LOCAL_COPY_USER_PROBE_ADDRESS_)
#define MM_USER_PROBE_ADDRESS _LOCAL_COPY_USER_PROBE_ADDRESS_
extern ULONG _LOCAL_COPY_USER_PROBE_ADDRESS_;
#else
#define MM_USER_PROBE_ADDRESS MmUserProbeAddress
#endif

#define MM_LOWEST_USER_ADDRESS (PVOID)0x10000

/* P1: physical memory, cached, untranslated (like MIPS KSEG0) */
#define MM_KSEG0_BASE       0x80000000
/* P3 ends where the on-chip control area (P4) begins */
#define MM_SYSTEM_SPACE_END 0xDFFFFFFF

$endif /* _NTDDK_ */
