# ReactOS on the Sega Dreamcast (Hitachi SH-4)

Experimental port of ReactOS to the Sega Dreamcast. This file records the
design decisions and the current state; update it with every phase.

Target hardware: SH7091 (SH-4, 200 MHz, little endian, no SH-4A atomics),
16 MB main RAM, PowerVR2 (Holly) with 8 MB VRAM, and the **G1 ATA mod** (an IDE
disk or an SSD through an IDE-to-SATA adapter) for system files and the
paging file. The G1 ATA driver will use DMA only.

## Phases

| Phase | Goal | State |
|---|---|---|
| 1a | Boot stub: takeover, 640x480x32 framebuffer, diagnostic text | done (Flycast) |
| 1b | Port the NT headers to SH-4; stub hands a `LOADER_PARAMETER_BLOCK` to `KiSystemStartup`; the stock `lfbbvid` boot video driver prints | done (Flycast); SCIF debug output at 57600 (8N1) |
| 2a | Exceptions and interrupts (trap frames), IRQL in the HAL, TMU clock | done (Flycast) |
| 2b | MMU on: page tables, TLB refill, cache colors | done (console only: Flycast has no MMU emulation here) |
| 2c | Link the generic kernel (Ke, Rtl, Ex, Mm, Ob...) and run KiInitializeKernel | done (console): executive phases 0 and 1, threads, clock, paged pool; stops with INACCESSIBLE_BOOT_DEVICE (no disk driver yet) |
| 3a | SD card on the SCI port, disk driver, FAT file system | done (console): built-in SD disk driver (read-only, polled SPI) and fastfat mount the card; `PsLocateSystemDll` opens and reads `\ReactOS\System32\ntdll.dll`. Later: writes, DMA |
| 3b | G1 ATA DMA driver (IDE disk or SSD) under the same disk stack, paging file | |
| 4 | Native user mode: ntdll, smss and a native program from the SD card | done (console): smss initializes the session and starts `dchello.exe`, which keeps running |
| 5 | Win32 base: kernel32, csrss with basesrv | done (console): csrss runs with basesrv; `dcwin32.exe`, a Win32 program, is the initial command and passes its kernel32 tests (files, threads, `CreateProcess`, system messages, locale tables) |
| 6 | Minimal GUI (win32k + framebuffer display driver + Maple input) | next |

## Toolchain

* Compiler: `sh-elf-gcc` (the KallistiOS toolchain, GCC 15).
* PE linking: binutils built with `--target=sh-pe --enable-targets=sh-elf`.
  Its `ld` links the ELF objects from `sh-elf-gcc` into valid `pei-shl` images
  with base relocations. Input archives are ELF: pass `-b elf32-shl` before
  them, or `ld` does not search them.
* Known gaps:
  * `ld` has no DLL support for SH: it ignores `.def` files, builds no
    export table and makes no import libraries (`dlltool` has no SH machine
    either). The export and import directories are generated as assembly
    instead (`boot/sh4/ntos/gen-edata.cmake` for the kernel, `boot/sh4/pe`
    for user mode, see "User-mode images").
  * Archive members holding only weak definitions (the GUID libraries, where
    `selectany` becomes `weak`) are not pulled in: link them whole.
  * `sh-elf-gcc` ignores `__declspec(dllimport)`: a data import must be
    written as `*__imp_<name>` in the source, as `ndk/rtltypes.h` does for
    `NlsMbCodePageTag` on SH. Functions need nothing (thunks, see below).
  * The PE machine field is `IMAGE_FILE_MACHINE_SH3` (0x1A2), not SH4
    (0x1A6): the loader accepts it, and kernel32 maps it to
    `PROCESSOR_ARCHITECTURE_SHX`.
  * No stack probing: GCC has no `_chkstk` for SH, so a stack frame larger
    than a page skips the guard page. The kernel grows the stack instead
    (see "User stacks").
* `windres`/`windmc` could not derive the architecture from the `pe-shl`
  target name; `sdk/tools/sh4/binutils-shl-arch.patch` fixes that and
  `sdk/tools/sh4/build-sh4pe-binutils.sh` rebuilds the tools reproducibly.
  `sh-pe-windres` compiles the `.rc` files, with `sh-elf-gcc` (and
  `sh4gcc.h`) as its preprocessor.
* Mandatory flags: `-ml -m4-single -matomic-model=soft-gusa -fshort-wchar`
  plus `-include sdk/include/reactos/sh4/sh4gcc.h`, which supplies what MinGW
  GCC predefines (`_WIN32`, `__stdcall`, `__declspec`...). See
  `toolchain-sh4.cmake`.
