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
| 3a | SD card on the SCI port, disk driver, FAT file system | done (console): built-in SD disk driver (SPI, data by DMA) and fastfat mount the card, read and write; a card on the SCIF port is used instead when present |
| 3b | G1 ATA DMA driver (IDE disk or SSD) under the same disk stack | later; a paging file already works on the SD card (slowly) |
| 4 | Native user mode: ntdll, smss and a native program from the SD card | done (console): smss initializes the session and starts `dchello.exe`, which keeps running |
| 5 | Win32 base: kernel32, csrss with basesrv | done (console): csrss runs with basesrv; `dcwin32.exe`, a Win32 program, is the initial command and passes its kernel32 tests (files, threads, `CreateProcess`, system messages, locale tables) |
| 6 | Minimal GUI (win32k + framebuffer display driver + Maple input) | done (console): win32k, gdi32, user32 and winsrv run; dcwin32 creates the window station and desktop and shows a window painted through `framebuf.dll`; Maple keyboard, mouse and controller input (testing) |

## Toolchain

The port takes four things from outside this tree; nothing else is needed
besides the usual host tools (CMake, Ninja, Python 3, mkisofs):

| Tool | Version | Where it comes from | Changed for the port |
|---|---|---|---|
| `sh-elf-gcc`, `sh-elf-g++`, `libgcc` (`SH4_GCC_ROOT`, default `/opt/toolchains/dc/sh-elf`) | GCC 15.2.0 | KallistiOS `utils/dc-chain` | no |
| sh-pe binutils (`SH4_PE_ROOT`, default `~/sh4pe-tools`) | GNU binutils 2.45.1 | `sdk/tools/sh4/build-sh4pe-binutils.sh` | two patches in `sdk/tools/sh4` |
| `scramble`, `makeip` (`SCRAMBLE`, `MAKEIP`, default `~/bin`) | any | KallistiOS `utils` | no |
| `cdi4dc` (`CDI4DC`) | any | BootDreams (third-party binary) | no |

* **KallistiOS: only the compiler.** No KallistiOS code is linked or
  compiled into the port: everything is built with `-nostdlib` against
  `libgcc` alone, newlib is not used, and the `libsupc++` of the toolchain
  (built for newlib and KallistiOS threads) is replaced by
  `boot/sh4/cpprt`. Any KallistiOS tree can therefore share the compiler
  (another project's KallistiOS fork and its changes do not reach the
  port). `boot/sh4/startup.S` and `video.c` only follow KallistiOS's cache
  setting and video timing values, in comments. What the port does depend
  on is the code generation of GCC 15.2 for `-m4-single` (the calling
  convention converted by hand in rpcrt4 and oleaut32, see "COM", and the
  structure layouts): check them again before moving to another GCC.
  `scramble` and `makeip` only package the CDI (`boot/sh4/mkcdi.sh`,
  `mkgdi.sh`).
* **Binutils: patches, not a fork.** The patches are small, so the port
  keeps them next to the script that applies them, as ReactOS keeps its
  build environment, rather than a fork of the binutils-gdb repository.
  `build-sh4pe-binutils.sh [prefix] [work dir]` downloads binutils 2.45.1
  from ftp.gnu.org, applies `sdk/tools/sh4/binutils-*.patch`, configures
  `--target=sh-pe --enable-targets=sh-elf`, and installs ld, gas and the
  binutils (objcopy, windres, windmc...) into the prefix:
  * `binutils-sh-rva.patch`: gas aborted on `.rva` (image-relative)
    relocations in `md_apply_fix`; they are applied as 32-bit fields
    (R_SH_IMAGEBASE), for the PE import and export tables.
  * `binutils-shl-arch.patch`: windres and windmc could not derive the
    architecture from the `pe-shl` target name; `bfd/targets.c` retries
    without the `l` (little endian) suffix.

  The rest of the PE support is the port's own scripts in `boot/sh4/pe`
  (`gen-edata.py`, `gen-idata.py`, `gen-ldscript.py`, `mk-archive.py`,
  `sh4pe.cmake`) and `boot/sh4/ntos` for the kernel.
* Compiler: `sh-elf-gcc` (above).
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
    The CRT headers do it for msvcrt's data on `_M_SH` (outside the CRT's
    own build): `__argc`, `__argv`, `__wargv`, `_environ`, `_wenviron`,
    `_pgmptr` and `_wpgmptr` read the import slots (`stdlib.h`), `_iob`
    is `__iob_func()` (`stdio.h`, as for `_M_CEE_PURE`).
  * The PE machine field is `IMAGE_FILE_MACHINE_SH3` (0x1A2), not SH4
    (0x1A6): the loader accepts it, and kernel32 maps it to
    `PROCESSOR_ARCHITECTURE_SHX`.
  * No stack probing: GCC has no `_chkstk` for SH, so a stack frame larger
    than a page skips the guard page. The kernel grows the stack instead
    (see "User stacks").