* sh-elf GCC aligns 64-bit integers to 4 bytes inside structures, MSVC to 8.
  `LONGLONG`/`ULONGLONG` (ntbasedef.h) and `LONG64`/`INT64`/`ULONG64`/
  `DWORD64`/`UINT64` (basetsd.h) carry `__aligned__(8)` on SH so the NT
  structure layouts hold (`LARGE_INTEGER` inherits it). A macro on `__int64`
  itself does not work: GCC rejects alignment attributes on parameters.
* Building the root project:

  ```
  cmake -S . -B ../reactos-dc-build/sh4 -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE=$PWD/toolchain-sh4.cmake -DARCH=sh4 \
        -DCDI4DC=<path to cdi4dc> -DDC_OUTPUT_DIR=<output folder>
  ninja -C ../reactos-dc-build/sh4 dcldr       # boot stub
  ninja -C ../reactos-dc-build/sh4 cdi         # bootable CDI
  ```

  With `ARCH=sh4` the root CMakeLists only adds the components ported so far.

## Architecture references

The ARM port of ReactOS is incomplete (its kernel is not even built by CI), so
each area borrows from the closest existing design:

* **i386**: memory manager, 2-level page tables with 4 KB pages, address-space
  split at 0x80000000, frame-based SEH.
* **amd64**: modern, GCC-maintained kernel code (`ke/`) for startup, context
  switching and traps.
* **ARM**: memory-mapped HAL without port I/O, IRQL 0-15.
* **NT for MIPS** (outside ReactOS): software-refilled TLB, an unmapped cached
  kernel segment, virtually indexed cache with page colors.

## Key design decisions

* **Address space.** Kernel images live in P1 (0x8C000000+, cached, no TLB
  entries needed; the UTLB has only 64 entries). P3 (0xC0000000-0xDFFFFFFF,
  512 MB) holds the mapped system space: the self-mapped page tables at
  0xC0000000 (as on i386), pools and system PTEs. P4 (0xE0000000+) is control
  registers, so everything i386 puts above 0xE0000000 moves into P3.
* **TLB.** The SH-4 has no hardware page walker: a short assembly TLB-miss
  handler walks the in-memory page tables.
* **Cache aliasing.** The 16 KB operand cache is indexed with virtual address
  bits 13:5 and tagged with physical addresses: mappings of one page share
  their lines only if they agree on bits 13:12, the cache color (P1 uses the
  physical color). Page tables are always accessed uncached: every PDE (which
  maps a page table into the self map) is written with Cached = 0, and the
  TLB-miss handler walks the tables through P2 (TTB holds the P2 address of
  the page directory). Any other mapping whose color differs from its page's
  is made uncached after the page's lines are written back and dropped
  (`MiSh4PrepareValidPte`, called by `MI_WRITE_VALID_PTE` and friends). ARM3
  runs with 4 page colors, and allocations whose address is known ask for its
  color (more call sites to convert later), so this fallback stays rare.
* **Instruction cache.** It is not coherent with the operand cache and is
  physically tagged, so code written by the CPU needs a write-back and an
  invalidation. `MiSh4PrepareValidPte` does both whenever a user page is
  mapped or its protection changes (image pages the kernel read or copied,
  pages ntdll relocated through a writable view); `KeFlushIoBuffers` does it
  for programmed I/O reads; `KeSweepICache` (`NtFlushInstructionCache`)
  flushes the whole operand cache when given no address.
* **Kernel stacks in P1.** The exception entry writes the trap frame on the
  kernel stack with SR.BL set, where a TLB miss resets the CPU, so kernel
  stacks are physically contiguous pages used through P1 (the KSEG0 idea of
  NT on MIPS; `mm/ARM3/procsup.c`). Large (GUI) stacks are committed in full;
  there is no guard page. `KeSwitchKernelStack` copies the stack for GUI
  threads; the system service dispatcher reloads its trap frame afterwards.
* **IRQL.** `SR.IMASK` is the hardware IRQL: IRQL 3-15 map 1:1 to IMASK, and
  PASSIVE/APC/DISPATCH run with IMASK 0 and pending software interrupts kept in
  the PCR. Values follow ARM: CLOCK 13, IPI 14, PROFILE/HIGH 15. `SR.BL` is
  never used for masking (a TLB miss with BL set resets the CPU).
* **Atomics.** User-mode code uses GCC gUSA sequences
  (`-matomic-model=soft-gusa`); the kernel rolls interrupted sequences back
  and implements the 64-bit compare-exchange (`trapa #0x21`). Kernel-mode
  code uses `-matomic-model=soft-imask` (interrupts masked around the
  sequence), so R15 is always a valid stack pointer when a trap arrives.
* **Kernel-mode ABI.** The kernel runs with the FPU disabled (SR.FD), so
  user FPU state can be switched lazily and any stray FPU use traps. GCC
  otherwise emits FPU instructions in integer code (FPU registers as spill
  space, FPU argument registers saved by variadic functions, FPSCR precision
  switches around calls), and this toolchain has no `-m4-nofpu` multilib.
  Kernel modules are therefore built with
  `-m4-single-only -mrenesas -ffixed-fr0 ... -ffixed-fr15 -ffixed-fpul`,
  which leaves no FPU instruction at all (checked on the image). The kernel
  and user mode never call each other directly, so their ABIs may differ;
  `double` is 4 bytes in kernel mode, so structures shared with user mode
  must not contain floating point fields.
* **Traps** (`ntoskrnl/ke/sh4/trap.S`). Every vector saves a complete
  `KTRAP_FRAME` (user traps switch to `KIPCR.InitialKernelStack`), returns to
  register bank 0 with exceptions unblocked, IMASK 15 and FD set, and calls
  `KiSh4ExceptionDispatch` or `KiSh4InterruptDispatch`. Interrupt routines
  live in `KIPCR.InterruptRoutine[]` (as on NT/MIPS) and call
  `HalBeginSystemInterrupt`/`HalEndSystemInterrupt`.
* **Clock.** TMU0 at 100 Hz, CLOCK_LEVEL (13), calling `KeUpdateSystemTime`.
* **Fixed addresses.** KPCR at 0x8C00F000 (P1, uniprocessor). Its first field
  is the SR.IMASK value for the current IRQL, read by `_enable()`.
  `KUSER_SHARED_DATA` must use a physical page whose bits 12-13 match its user
  address 0x7FFE0000.
* **GBR.** Points to an `NT_TIB` in both modes, like `fs` on i386: the TEB in
  user mode, the PCR `NtTib` in kernel mode (loaded by the trap entry). The
  SEH registration list is `((PNT_TIB)GBR)->ExceptionList` everywhere and
  kernel `NtCurrentTeb()` reads `PCR->NtTib.Self`.
* **SEH.** Frame-based like i386 (`excpt.h`, `CONTEXT` without unwind
  tables); `RtlDispatchException`/`RtlUnwind` come from `rtl/i386/except.c`
  (`RtlUnwind` gets its context from an assembly wrapper). PSEH: see below.
* **Context switch** (`ke/sh4/ctxswitch.S`, `thrdini.c`). As on i386: the
  preserved registers (R8-R14, MACH, MACL, PR) go in a switch frame, C code
  does the rest. The FPU is switched lazily: the first FPU instruction of a
  user thread traps (SR.FD) and loads its state (`exp.c`).
* **System services.** `trapa #0x20` with the service number in R0; R4-R7
  and the caller's stack hold the arguments (Renesas ABI). Kernel `Zw*`
  stubs (`ke/sh4/zw.S`) use the same path.
* **Breakpoints without a debugger.** There is no kernel debugger transport
  for SH-4 yet: a kernel-mode breakpoint (failed ASSERT) is printed with its
  caller and execution continues (`KI_SH4_CONTINUE_AFTER_BREAKPOINT`); a bug
  check stays on its screen.
* **PTE format** (`sdk/include/ndk/sh4/mmtypes.h`). The low bits of a valid
  PTE match the PTEL register so the TLB-miss handler copies it with one
  mask; `Dirty` is the PTEL D bit, so the first write to a clean page traps
  and gives dirty tracking. `Accessed` is maintained by the refill handler.
  The Valid bit is bit 8 in every PTE format.
* **KPRCB/KIPCR** (`sdk/include/ndk/sh4/ketypes.h`). The KPRCB follows the
  i386 NT 5.2 layout the generic kernel code expects; KIPCR (public KPCR
  plus PRCB, 0xA98 bytes) fits in the PCR page.
* **CONTEXT** is modeled on the Windows CE SHx layout.
* **Serial ports.** SCIF (the serial connector) carries debug output
  (`DbgPrint`, later the kernel debugger); the SD card uses the SCI port.
  The BBA is reserved for network loading (dcload-ip) and network debugging.