* `sh-pe-windres` compiles the `.rc` files, with `sh-elf-gcc` (and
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
  A large stack is 12 contiguous pages, which a busy system often does not
  have (the image pages of the old memory manager sit between the free
  ones). Then `PsConvertToGuiThread` fails with STATUS_NO_MEMORY, and every
  win32k call of the thread returns that status as its value (explorer's
  desktop window got the HWND 0xC0000017 and no icons). So: the first
  request puts two stacks aside, the large stacks of ended threads are kept
  (up to three), and when no run is free a system worker thread pages out
  the section pages of a run (`MmPageOutPhysicalAddress`, which must run in
  the system process) and takes it (`MiSh4EvictForStack`).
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
  * The imports come from the undefined symbols of every object and
    archive member given, linked or not: a member that only some modules
    use and that calls new functions (the ANSI `WinMainCRTStartup`) is a
    library of its own (`sh4_um_winmaincrt`), or every module of the
    library imports them.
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
* **Boot from the SD card and the persistent registry.** The registry hives
  are in `System32\Config` on the card (built by `mkhive`), and the kernel
  writes them back there, as on a PC (lazy flush, `.LOG` files,
  `SYSTEM.ALT`). The boot stub reads the SYSTEM hive from the card with a
  small read-only FAT16/FAT32 reader (`boot/sh4/dcfat.c`): `SYSTEM`, or
  `SYSTEM.ALT` when the header of `SYSTEM` shows a write that did not
  complete (sequence numbers or checksum, as `HvpVerifyHiveHeader`); a hive
  taken from `SYSTEM.ALT` is marked `HBOOT_BOOT_RECOVERED_BY_HIVE_LOG`, so
  the kernel writes `SYSTEM` out in full. Without a card or a valid hive
  there, the stub boots the SYSTEM hive it carries with `MININT` (the
  LiveCD and WinPE mode): the hives are then opened read-only and kept in
  memory, and nothing is saved. Copying `System32\Config` from the build to
  the card resets the registry. There is no mount manager yet, so
  `HalpNextDriveLetter` links `C:` to the boot partition itself. `config/sh4/cmhardwr.c` creates
  the `CentralProcessor` keys smss reads to build its environment.
* **Boot configuration** (`boot/sh4/dreamcast.inf`, applied after the
  standard hive files). csrss runs the base server and winsrv's USER server
  only (no console server yet), win32k loads through `Kmode`, and
  `dcwin32.exe` is the initial command instead of winlogon. The initial
  command must never exit, as smss treats that as fatal. smss also runs the
  `Execute` entries as native programs first, so it reports `dcwin32.exe`
  as "not an NT image" once before starting it as the initial command; that
  message is harmless. dcwin32 stands in for winlogon and userinit
  (winlogon needs lsass, services and msgina): `RegisterLogonProcess`,
  `WinSta0` and the `Default` desktop, the US keyboard layout, the user
  environment, the shell (see "Shell and Desktop"), started again when it
  exits (not after 3 exits in a row within a minute), and a report of the
  free memory every 10 seconds. `dcwin32 tests`, from Start > Run, runs the
  kernel32 and GUI tests of the bring-up and a window that shows the input
  it gets.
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

* **SD card writes and the SCIF card.** The SPI core
  (`drivers/storage/dcsd/sdspi.c`, shared by the boot stub and the kernel)
  writes blocks with CMD24 or CMD25 (data CRC, data response, busy wait,
  CMD13 status; failures report the R1/R2 bytes). The stub probes a card on
  the SCIF port first (bit-banged through SCSPTR2, the KOS pin map), then on
  the SCI; with the card on the SCIF there is no serial debug output, the
  same rule as DOSBox DC. Windows may ask to repair the card after a crash
  with the volume dirty.
* **SD card speed.** In the kernel, data blocks on the SCI move by DMA
  (DMAC channel 1, the KallistiOS scheme): writes with the transmitter alone
  on and the channel feeding SCTDR1 on TXI; reads with the channel emptying
  SCRDR1 on RXI while the CPU queues the 0xFF bytes. A CPU-only pipeline
  cannot keep up at 12.5 MHz (about 115 ns per SCI register access, 640 ns
  per byte on the wire) and overruns. `dcsd.c` reads up to 8 sectors per
  CMD18 and writes up to 128 per CMD25, straight from the MDL pages: cards
  take about as long to store one block as a run of them (one tested card:
  80 KB/s one sector per command, 340 to 1060 KB/s 64 KB per command).
  Reads reach about 690 KB/s in use (230 KB/s before). ACMD23 pre-erase made
  writes slower on that card and is not used. Twice the card refused every
  write with WP violation (R2 0x20) for a whole session, with clean CSD
  protection bits and the console power-cycled before; after an error that
  retries do not cure, `dcsd.c` now starts the card over (CMD0 and the whole
  initialization, as KallistiOS does) and retries once. The boot stub keeps
  byte-by-byte transfers on the SCI. On the SCIF, runs of bytes use
  unrolled routines (KallistiOS style: sending never reads the pin,
  receiving holds the data line high): 477 KB/s reading in the stub. The
  stub's hardware report shows the read speed of the card's port (64 KB, 8
  sectors per command), the only measure when the card takes the serial
  port.
* **Paging file.** smss creates `C:\pagefile.sys` (16 to 32 MB) even in
  MININT boots on SH, with a 16 MB free-space reserve instead of 256 MB.
  The legacy memory manager pages out copy-on-write pages of mapped files
  and image sections; on SH the private memory of the ARM3 processes goes
  there too (below). Pagefile-backed sections and pools never leave RAM.
  `MmFreeSwapPage` cleared bit `off >> 5` of the bitmap instead of `off`
  (another page could be handed out twice); fixed.
* **ARM3 working set trimming (paging stage 1).** ARM3 fills no working
  set lists, so `mm/ARM3/sh4/trim.c` walks the user page tables of each
  process from the balancer thread (every 2 s), with the Accessed bit (set
  by the TLB-miss handler) as the age of a page. When memory runs low,
  plain private pages left untouched since the last pass become transition
  PTEs and go to the modified list; a fault takes them back
  (`MiResolveTransitionFault`), freeing the address frees them. In a test
  (trim on every pass) about 4 MB of the 5.5 MB of private memory of a cmd
  session went cold. ARM3 fixes it needed: `MiDecommitPages` frees
  transition pages, the transition fault no longer asserts on low memory,
  a protection change of a transition page reaches its PFN, and
  `MI_IS_MAPPED_PTE` uses the SH-4 software PTE layout (a demand-zero PTE
  with an odd protection was taken for a mapped one).
* **ARM3 paging file (paging stage 2).** `mm/ARM3/sh4/pagewrt.c`: the
  balancer thread writes modified private pages to the paging file (up to
  128 per pass, when the list passes 512 KB or memory gets short); the page
  keeps the place of its copy in its original PTE and goes to the standby
  list. `MiRemoveAnyPage`/`MiRemoveZeroPage` reuse standby pages once the
  free and zeroed lists are empty: the transition PTE that points to the
  page (in whatever process, written through the P2 alias of its page
  table) becomes a paging file PTE, and `MiResolvePageFileFault` reads it
  back. A clean page with a copy goes straight to the standby list when
  trimmed; one written to loses its copy. Deleting, decommitting and
  protecting addresses handle paging file PTEs and free the copies; a
  transition fault reads the PTE again under the PFN lock (the page may
  have been reused meanwhile) and waits for a write in progress. The
  standby list and `MiUnlinkPageFromList` take private pages (no
  prototype-only asserts, `OriginalPte` kept). In a test (trim on every
  pass, cmd session) 2.5 k pages were written, 1.2 k standby pages reused
  and about 600 read back, with 2 to 2.5 MB free instead of 1 to 1.5 MB.
* **Paging file writes in runs.** The page writer takes a run of free
  slots (`MiSh4AllocatePageFileRun`, up to `MI_SH4_PAGE_FILE_RUN` = 16
  pages, 64 KB) and writes that many modified pages with one MDL: about
  13 pages per SD card write in a cmd session instead of one.
* **Standby pages and physical allocators.** `MiIsPfnFree` took every
  standby page for a free one, which upstream ARM3 never noticed (its
  standby list stays nearly empty). With the paging file it holds most of
  the available memory, and `MiFindContiguousPages` (kernel stacks, which
  are physically contiguous in P1 on SH) handed out a page whose owner
  still pointed to it (assert in `MiUnlinkFreeOrZeroedPage` on Ctrl+C,
  when csrss creates the handler thread). On SH, only standby pages the
  paging file holds a copy of count as free, and `MiUnlinkFreeOrZeroedPage`
  points their owner PTE to the copy and moves them to the free list first
  (`MiSh4FreeStandbyPage`); this covers `MiAllocatePagesForMdl` too.
* **Lazy writer** (`cc/lazywrite.c`). A scan flushes one eighth of the
  dirty pages and then went idle even with dirty pages left, until some
  other view got dirty: files copied shortly before power off (the
  Dreamcast has no shutdown) could stay in memory, FAT and directory
  included. The scan now runs again every second while anything is dirty,
  as on Windows.
* **Discardable kernel sections.** The kernel image (2.1 MB, with the HAL
  inside) is in P1, where the PTE-based `MiFreeInitializationCode` does not
  apply: `MiSh4FreeBootImagePages` (`sysldr.c`) flushes the caches and
  frees the pages of INIT and `.reloc` (188 KB) like `MmFreeLoaderBlock`
  frees loader data. `MiFindInitializationCode` skips the second listing of
  the image (as hal).
* **Memory census** (`mm/ARM3/sh4/census.c`, off unless
  `MiSh4CensusInterval` is set) also prints the pool tags with the most
  bytes and the drivers mapped in system PTEs. In a cmd session the paged
  pool (1.6 MB) is mostly the registry hives (`CM`, 1.2 MB); win32k and
  ftfd take 1.6 MB of system PTEs.
* **Pageable registry hives (paging stage 4).** The trimmer also ages and
  trims the paged pool pages of the big pool allocations tagged `CM`
  (the hive bins, found in `PoolBigPageTable`), under the system working
  set lock (try-lock) and the PFN lock: they go to the modified list and
  the paging file like private pages. The kernel fault path takes them
  back (`MiDispatchFault` resolves transition and paging file PTEs of
  system addresses; ARM3 asserted on them), the paging file fault picks the
  page color from the faulting address, and `MiDeleteSystemPageableVm`
  frees transition and paging file PTEs. Only the registry is trimmed: it
  touches its hives at PASSIVE_LEVEL only. In a cmd session the paged pool
  went from 1.6 MB to about 0.5 MB.
* **Pageable driver code.** Kernel-mode PE images are linked as NT 5.0, so
  the loader write-protects their read-only sections (it skipped "NT 4
  drivers"). The trimmer takes the read-only pages of win32k.sys and
  ftfd.dll (code, constants, exports, relocations), which run at
  PASSIVE_LEVEL/APC_LEVEL only. The kernel ABI's atomic sequences mask the
  interrupts (soft-imask), and a fault inside one would let them in again:
  `MiSh4ScanTrimImage` finds them when the image is first seen and keeps
  the pages a sequence touches beyond the page it starts on (151 sequences,
  1 page kept in win32k). A kernel fault that brings a page back
  invalidates the instruction cache. The dirty bit, set in every kernel PTE,
  is ignored for these pages: once in the paging file they go straight to
  the standby list. System PTEs in a cmd session: 2 MB -> 0.8-1 MB.
* **GUI thread conversion and the kernel stack switch.** The first win32k
  system call converts the thread (`PsConvertToGuiThread`), which moves it
  to a 48 KB stack (`KeSwitchKernelStack` copies the stack and moves r15
  only). `KiSh4SystemService` keeps r14 as a frame pointer, which still
  pointed to the old, freed stack (STOP 0x1E after cmd.exe loaded). `KiSh4ConvertToGuiThread` (`trapc.c`)
  now converts the thread before the service dispatch, from code built
  without a frame pointer, and the caller relocates the trap frame by the
  stack base delta.
* **Drivers loaded from disk.** `sh4_pe_module(... KERNEL ...)` links
  kernel-mode PE images against import libraries generated from
  `ntoskrnl.spec` and `hal.spec` (`sh4` added to the entries the kernel
  implements). The loader flushes the image section after a system image is
  loaded (`MmLoadSystemImage`), otherwise its pages stay cached twice. GDI
  drivers (ftfd, framebuf) may import from win32k only, as the loader
  requires: kernel routines reach them through win32k's forwarders.
* **Kernel FPU.** The toolchain has no `-m4-nofpu` and no soft float, so
  win32k, ftfd and framebuf use the FPU in kernel mode (`SH4_KERNEL_FPU`).
  The first FPU instruction of such code traps (SR.FD), saves the user
  state the registers hold and marks the thread (`KTHREAD.NpxState`);
  context switches then save and reload its kernel FPU state eagerly
  (`KSWITCHFRAME.KernelFpu`) until the thread returns to user mode. No
  system service takes or returns a floating-point value (`ntgdi.h`,
  `ntuser.h` pass angles and scales as DWORDs or through pointers), so the
  user ABI, which passes floats in FPU registers, never meets the service
  dispatcher's R4-R7 argument copy.
* **User-mode callbacks** (`KeUserModeCallback`, `ke/sh4/usercall.c`).
  `KiSh4CallUserMode` saves the preserved registers in a callout frame on
  the kernel stack and moves the thread's initial stack (FPU save area and
  user trap frame) below it; the callback's own system calls stack up
  under that. `NtCallbackReturn` restores the caller's state, including a
  kernel FPU state, and resumes the callout frame. GUI threads get 16 KB
  physically contiguous stacks (`KERNEL_LARGE_STACK_SIZE`, committed in
  full, no guard page). Where x86 grows the stack before a callback, a
  callback that would start with less than 12 KB
  (`KERNEL_LARGE_STACK_COMMIT`) left runs on a new large stack instead: the
  callout frame keeps the caller's stack base (`KSH4_CALLOUT_FRAME.StackBase`),
  `NtCallbackReturn` switches back, and `KeUserModeCallback` frees the new
  stack; a thread that dies inside callbacks frees them
  (`KiSh4FreeCallbackStacks`, `ps/kill.c`). Nesting therefore costs memory
  only as deep as it goes, where a fixed 48 KB stack per GUI thread made
  cmd.exe fail with a folder window open. When no contiguous pages are
  free for a kernel stack (any size), `MmCreateKernelStack` pages out
  enough at PASSIVE_LEVEL, in a system worker thread
  (`MiSh4EvictForStack`, `mm/ARM3/procsup.c`). A system service whose trap
  frame lands within 2 KB of the stack limit stops the system with
  `UNEXPECTED_KERNEL_MODE_TRAP` (8), the x86 code for a kernel stack
  overflow, instead of corrupting memory. When the callback returns with
  GDI calls left in the TEB batch, `KeUserModeCallback` runs them
  (`KeGdiFlushUserBatch`), like the other architectures: win32k draws
  window captions through a callback to user32/gdi32 `ExtTextOutW`, which
  only batches the text.
* **GUI.** win32k.sys, ftfd.dll (FreeType), gdi32, user32 (with its
  resources) and winsrv (USER server only) are built from the unchanged
  sources, with a few `_M_SH` changes: DirectX is optional (no dxg.sys),
  gdi32 does not look for the print spooler, and `NtCurrentTeb` reads the
  TEB from the NT_TIB GBR points to in both modes. `dcvideo.sys` stands in
  for the video port and a miniport: one 640x480x32 mode in VRAM at
  physical 0x05000000, given to `framebuf.dll` through its P2 alias; it
  tells the boot video driver that it lost the display when the mode is
  set, so the screen debug output stops drawing over the desktop.
* **Consoles.** winsrv also holds the console server (consrv, GUI
  terminal, concfg). It does without ole32/shell32: console settings from
  shortcuts and files dropped on the window are not supported
  (`boot/sh4/gui/winsrv_stubs.c`). The console font is the bitmap
  Terminal (`vgaoem.fon`). A process started without a desktop name gets a
  non-interactive window station, where consrv hides the console window:
  dcwin32, standing in for winlogon, passes `WinSta0\Default`.
  `conwnd.c` is built with `-fno-tree-ter`: GCC 15 for SH fails to
  allocate R0 around the inlined gUSA sequence of `_InterlockedExchange16`.
* **C runtime** (`boot/sh4/msvcrt`). msvcrt.dll is the Wine-based one of
  `dll/win32/msvcrt` (457 KB; the port first had a 17 KB msvcrt with only
  cmd's imports, until the pagefile made room). It links what upstream
  links: the C math of `sdk/lib/crt` (the arm64 list, with
  `math/sh4/atan2.c`; `math.cmake` keeps only the integer routines for
  SH-4, whose kernel ABI has no floating point) and the SH-4 `setjmp` of
  vcruntime. SH-4 takes the i386 paths of the C++ support (frame-based
  SEH, no RTTI RVAs, `_`-prefixed assembler names in `wine/asm.h`);
  `msvcrt_full_sh4.c` has `system`/`_wsystem` (`reactos/system.cpp` is
  C++) and stubs of `__CxxFrameHandler` and `handle_fpieee_flt`: GCC's
  C++ exceptions never reach the MSVC frame handler. Its NT 6 imports
  come from `kernel32_vista.dll` and `ntdll_vista.dll`, built as upstream
  does (`ntdll_vista_sh4.c`: `NtGetCurrentProcessorNumberEx`, which the
  kernel lacks, and empty NtUser PFN tables); `rand_s` uses
  `SystemFunction036` of advapi32. Its "C" locale needs the
  ASCII code page, `c_20127.nls` on the SD card: without it the DLL
  initialization fails (STATUS_DLL_INIT_FAILED). Programs with `wmain`
  link `wmaincrt.c`, which splits the command line the Microsoft way and
  passes no environment. cmd.exe is built unchanged (`boot/sh4/cmd`);
  dcwin32 starts it in `C:\`.
* **Explorer's DLLs** (`boot/sh4/desktop`). comctl32, uxtheme, usp10,
  imm32, version and msimg32 are the upstream sources unchanged, with the
  upstream compile definitions and include order (the Wine include
  directory first only where upstream uses `set_wine_module_FIXME`). Two
  `sh4_pe_module` options cover what the PE toolchain does not:
  `OLDNAMES` declares and imports the POSIX names (`wcsicmp`...) as
  aliases of msvcrt's (`moldname-msvcrt.def`; MinGW's `__STDC__` turns
  them off), and `DELAY_IMPORTS` builds a delay-load import table with
  `gen-idata.py` (`.didat$2`..`$7`; each thunk saves the argument and FPU
  argument registers and calls `__delayLoadHelper2` of
  `sdk/lib/delayimp`). comctl32 delay-loads uxtheme and winmm (not built),
  uxtheme msimg32. The interface GUIDs come from `sh4_um_uuid`, the IDL
  list of `sdk/lib/uuid`. ELF GCC makes `selectany` weak, and the PE
  linker does not take archive members for weak references, so
  `guiddef.h` leaves `DECLSPEC_SELECTANY` off the GUID declarations on
  `__sh__`, and the uuid objects are built with it empty.
* **C++ runtime** (`boot/sh4/cpprt`). The C++ modules are built as upstream
  builds them, without exceptions and RTTI. The toolchain's libsupc++ is
  built for newlib and KallistiOS threads, so `cpprt_sh4.cpp` has what
  they need of it: operator new/delete on msvcrt's heap (a failed
  allocation raises STATUS_NO_MEMORY), `std::nothrow`, the guards of local
  statics, and the pure/deleted virtual handlers. GCC puts the last two in
  the vtables by their bare assembler names, without the `_` of C names
  on SH. `crtinit_sh4.c` runs the `.ctors` (between `__CTOR_LIST__` and
  0, last first), keeps the `__cxa_atexit` destructors of the module
  (`__dso_handle`), and is the entry of a C++ DLL (`__DllMainCRTStartup`).
  The ATL window thunk (`atlwin.h`, `_M_SH`) is `mov.l` this into r4,
  `mov.l` the procedure into r0, `jmp @r0`. `dcatl.dll` tests all this from
  dcwin32.
* **COM** (`boot/sh4/com`). rpcrt4, combase, coml2, ole32 and oleaut32
  are the upstream sources with the upstream definitions; the proxy and
  header files come from widl through `sh4_widl` and `sh4_widl_proxies`.
  widl runs for i386, so the NDR format strings describe the i386 stack:
  every argument in 4-byte slots. Where rpcrt4 and oleaut32 meet the
  machine's calling convention, SH-4 code converts:
  * the GCC user convention (probed): an integer or structure of n words
    goes in the next n of r4-r7 if they all remain, else on the stack, and
    a later word may still take a free register; floats go in fr4-fr11 in
    swapped pairs (fr5, fr4, fr7...), doubles in dr4-dr10 (the high word in
    the even register); stack arguments are only word-aligned; the address
    of a structure returned by value goes in r2.
  * rpcrt4 `thunks.c`: `ObjectStublessClientN` loads the method number into
    r1 and reaches `call_stubless_func` with a PC-relative `braf` (no
    relocation); that pushes r4-r7 and fr4-fr11 and calls
    `ndr_stubless_client_call`, where `sh4_args_regs_to_stack` rebuilds the
    i386 argument block from the procedure's parameter list (base types
    FC_FLOAT, FC_DOUBLE and FC_HYPER by type, the rest by size).
    `call_server_func` does the reverse (`sh4_args_stack_to_regs`) before
    calling the server method. `NdrProxyForwardingFunctionN` jumps through
    the base interface's vtable. NdrClientCall2 keeps floats as floats, as
    i386 does.
  * oleaut32: `DispCallFunc` (typelib.c) places VARIANT arguments by the
    same rules, and `call_method` (thunks.c) loads r4-r7, fr4-fr11 and r2.
  Not handled: structures of floats passed by value are taken as
  integers. There is no rpcss, service manager or named pipe file system,
  so calls between apartments or processes and the running object table
  fail (ole32 logs "Failed to open service manager"); in-process objects
  in one apartment work. The registration resources of the proxies are
  not built. Build helpers: `mk-archive.py` builds each module's archive
  and, where several uuid objects define the same GUID (strong, see
  above), keeps the first and localizes the others; `gen-idata.py` imports
  the exports a module forwards from another one (ole32's `GetConvertStg`
  from coml2). advapi32 and `advapi32_vista.dll` (`RegDeleteTreeW`...) are
  built from upstream; the service manager, LSA and event log calls fail
  with RPC_S_SERVER_UNAVAILABLE until those services run (ROADMAP-SH4.md
  stage 4). `dccom.dll` tests it from
  dcwin32: OleInitialize, the task allocator, GUID strings, streams on
  HGLOBAL, a docfile on ILockBytes, BSTR/VARIANT/SAFEARRAY, and
  `DispCallFunc` into methods that check every argument. The five DLLs
  take about 520 KB of free memory when loaded.
* **Narrow return values across system calls.** The kernel is built with
  `-mrenesas`, whose functions leave the upper bits of an 8 or 16-bit
  return value to the caller; user-mode code (the GCC ABI) expects the
  function to extend them. The user-mode stubs of the services returning
  BOOLEAN, WORD, RTL_ATOM or SHORT (`boot/sh4/gui/win32ksys.S`,
  `dll/ntdll/dispatch/sh4/syscall.S`) extend R0. The first ATL window
  showed it: its class atom came back as 0xFFFFC035, which `IS_ATOM`
  rejects. Arguments need nothing: a Renesas function extends its own.
* **Input** (`drivers/input/dcmaple/dcmaple.c`). One driver stands in for
  the keyboard and mouse port and class drivers: `\Device\KeyboardClass0`
  and `\Device\PointerClass0`, read by win32k's raw input thread. A 20 ms
  timer DPC drives the Maple bus by software-triggered DMA (command table
  and replies in one page used through P2): GETCOND to the device of each
  port, DEVINFO on empty ports (hot plugging). Keyboard reports (USB HID
  usages) become PC scan codes, with key repeat; the mouse gives movement,
  three buttons and the wheel; the controller's stick moves the pointer,
  A/B click, the triggers turn the wheel, the D-pad sends arrow keys, Start
  Enter, X Escape and Y Tab. The Maple events stay masked in Holly. The
  layout DLL (`kbdus.dll`) is a data-only user-mode DLL: user32 loads it
  for `LoadKeyboardLayout`, win32k reads its tables from the file.
* **Assembler pitfall.** SH-4 immediates are 8 bits: `add #imm, Rn` and
  `mov #imm, Rn` take -128..127, `and/or/tst/xor #imm, R0` 0..255, and GAS
  truncates larger values **without a warning**. `add #0x88` in
  `KiSh4SaveFpuState` assembled as `add #-120`, so the bank 1 FPU
  registers were stored over the stack frames below the user trap frame;
  it showed up as a return to address 0 only when a user debug print inside
  a callback found its thread owning the FPU. Check new assembly with a
  disassembly, or with a scan of the immediates.
* **Video RAM takes no 8-bit writes.** A byte store into the frame buffer
  changes only part of the pixel. The generic C `memcpy`/`memmove`/`memset`
  of the kernel CRT (libcntpr) copy one byte at a time, so every
  same-format blit to the screen (`RtlMoveMemory` in the DIB code: the
  software pointer's save-under, window moves) left green-tinted garbage.
  `sdk/lib/crt/mem/sh4` has word-sized versions (32-bit, 16-bit when only
  2-byte alignment is shared, bytes only at the edges), which are also
  much faster. Anything else that writes video memory must use 16- or
  32-bit stores.
* **Control Panel and applets** (`boot/sh4/apps`, ROADMAP-SH4.md). rundll32,
  control, comdlg32, winspool (no spooler: no printers), powrprof and
  sysdm.cpl are built from upstream. The printing headers name the SH-4
  environment "Windows NT SH4" (`prtprocenv.h`). The kernel sets the
  System key's `Identifier` to "Sega Dreamcast" (`config/sh4/cmhardwr.c`),
  which System Properties shows without SMBIOS. `dreamcast.inf` deletes
  the `RunOnceEx\Finalize` entry of `hivesft.inf` (the last step of
  setup, run through iernonce.dll, which needs C++ exceptions).
  advapi32 and setupapi are the full upstream modules (their RPC clients
  generated with `add_rpc_files`, like rpcrt4's users). console.dll (with
  consrv's concfg library: a console window's Properties loads it into the
  console program), access.cpl, intl.cpl, input.dll (opened from intl's
  Languages page through rundll32) and getuname.dll are upstream too.
  intl.cpl enumerates every code page; the NLS files of the missing ones
  only log "Invalid CP".
* **Accessories** (`boot/sh4/apps`, `sh4_accessory()`): notepad, calc,
  charmap, winver, regedit, taskmgr, write, magnify, fontview, clipbrd,
  Solitaire and Spider (cardlib and cards.dll), each the upstream directory
  unchanged, with the GUI entry points of `boot/sh4/cpprt` (magnify is the
  ANSI one, `winmaincrt_sh4.c`). hhctrl.ocx (HTML Help) is not built: the
  Clipboard Viewer delay-loads it (only its Help menu fails), Calculator
  loads it by name. write.exe starts WordPad (stage 3). riched20 (stage 3)
  is built for the Character Map, whose
  dialog holds a RichEdit20W control. cardlib draws from one bitmap of the
  68 card faces and backs, 2.1 MB at 32 bits per pixel, which GDI
  allocates in one block of paged pool: the paged pool is 16 MB of
  address space (`MI_MIN_INIT_PAGED_POOLSIZE`, page tables come as it
  grows; 4 MB, one page directory entry, had room for the hives and
  little more).
* **Start menu shortcuts** (dcwin32 `DcMakeShortcuts`). An installed
  system gets them from syssetup on its first boot; the port has no
  setup, so dcwin32 does the same steps from the same
  `\SystemRoot\inf\shortcuts.inf` (the `sdcard` target copies it), in a
  "shortcuts" child process that alone loads setupapi, ole32 and shell32:
  `SHGetFolderPathAndSubDirW` for each folder of [ShortcutFolders] and an
  IShellLink saved through IPersistFile for each line. A program that is
  not on the card gets no shortcut and an empty folder is not made; one
  the card keeps in System32 rather than in \SystemRoot (explorer,
  regedit) is found there. The shortcuts live on the card
  (`C:\Users\Default`, `C:\ProgramData`), outside the ReactOS folder a
  card update copies. They are made again when shortcuts.inf or the number
  of programs changes (value `Shortcuts` of HKLM\SOFTWARE\ReactOS-DC), so
  a plain boot writes nothing.
* **Narrower cards** (cardlib `__cardmaxwidth`, Spider). Ten stacks of
  71-pixel cards need about 790 pixels. Spider sets a maximum card width
  from the work area before its CardWindow is constructed (the
  constructor of that global object loads the card bitmaps, before
  WinMain), and cardlib scales each card face down by area averaging
  (GetDIBits, two passes, SetDIBitsToDevice into the strip), one card at a
  time: 56 pixels at 640x480, and a smaller strip (1.2 MB instead of
  2.1 MB). Solitaire keeps full-size cards.
* **Sent messages in nonpaged memory** (win32k `msgqueue.c`). A message
  sent to another thread holds the KEVENT its sender waits on, and came
  from a paged lookaside list. The dispatcher touches that event at
  DISPATCH_LEVEL (KeSetEvent, and the timer of a wait with a timeout);
  with the page out, the system stopped with a page fault at raised IRQL
  (KiUnlinkThread from the clock interrupt). On a PC the paged pool is
  rarely paged out and the upstream bug stays hidden. The lookaside list
  is nonpaged now; every other dispatcher object of win32k already was.
* **Boot presentation** (`boot/sh4/dcldr.c`, `maple.c`, `fbcon.c`,
  `loader.c`; `ntoskrnl/inbv`). The stub draws a clean screen by default:
  the kernel's logo.bmp (built into the stub, `logo.S` with `.incbin`) at
  the place the kernel will draw it, the version from buildno.h, the RAM
  and the SD card, with its own text quiet. It stays up 5 seconds, with
  a countdown, and polls the Maple bus meanwhile (GETCOND of the
  controller and keyboard functions on every port, by DMA): a button or a
  key, held at power-on or pressed then, gives the old diagnostic screen.
  Logo mode passes `DEBUG DEBUGPORT=COM1` without `SOS` and
  `DEBUGPORT=SCREEN` and no early console echo, so bootanim draws its
  logo; the serial log is the same in both modes. The kernel's resources
  come from `boot/sh4/ntos/ntoskrnl-sh4.rc`, a trimmed ntoskrnl.rc (version
  data, logo, bar, copyright, rotating line, shutdown message: 21.5 KB
  resident; no SOS header and footer, no bug check message table),
  compiled with sh-pe-windres. Upstream clears the logo at the end of
  phase 1; on the Dreamcast that came seconds before the display driver
  takes the screen (smss, win32k, csrss, dcwin32), a long black screen.
  So on SH `FinalizeBootLogo` keeps the logo, the bar and the rotating
  line, drops the display string filter (INIT code, freed), and phase 1
  fills only 40% of the bar: each process created and win32k loaded and
  initialized add 10% (`InbvBootMilestone`, up to 95%) until dcvideo
  takes the display. The rotating line's thread checks the display state
  again under the lock, so it never draws over the display driver.
* **Callbacks and the user-mode exception list.** As on x86,
  `KeUserModeCallback` saves the TEB's exception list before the callback
  and puts it back afterwards: frames a callback left registered would
  point into its dead stack.
* **RtlUnwind and the exception list** (`sdk/lib/rtl/sh4/except.c`).
  RtlUnwind (i386/except.c) calls `RtlpSetExceptionList(Frame)` for each
  frame it unwinds; despite the name, the i386 version stores
  `Frame->Next`. The SH version first stored `Frame` itself, so each unwind
  left its last frame on the list, linked to the target: the target's
  `_SEH2LeaveFrame` then removed that dead frame instead of its own, and
  the handling frame stayed registered after its function returned. It
  showed up as Task Manager dying (advapi32 `LsaOpenPolicy` catches
  RPC_S_SERVER_UNAVAILABLE from rpcrt4, as there is no LSA server; the
  stack under the leaked frame was later reused and the list head became
  1). Kernel and ntdll share the fix.
* **SEH frame list check** (user mode, `_SEH2_SH4_CHECK_FRAMES` on
  `sh4_um_pseh` in `boot/sh4/ntdll/CMakeLists.txt`). Entering a frame and
  leaving one check that the head of the list is not below the stack
  pointer; otherwise "PSEH enter/leave: list head ..., caller ..., dead
  frame Prev Handler TopTryLevel Code" goes to the debug port (8 reports
  per module, through the debug service, so modules without ntdll imports
  can report too). The Handler word names the module that left the frame,
  Code the exception it saw. A clean desktop and Task Manager report
  nothing. The kernel also prints one line for each user exception raised
  in software ("*** User exception ... raised", 32 at most, debug-service
  breakpoints left out), from `KiSh4ReportRaisedException` in
  `ntoskrnl/ke/sh4/exp.c`.
* **Side-by-side common controls** (`\SystemRoot\winsxs`, the `sdcard`
  target in `boot/sh4/CMakeLists.txt`). Programs with a manifest
  (explorer: `explorer.exe.manifest` asks for Common-Controls 6.0) get the
  version 6 classes: the Button with image lists (the ReactOS logo of the
  Start button, `BCM_SETIMAGELIST`), the v6 Edit, ListBox, ComboBox,
  Static and toolbar, and the themed ScrollBar. ntdll's activation
  context code turns the processor architecture `*` into `none` on SH-4,
  so the card gets the x86 manifests of comctl32 rewritten with
  `processorArchitecture="none"` and a copy of comctl32.dll in each
  assembly directory (`none_microsoft.windows.common-controls_..._5.82...`
  and `..._6.0...`), the x86 layout. Both manifests are needed: comctl32
  registers its classes once in the 5.82 context (unversioned names) and
  once in the 6.0 one. With only the 6.0 manifest the first pass ran in
  explorer's own 6.0 context, the theming code's lookup of the system
  ScrollBar asked user32 for "6.0.2600.2982!ScrollBar", user32 called
  comctl32's `RegisterClassNameW`, which ran the registration again: an
  endless recursion that used up the paged pool (GDI bitmaps) and left a
  black screen. `systemcompatible.manifest` (the default context of
  programs without a manifest) is not installed: it also names GdiPlus
  (stage 3).
* **Shell and Desktop** (`boot/sh4/shell`). kernelbase_ros, shcore,
  shlwapi, shell32, shdocvw, browseui and explorer are built from upstream,
  plus a small userenv (profile directories from the ProfileList key,
  environment blocks), setupapi and psapi. The Unicode GUI entry point is `wWinMainCRTStartup`
  (`cpprt/wwinmaincrt_sh4.c`). dcwin32 starts the shell: it sets the
  profile variables (USERPROFILE, APPDATA...) of the Default profile, runs
  itself as `dcwin32.exe register`, which calls `DllRegisterServer` of
  shell32, shdocvw and browseui (about 24 s), then starts explorer. The
  registration runs once: dcwin32 notes the size and time of the three
  DLLs in `HKLM\SOFTWARE\ReactOS-DC` (`ShellRegistration`) and flushes the
  registry; a new build of one of them is registered again (and so is
  every boot with a volatile registry). Points found on the way:
  * COM interfaces under `pack(1)`: shlobj.h includes shobjidl.h inside
    `#include <pshpack1.h>`, so GCC gives the interface classes (one
    vtable pointer each) alignment 1 and lays them out at odd offsets as
    base classes of a multiply-inheriting class; MSVC aligns a pointer to
    the packing only for data members. An unaligned `this` (seen as
    `CInternetToolbar::fNavigationBar` = 0x00242281) faults on SH-4.
    `sh4gcc.h` defines `DECLSPEC_NOVTABLE`, which every interface
    declaration carries, as `aligned(4)` for C++. No adjustor thunk of a
    built module has an odd offset (`__ZThn`/`__ZTvn` symbols).
  * Import libraries leave out `-stub` exports (`spec2def`, SH-4 only):
    the import table generator takes each name from the first DLL that
    has it, and a stub (shcore's `IsNetDrive`) would shadow the real
    export of a DLL later in the list (shell32's), ending in a
    "Missing function" hard error at the call.
  * GCC writes the pure virtual entries of vtables as weak references to
    `__cxa_pure_virtual`, which do not pull the archive member;
    `sh4_pe_module` passes `--undefined` when the C++ runtime is linked.
  * Bitfields: GCC packs `UINT a:1` in one byte when the next member is
    byte aligned (shlobj.h packs FOLDERSETTINGS to 1), where MSVC takes a
    4-byte unit. `DEFFOLDERSETTINGS` (`shlobj_undoc.h`) adds a `UINT : 0`
    for SH-4; check any other bitfield structure that MSVC code casts.
  * The CRT debug report (`_ASSERTE`, ATL asserts) goes to the debug port
    and returns (`dbgrpt.cpp`): a message box needs memory the system may
    not have, and a break kills the program, as there is no debugger.
  * winmm is not built: explorer's multimedia keys check the module
    handle (`mediabtns.cpp`).
  * Not built, delay-loaded: comdlg32, powrprof, devmgr, winspool, winmm,
    mpr, fmifs, netapi32, secur32, mlang, urlmon, windowscodecs. shdocvw's
    registration of the Wine classes needs atl100 and fails
    (E_NOINTERFACE); the shell works without them.
  * No cross-apartment COM (no npfs/rpcss, ROADMAP-SH4.md stage 4):
    shell32 falls back where marshaling an interface to a worker thread
    fails. `CRecyclerDropTarget` deletes on the calling thread,
    `CFSDropTarget` drops synchronously, the properties dialog thread gets
    a clone of the data object (`item_prop.cpp`, `SHELL_CloneDataObject`).
    Deleting a file used to crash explorer (Release of a NULL stream).
  * msvfw32 is not built: comctl32's animate control (`animate.c`,
    `_M_SH`) is created without it and fails only to open a clip, so the
    file operation progress dialog appears (with a still bar);
    `CProgressDialog` (browseui) releases `StartProgressDialog`'s wait if
    its dialog cannot be created, which had frozen explorer's desktop
    thread.
  * dcwin32 calls `GetDC(NULL)` before it starts explorer: win32k loads
    the system cursors at the first display DC, and classes registered
    before that kept a NULL cursor (an hourglass over the desktop).
  * Open: explorer exits on a CRT assert in `CDefView.cpp:1043` (Details
    view columns, `SHGetLVColumnSubItem`); dcwin32 starts it again.

## Source layout

```
toolchain-sh4.cmake                         CMake toolchain (sh-elf-gcc + sh-pe binutils)
boot/sh4/                                   Dreamcast boot stub (1ST_READ.BIN), its FAT reader, and CDI packaging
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
boot/sh4/dreamcast.inf                      registry settings of the Dreamcast boot
boot/sh4/drivers/                           drivers loaded from the card (null, dcvideo, dcmaple)
boot/sh4/win32k/, gui/                      win32k.sys, ftfd.dll, framebuf.dll; gdi32, user32, advapi32, winsrv, kbdus
boot/sh4/desktop/, cpprt/, com/             explorer's DLLs (comctl32...), C++ runtime, COM (rpcrt4, combase, coml2, ole32, oleaut32)
boot/sh4/shell/                             shell DLLs (shlwapi, shell32, shdocvw, browseui, userenv...) and explorer.exe
boot/sh4/apps/                              Control Panel, applets and accessories (rundll32, control, comdlg32, sysdm...)
dll/win32/kernel32/client/sh4/              fiber stubs
dll/ntdll/dispatch/sh4/                     ntdll user-mode dispatchers and system call stubs
ntoskrnl/config/sh4/                        hardware description keys (machine, CentralProcessor)
drivers/base/bootvid/framebuf/              reused unchanged (lfbbvid)
drivers/storage/dcsd/                       SD card over SCI or SCIF: SPI core (stub + kernel) and disk driver
drivers/video/dcvideo/                      video device of the PowerVR2 frame buffer
drivers/input/dcmaple/                      Maple bus keyboard, mouse and controller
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