* **Kernel image** (`boot/sh4/ntos`). The generic kernel, `ke/sh4`, the HAL
  and the unchanged `lfbbvid` are linked by the sh-pe `ld` into one PE image,
  `ntoskrnl.exe`, at 0x8C400000 (P1), with the exports of the three modules
  (one image avoids data imports between them for now). The loaded module
  list names it twice, as `ntoskrnl.exe` and `hal.dll`.
* **Boot stub** (`boot/sh4`). An ELF loaded by the boot ROM at 0x8C010000.
  It carries `ntoskrnl.exe`, the NLS tables (generated by `txt2nls`) and a
  SYSTEM hive (`mkhive`, from `hivesys.inf` and `livecd.inf`) at the end of
  its image (`payload.S`), loads the kernel at its base, copies the NLS
  tables and the hive after it, and fills the `LOADER_PARAMETER_BLOCK`
  (memory map, ARC tree whose display controller carries a
  `CM_FRAMEBUF_DEVICE_DATA`, loaded modules, initial thread/process, stacks,
  `u.Sh4`). The memory the stub's payload occupies goes back to the system.
  Until the boot video driver owns the display, the kernel's serial output
  is echoed on the stub's framebuffer console (`u.Sh4.EarlyConsolePutChar`),
  so early messages and bug checks show without a serial cable.
* **Built-in boot drivers.** The stub loads no driver images, so the boot
  disk drivers are linked into `ntoskrnl.exe` and `IopInitializeBootDrivers`
  starts them with `IoCreateDriver`, next to RAW: fastfat (unchanged, its
  `DriverEntry` renamed `FatDriverEntry`) and the SD card driver. Such drivers
  call the exported names as if they imported them, so `gen-edata.cmake` also
  emits the import pointers of the data exports (`__imp_Name`) and
  `aliases.ld`, which `PROVIDE`s every export whose name differs from its
  symbol (`ExRaiseStatus=RtlRaiseStatus`).
* **SD card** (`drivers/storage/dcsd`). `sdspi.c` drives the card in SPI mode
  over the SCI in clocked synchronous mode (bytes bit-reversed: the SCI is
  LSB first; card select on PA7; 312.5 kHz to initialize, 12.5 MHz after);
  the stub and the kernel both build it. `dcsd.c` is a legacy disk driver:
  `\Device\Harddisk0\DR0` (`Partition0`) and one `PartitionN` per primary
  partition. It stores the data through the P1 alias of the MDL pages, the
  color every cached mapping shares, then writes it back. When the card has
  an MBR, the stub lists it in `ArcDiskInformation` (signature and negated
  checksum of sector 0) and boots from `multi(0)disk(0)rdisk(0)partition(1)`.
  The stub's report stays on screen for 10 seconds (TMU2) before the kernel
  takes the display over.
* **Alignment fixup** (`ke/sh4/align.c`). GCC has no `__unaligned`, so code
  reading through `UNALIGNED` pointers does word/longword accesses at odd
  addresses, which the SH-4 rejects. As NT did on MIPS and Alpha, the
  address error handler emulates every `MOV.W`/`MOV.L` form byte by byte
  (also in a delay slot, emulating the branch) and resumes.
* **SEH** (`sdk/lib/pseh/sh4`). The i386 GCC PSEH2, frame based: the
  registration list is `NT_TIB.ExceptionList` at GBR in both modes, and
  `RtlDispatchException`/`RtlUnwind` are the i386 ones. Filters and
  `__finally` bodies are GCC nested functions, called with their static
  chain (r3) read from their trampoline, which never runs (so
  `__ic_invalidate` is a no-op); the `__except` entry works like
  setjmp/longjmp over r8-r14, r15, MACH and MACL. G++ has no nested
  functions: C++ code keeps the dummy PSEH. System services run with an
  empty chain; `KiExceptionExit` (NtContinue, NtRaiseException) restores
  it from the trap frame like `KiServiceExit2` on i386, or a kernel-mode
  `RtlUnwind` would resume with no handlers. A boot self-test
  (`ke/sh4/sehtest.c`) checks five cases in phase 1.
* **Caches.** The boot ROM starts 1ST_READ.BIN with both caches disabled
  (CCR = 0 on real hardware); `boot/sh4/startup.S` enables them from P2.
* **trapa vectors.** 0x20 system call, 0x21 64-bit compare-exchange,
  0x22 breakpoint, 0x23 debug service, 0x24 fast fail
  (`sdk/include/vcruntime/mingw32/intrin_sh4.h`).
* **User-mode images** (`boot/sh4/pe`). Targets with the `SH4_USER_MODE`
  property compile with the user-mode ABI (FPU on, gUSA atomics);
  `sh4_user_mode_clone` rebuilds a kernel-mode library (rtl, pseh...) that
  way. `gen-edata.py` writes the export directory of a DLL from its `.def`;
  `gen-idata.py` writes an image's import directory from the symbols its
  objects leave undefined and the exporting DLL's import `.def`, with a
  jump thunk per imported function (sh-elf-gcc ignores `dllimport`). Both are
  assembled by sh-pe `as`, which needs `sdk/tools/sh4/binutils-sh-rva.patch`
  for `.rva`. `gen-ldscript.py` makes the linker script of every PE image:
  the default one with the ELF read-only sections (`.rodata*`, `.eh_frame`)
  merged into `.rdata`, which would otherwise each take a section and a page.
  ntdll's user-mode entry points (`KiUserExceptionDispatcher`, APC and
  callback dispatchers, system call stubs) are in `dll/ntdll/dispatch/sh4`.
* **`sh4_pe_module`** (`boot/sh4/pe/sh4pe.cmake`) builds a user-mode image
  from OBJECT libraries: exports from a `.spec` (with its `-stub` entries
  and an import `.def` for the modules that import from it), the import
  directory for the DLLs listed in `IMPORTS`, static libraries linked as an
  archive, and `.rc` resources (English strings only). Details the tools
  handle:
  * All the import descriptors of an image come from one `gen-idata.py`
    output: sh-pe `as` pads every section to 16 bytes, so descriptors from
    separate files would have zeros between them, which end the directory.
    Each symbol is imported from the first DLL in `IMPORTS` exporting it.
  * Data imports (`DATA` in the `.def`) get an IAT slot labelled both
    `__imp_X` and `___imp_X` (the C name `__imp_X` with the sh-elf
    underscore), and no thunk.
  * Forwarded exports (`kernel32` to `ntdll`) put the address of their
    `"dll.Function"` string, inside the export directory, in the address
    table.
* **User stacks.** Thread stacks are reserved in full with a small committed
  part and a guard page below it, as on Windows. A user access violation
  inside the current thread's stack reservation, below the committed part,
  is a frame that jumped over the guard page (no stack probes, see
  "Toolchain"): `KiSh4GrowUserStack` (`ke/sh4/trapc.c`) commits the stack
  down to the faulting page, puts a new guard page below it and updates
  `StackLimit`, which is what the probes would have led to.
* **Boot from the SD card.** The kernel boots with `MININT` (the LiveCD and
  WinPE mode): the registry hives (`System32\Config` on the card, built by
  `mkhive`) are opened read-only and kept in memory, as the card driver
  cannot write. There is no mount manager yet, so `HalpNextDriveLetter`
  links `C:` to the boot partition itself. `config/sh4/cmhardwr.c` creates
  the `CentralProcessor` keys smss reads to build its environment.
* **Boot without a GUI** (`boot/sh4/dreamcast.inf`, applied after the
  standard hive files). Until win32k is ported, the registry drops `Kmode`
  (win32k.sys), starts csrss with the base server only
  (`ServerDll=basesrv,1`: winsrv, the USER and console servers, needs
  win32k), and makes `dcwin32.exe` the initial command instead of winlogon.
  The initial command must never exit, as smss treats that as fatal. smss
  also runs the `Execute` entries as native programs first, so it reports
  `dcwin32.exe` as "not an NT image" once before starting it as the
  initial command; that message is harmless. `boot/sh4/dchello` (native)
  and `boot/sh4/dcwin32` (Win32) print their process and the memory state
  every 10 seconds; dcwin32 first runs kernel32 tests.
* **Win32 without win32k.** Two changes let csrss and kernel32 run alone:
  csrsrv's API threads treat a missing user32 as connected
  (`CsrConnectToUser`, `subsystems/csr/csrsrv/api.c`), and kernel32 does not
  connect to the console server for a process that is not a console
  application (`ConDllInitialize`, `_M_SH` only). dcwin32 is therefore a
  GUI-subsystem image that opens no window. Console programs need the
  console server, which comes with phase 6.
* **Initial thread context** (`BaseInitializeContext`, kernel32
  `client/utils.c`). Thread and process start routines get their arguments
  in R4/R5 (Renesas ABI) and start with `SH4_SR_USER_INITIAL` and
  `SH4_FPSCR_USER_INITIAL`. Fibers are stubs (`client/sh4/fiber.c`), as on
  amd64 and ARM.

## Source layout

```
toolchain-sh4.cmake                         CMake toolchain (sh-elf-gcc + sh-pe binutils)
boot/sh4/                                   Dreamcast boot stub (1ST_READ.BIN) and CDI packaging
sdk/include/reactos/sh4/dreamcast.h         SH7091 / Holly register definitions
sdk/include/vcruntime/mingw32/intrin_sh4.h  MSVC intrinsics for SH-4
sdk/include/reactos/sh4/sh4gcc.h            MinGW predefined macros for sh-elf GCC
sdk/include/xdk/sh4/ke.h, mm.h              IRQL, KPCR, CONTEXT, memory layout (DDK)
sdk/include/ndk/sh4/ketypes.h, mmtypes.h    KTRAP_FRAME, KPRCB, KIPCR, PTE formats
sdk/tools/sh4/                              sh-pe binutils build script and patch
ntoskrnl/include/internal/sh4/              ke.h, mm.h (P3 system space layout), intrin_i.h
ntoskrnl/ke/sh4/                            entry, traps, context switch, exceptions, system services, alignment fixup
ntoskrnl/mm/ARM3/sh4/, ntoskrnl/mm/sh4/      memory manager initialization, cache coherency, address spaces
ntoskrnl/kd/sh4/, ntoskrnl/kd64/sh4/         SCIF debug port, KD support routines
hal/halsh4/                                 IRQL, clock and performance counter (TMU), RTC (AICA), spinlocks
boot/sh4/ntos/                              kernel image build (PE link, export directory)
boot/sh4/pe/                                user-mode PE helpers: export/import directories, linker script
boot/sh4/ntdll/, smss/, dchello/            user-mode image builds (ntdll.dll, smss.exe, dchello.exe)
boot/sh4/csr/, kernel32/, dcwin32/          csrss.exe, csrsrv.dll, basesrv.dll, kernel32.dll, dcwin32.exe
boot/sh4/dreamcast.inf                      registry settings of the boot without a GUI
dll/win32/kernel32/client/sh4/              fiber stubs
dll/ntdll/dispatch/sh4/                     ntdll user-mode dispatchers and system call stubs
ntoskrnl/config/sh4/                        CentralProcessor registry keys
drivers/base/bootvid/framebuf/              reused unchanged (lfbbvid)
drivers/storage/dcsd/                       SD card over SCI: SPI core (stub + kernel) and disk driver
drivers/filesystems/fastfat/                reused unchanged, built into ntoskrnl.exe
```

## Emulators

* Flycast runs the boot stub and the kernel up to the memory manager: its
  MMU emulation (made for Windows CE games) does not translate this
  kernel's P3 accesses, so everything after MiInitializeNonPagedPool needs
  the console.
* MAME (driver dc, with the console's own BIOS and flash) emulates the
  whole SH-4 MMU and has a debugger. Its BIOS does not boot our discs
  (`boot/sh4/mkgdi.sh` makes a GD-ROM image, the BIOS still finds no
  game), but a debugger script can load `dcldr.bin` at 0x0C010000 and set
  PC = 0x8C010000 (numbers are hexadecimal unless prefixed with #). With the
  debugger it runs at about 5% of real speed, and the stub's video setup did
  not show on its screen yet: kept for later, for bugs that need
  breakpoints.

## Building and testing

1. Build the sh-pe binutils once: `sdk/tools/sh4/build-sh4pe-binutils.sh`.
2. Configure and build from the root (see "Building the root project"):

   ```
   ninja -C ../reactos-dc-build/sh4 cdi sdcard
   ```

3. Copy the `ReactOS` folder that `sdcard` writes to the output folder
   (`System32` with the images, the NLS tables and `Config` with the hives)
   to the root of the FAT32 card in the SCI adapter.

The CDI boots in Flycast and on real hardware through a GDEMU. Debug output
goes to the SCIF serial port at 57600 8N1 (Flycast: enable
`Debug.SerialConsoleEnabled`). Flycast hides some hardware behavior (for
example the boot ROM starts with the caches off on real hardware, which
Flycast cannot show), so every phase must also be checked on a real console.

Flycast does not emulate address translation for this disc: its full MMU
emulation only turns on for some Windows CE titles, and neither the
Windows CE peripherals flag nor a 0WINCEOS.BIN boot file nor the
interpreter enables it (MMUCR.AT reads back as 1, but no TLB refill ever
happens). Everything that depends on the MMU is tested on a real console
only.
