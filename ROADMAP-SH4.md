# ReactOS on the Dreamcast: roadmap to a complete basic desktop

Goal: everything a user expects from a basic ReactOS desktop works on the
console: the Control Panel and its property pages, the accessories
(Notepad, Paint, Calculator, WordPad...), the system tools (Task Manager,
Registry Editor, Device Manager, services), logon and shut down, the hard
disk, the GD-ROM drive, sound and the network. The audience is G1 ATA
hard disk owners, so a paging file is assumed.

Each stage builds the upstream modules unchanged where it can (SH-4 fixes
go upstream-style, marked `_M_SH` where they are port-specific), ends with
a console test of the listed acceptance items, and records the free
memory before and after. Order: what the user sees first, then what the
later stages depend on.

Built so far: kernel, HAL and drivers (SD card, video, Maple input,
paging file), csrss/winsrv, win32k, gdi32, user32, comctl32 (5.82 and,
through winsxs, 6.0), the COM DLLs (rpcrt4, combase, ole32, oleaut32),
shell32, shlwapi, shdocvw, browseui, explorer, cmd.exe; the full advapi32
and setupapi, a small userenv; the persistent registry on the card.
dcwin32.exe stands in for winlogon and userinit.

Progress (update at every console-confirmed step; details in
PORTING-SH4.md, history in `git log`):

* 2026-12-14, before stage 1: persistent registry (62880511); shell file
  operations without COM marshaling, display started before the shell
  (db263f89).
* Stage 1, first part done (f4711090, CDI reactos20261214_2041): rundll32,
  control, comdlg32, winspool, powrprof, sysdm.cpl, full advapi32 and
  setupapi. Console-confirmed: My Computer > Properties shows System
  Properties (Sega Dreamcast, SH-4 SH7091 200 MHz, 15 MB); `control`
  lists 6 objects.
* Side-by-side comctl32 6.0 (winsxs on the card): the Start button shows
  the ReactOS logo; renaming and properties work with the v6 controls.
* Stage 1 done, stage 2 mostly (CDI reactos20261214_2041): console.dll, access.cpl, intl.cpl, input.dll and
  getuname.dll; the Control Panel lists System, Accessibility, Regional
  and Language Options and Console, and each opens (intl's Languages >
  Details opens input.dll); cmd's Properties opens console.dll. Notepad
  saves and reopens a file on the card, Calculator computes, Registry
  Editor edits the persistent registry (kept across a reboot), winver,
  magnify, fontview and clipbrd run.
* Paged pool of 16 MB (address space), riched20 built early (CDI
  reactos20261215_0041): Solitaire and Spider play, fast (their 2.1 MB
  strip of card bitmaps fits); Character Map selects and copies a
  character. Spider's right columns do not fit 640x480, even maximized.
* RtlUnwind left the last unwound SEH frame on the exception list (the SH
  RtlpSetExceptionList, CDI reactos20261215_2045): Task Manager opens, and
  its Applications, Processes and Performance tabs work; the SEH frame
  list check reports nothing across the desktop.
* Milestone tag console-ok-control-panel (79f3fc09).
* Stage 2 done (CDI reactos20261215_2128 + spider.exe): dcwin32 makes
  the Start menu, desktop and Quick Launch shortcuts from shortcuts.inf
  (programs not built are left out); every accessory starts from the
  Start menu; Task Manager ends a process; Spider fits 640x480 with
  narrower cards (56 pixels); a sent message's KEVENT is in nonpaged
  memory now (win32k stopped on a page fault at DISPATCH_LEVEL with four
  programs open; the same load ran without a stop afterwards).
* Boot presentation done (CDI reactos20261216_2102): a default boot shows
  the clean stub screen for 5 seconds (logo, version, RAM, SD card, a
  countdown), then the kernel's logo with its bar up to the desktop, no
  black screen in between; a button or a key at power-on or during the
  countdown gives the diagnostic screen and the kernel text. The kernel
  resources cost 21.5 KB.
* Stage 3, WordPad (63f262fd: riched32, msftedit, wordpad.exe on the
  card): the Start menu shortcut appears by itself, WordPad edits and
  saves RTF and plain text, write.exe starts it. Open: once, after "Save
  as" plain text and the formatting warning, explorer restarted (before
  the serial log was on; not reproduced); memory was down to 436-600 KB
  free with WordPad, its file dialog and explorer.
* Stage 3, imaging (console-confirmed): zlib, libpng, libjpeg, libtiff,
  propsys, mlang, windowscodecs, gdiplus, shimgvw, mspaint, plus mpr and
  atl100. Paint draws with every tool (text included), saves and opens
  BMP and PNG; a picture opened from explorer shows in the image viewer.
  atl100's registrar also lets shdocvw's Wine classes register (it failed
  with E_NOINTERFACE since stage 1).
* Named pipes (console-confirmed): npfs.sys on the card, a system-start
  service; dcwin32 adds the service to a card registry made before it
  and loads it before the shell. Explorer's Back no longer freezes
  (open issue 3).
* Stage 3, the rest (console-confirmed): desk.cpl (Display Properties:
  a BMP background centered or tiled, the screen saver preview,
  Appearance, Settings), fontext (the Fonts folder lists the fonts, a
  double click opens fontview) and zipfldr (Send To > Compressed folder,
  Extract All), the two extensions registered by dcwin32 with the shell
  DLLs. desk.cpl asks for themeui.dll (visual styles), not built; its tabs
  work without it. The background (a PNG, which desk.cpl saves as
  Wallpaper1.bmp) is there again after a restart: dcwin32 applies the
  user's settings as userinit does (per-user parameters, system colors,
  wallpaper). Stage 3 is done.
* Ahead of their stages (console-confirmed): main.cpl (Mouse, Keyboard;
  its Hardware tabs stay empty until devmgr), regsvr32, the logon.scr
  screen saver, and the command-line utilities attrib, chcp, clip, comp,
  doskey, fc, find, help, hostname, mode, more, reg, replace, sort,
  taskkill, tasklist, timeout, tree, where and xcopy (boot/sh4/cmdutils;
  sort is an ANSI main program: boot/sh4/msvcrt/maincrt.c). All of it on
  the card, loaded only when used. With npfs, cmd's pipes work
  (dir | sort, dir | find, dir | more); xcopy, where and regsvr32 checked.
* Stage 4, batch A (console-confirmed): the services layer. lsass
  (lsasrv, samsrv, msv1_0), services.exe, rpcss and eventlog on the card
  (boot/sh4/services); dcwin32 starts services.exe and lsass.exe as
  winlogon does and waits for LSA_RPC_SERVER_ACTIVE and the SCM start
  event (LSA up in 2.2 s, SCM in 2.5 s). tasklist shows the four
  processes; the auto-start services that are not built (DcomLaunch,
  Themes, Spooler, ...) fail at once with error 2. Cost: about 1 MB of
  free memory at start (2456 KB free before, 1464 KB after), idle desktop
  still near 2 MB free; the user finds the system about 20% slower.
  Deleting services.exe from the card skips the layer. Found on the way, a
  PSEH2 bug of the SH-4 (gcchack) macros: _SEH2_YIELD(break) popped the
  frame a second time at _SEH2_END (its break only left the macro's own
  loop); a kernel thread with no outer frame (the SRM command port's
  listener, NtListenPort, on lsass' connection) bugchecked with 0x1E.
  The try scope and _SEH2_YIELD are plain blocks now, so the break leaves
  the code's own loop or switch, as with MSVC and PSEH3; it fixes about 40
  such uses (kernel, win32k, ntdll, smss) whose except blocks had never
  run on the console.
  Notes for batch B: the hive has SystemSetupInProgress=1 (services.exe
  logs "ReactOS Setup currently in progress" and does not save the last
  known good control set; winlogon would run "setup -newsetup"); the
  services log "RegisterEventSourceW failed 1722" until eventlog is up;
  CLSID_StdComponentCategoriesMgr (0002e005-...) is not registered (ole32's
  registration).
* Stage 4, batches B and C (console-confirmed: auto logon, log off and
  log on, shut down to the "safe to turn off" screen, restart to the
  GDEMU menu; Services, Device Manager, Event Viewer, msconfig, Power
  Options, Add Hardware and the Keyboard/Mouse Hardware tabs open and
  work; the second boot skips the shell registration and shortcuts):
  - B, the logon (boot/sh4/logon): winlogon, msgina, userinit, secur32;
    userenv now built from upstream (profiles: CreateUserProfile copies
    Users\Default and loads its ntuser.dat). dcwin32 stays the initial
    command: it prepares the card's LiveCD registry as setup leaves an
    installed one (SetupType 0, AutoAdminLogon of Administrator with no
    password, DisableCAD, Shell = "dcwin32.exe shell explorer.exe",
    ProfileList\S-1-5-18 = Users\Default, the .DEFAULT template without
    the LiveCD's NoLogoff policies, Users\Default\ntuser.dat saved from
    .DEFAULT with RegSaveKey; the user locale, Control Panel\International
    Locale, which text-mode setup writes and winlogon's SetDefaultLanguage
    needs, else the logon is undone silently: first test looped on the
    logon dialog; the profiles made without it get it too, through
    RegLoadKey), starts winlogon and waits on it, giving the account
    rights of inf\defltwk.inf through the LSA once it runs (syssetup's
    InstallPrivileges: without them the user's token had no privilege, no
    shut down, no traverse); ntmarta.dll (logoff gives its thread a
    security descriptor through it: logoff stopped halfway); "dcwin32
    shell" registers the shell and keeps explorer (restarted only after a
    crash; a normal exit is the logoff). Holding Shift at boot shows the
    logon dialog. HalReturnToFirmware (restart) turns the MMU off and
    jumps to the reset vector (0xA0000000) with SR as after a reset.
    Deleting winlogon.exe from the card brings back the session of
    dcwin32 alone.
  - C, the system tools (boot/sh4/system): svchost.exe with dcomlaunch.dll
    and umpnpmgr.dll (PlugPlay, made automatic as syssetup does), newdev,
    devmgr and devmgmt (Device Manager), servman (Services), eventvwr,
    msconfig, runonce, powercfg.cpl, hdwwiz.cpl; main.cpl's Hardware tabs
    delay-load devmgr. devmgr is built with RTTI (dynamic_cast between its
    tree nodes): boot/sh4/cpprt/rtti_sh4.cpp has the Itanium ABI class
    type_info kinds and __dynamic_cast (sh4_um_rtti, linked only by the
    modules that need it). ole32 and oleaut32 now carry their registry
    scripts (widl -r) and dcwin32 registers them with the shell DLLs.
    dcwin32 makes an automatic service whose program or svchost DLL is not
    on the card a demand-start one (marked DcDemoted, automatic again when
    the file appears): with svchost.exe on the card the LiveCD's netsvcs
    services would start an svchost for nothing on each boot.
  - Found in the console tests and fixed: smss (_SH4_) no longer bugchecks
    0xC000021A when the shut down terminates dcwin32, its initial command
    (on a PC that is winlogon, which the shut down spares): it then waits
    on csrss only. The kernel stack of a new thread needs physically
    contiguous pages (P1): MiSh4EvictForStack now looks at all the memory,
    tries the runs needing the fewest section pages paged out first, and
    takes each page as soon as it is free (other threads took them before:
    cmd failed to open, consrv had no window thread); up to 6 small stacks
    of ended threads are kept. The loader rejected the card's SYSTEM hive
    when the FILE outgrew its room (the kernel never makes a hive file
    smaller: 2.3 MB file, 444 KB hive) and booted the carried hive, MININT
    (LiveCD language dialog, nothing kept): it now checks the hive's own
    size. A 64 KB file named C:\ProgramData (a folder that lost its
    directory flag, 12/12) made every all-users folder fail: dcwin32
    renames such a file ProgramData.dcfile and makes the folder. RpcSs,
    which makes itself a NetworkService service, runs under LocalSystem
    (no NetworkService profile hive in memory; old account kept in
    DcAccount). dcwin32 marks its phases in the SOFTWARE and SYSTEM hives
    (BootPhase, BootNumber) and reports the last one kept at boot, and
    logs a memory census 2 minutes after winlogon starts.
* Stage 4 done (console-confirmed: Device Manager lists the computer, the
  display adapter, the keyboard, the mouse, the controller and the SD
  card, each "working properly"; the Keyboard/Mouse Hardware tabs list
  their device; Task Manager's Applications tab switches to Notepad; the
  device nodes persist across boots):
  - The Dreamcast's drivers keep making their devices in DriverEntry, and
    also take part in Plug and Play (sdk/include/reactos/drivers/sh4/
    dcpnp.h): AddDevice puts a function device on the root-enumerated
    node, which passes the PnP and power requests down, fails the queries
    to stop or remove and says it cannot be disabled. dcwin32 writes the
    nodes (Enum\Root\DC_VIDEO, DC_KEYBOARD, DC_MOUSE, DC_CONTROLLER,
    DC_SDCARD; HTREE\ROOT\0 becomes the "Sega Dreamcast (Hitachi SH-4)"
    computer, so umpnpmgr no longer tries to install it), the DcSd service
    key for the driver built into the kernel, moves aside the class
    filters not on the card (kbdclass, mouclass, partmgr, kept in
    DcUpperFilters/DcLowerFilters: a missing filter fails the node) and
    asks the kernel to enumerate the tree (10 ms once the nodes exist).
    First test: Code 31 (failed add) on the nodes of dcvideo and dcmaple,
    the card still had their old files (the log's line numbers told).
  - iernonce.dll (RunOnceEx, run by explorer at logon) is built with
    _ATL_NO_EXCEPTIONS, like devmgr: upstream wants exceptions for ATL
    only, iernonce itself has no try/throw. No stage 4 module throws, so
    the C++ exception runtime waits for the first module that does.
  - dcwin32 no longer writes its "running" phase every minute (the
    registry flush of the diagnosis); the census stays. Memory 2 minutes
    after winlogon starts: 876 KB zeroed and 932 KB standby (stage 4
    adds services, lsass and winlogon: about 1.8 MB free, from 2 MB).
* Stage 5, first part (console-confirmed: a 120 GB SATA SSD on the G1 ATA
  mod through an IDE adapter, loaded by dcload-serial; My Computer shows
  C: the SD card, D: the SSD's FAT32 partition with its files, E: the
  GD-ROM drive):
  - drivers/storage/dcg1: g1bus.c (freestanding, shared with the boot
    stub) drives the G1 ATA bus: the disk (device 1) by multiword DMA 2
    only, the GD-ROM drive (device 0) by Sega packet commands and
    programmed I/O. Device scan and DMA sequence follow DreamShell's
    isoldr (dev/ide/ide.c, GPL-2). dcg1.c, built into the kernel (it can
    become the boot disk): \Device\HarddiskN with its primary partitions,
    \Device\CdRom0 with the TOC, sessions and CD_READ; DMA straight into
    the request's pages when they are aligned and contiguous, else through
    a one-page buffer. The disk is read-only until Services\DcG1
    WriteEnabled = 1. First numbers: 1 MB read by DMA in 77 ms (13 MB/s).
  - A program started by dcload-serial can find the G1 bus closed (every
    register reads 0xFF): the Holly opens it only after watching the boot
    ROM cross the bus. DcG1Init redoes that check when it has not passed
    (as KallistiOS cdrom_init() does); the stub reports the state.
  - The boot stub probes the disk by programmed I/O and shows it on the
    clean screen ("G1 ATA disk, 111 GB"), the start of a boot without SD.
  - Drive letters: the boot partition gets C: before any other disk (a
    second fixed disk took C: first); IopComputeHarddiskDerangements left
    pool leftovers for a disk without an ARC name (the G1 disk), read as
    disk 0: the SD card got C: and D:, the SSD none.
  - cdfs.sys on the card, loaded by dcwin32 when \Device\DcGdRom exists
    (built with -fgnu89-inline: cdfs has non-static __inline functions).
  - Left: the disc's files in E: (to check), writes and the paging file on
    the disk, format/chkdsk, the system on the disk (no SD card). With the
    disk and the CD drive opening My Computer pages a lot.
* Stage 5, second part (console-confirmed, build 1732: E: lists the
  dcload-serial disc; D: lists and opens files; with writes on, the paging
  file on D: and a folder made in Explorer, found on a PC afterwards):
  - GD-ROM reads: the drive pauses between the data blocks of a read with
    neither BSY nor DRQ; the read stopped after 4 KB and the drive kept the
    G1 bus, so every disk command failed after it. A packet command now
    ends on the interrupt reason (command, to the host) or with all its
    bytes; a drive still offering data is drained before a device change.
  - FastFAT: the first scan of a large FAT32 volume (more than 65536
    clusters: one free count per window) reads the FAT from the disk in
    32 KB pieces instead of through the cache, which held the whole FAT
    (14 MB for the 111 GB SSD) and ran the memory out at boot. A create
    that would write on a write-protected fixed disk fails without the
    verify (another whole FAT scan) and without the pop-up.
  - Paging file: the bitmap marks the pages between the current size and
    the maximum used, so no write goes past the end of the file (FastFAT
    bugchecked FAT_FILE_SYSTEM 0x23 opening a PNG).
  - Services\DcG1 PagingFile = 1 (with WriteEnabled = 1): dcwin32 writes
    PagingFiles for the G1 disk's letter, from the next boot on; with 0,
    or without the disk, the paging file stays on C:, so a boot from the
    SD card alone keeps paging on the card. The disk's write cache is
    flushed every 2 s while it holds unwritten data, and at shut down.
  - Page writer: 490 to 1000 KB/s on the SSD, 270 to 400 KB/s on the SD
    card; the system still pages all the time (0.5 to 1.5 MB free), so
    the gain felt is small: memory is the limit now.
  - Left: format/chkdsk (fmifs, vfatlib), the system on the disk (no SD
    card), less memory used.
* STAGE 5 DONE (console-confirmed, build 1822, tag
  console-ok-stage5-g1-boot): the system boots from the G1 ATA disk, with
  or without an SD card.
  - The boot stub looks for \ReactOS\System32\Config\SYSTEM (or
    SYSTEM.ALT) on the first partition of the G1 disk; when it is there,
    that disk is the boot disk, before the card, and its hive is read by
    programmed I/O (dcfat.c reads through a sector reader: card or disk).
    Otherwise the card boots as before. The clean screen says where the
    system is. To boot from the card with both present: rename the disk's
    \ReactOS (or take the disk out).
  - The kernel keeps the boot disk's signature and checksum from the
    loader block; dcg1 takes writes on the system's disk without
    Services\DcG1 WriteEnabled. C: is the disk, then the card if present,
    then the GD-ROM drive.
  - Setting up: copy \ReactOS (with its Config) from the card to the
    disk's first partition; the first boot from the disk may still page
    where the card's registry said, dcwin32 puts PagingFiles on C: for
    the next one.
  - Numbers: the shell is up 27 s after the kernel starts (45 to 54 s
    from the card); the page writer moves 2 to 3 MB/s to the paging file
    on the SSD (270 to 400 KB/s to the card).
  - Deferred by choice: format/chkdsk (fmifs, vfatlib). Next: less memory
    used (the system pages all the time with 16 MB).
* Memory, first round (console-confirmed, builds 1905 to 2118, tag
  console-ok-memory-1): about 1.7 MB of RAM back, by what the census
  (SystemFullMemoryInformation, printed by dcwin32) showed.
  - Section page table slices of 32 pages (was 256): 'MmPt' nonpaged
    pool 457 -> 77 KB.
  - The DLLs packed from 0x7CC00000 by how often they are loaded
    (boot/sh4/pe/bases.cmake, checkbases.py) and a 512 KB user stack
    reserve (was the linker's 2 MB): page tables 964 -> 624 KB (explorer
    96 -> 44, services 76 -> 32).
  - win32k (a DBG build) read the whole 1 MB GDI handle table at every
    GUI process exit (DbgGdiHTIntegrityCheck): 1028 KB of it stayed in
    memory, now 148 KB. Off on SH-4, with the USER heaps' free checking.
  - Pool tag tracker of 512 entries (was 2048).
  - Measured, kept as they are: kernel stacks (76 small of 12 KB, 20
    large of 16 KB, 1.3 MB; the deepest small one used 6.9 KB, no guard
    page in P1), the USER heap (324 KB), the kernel image (2.2 MB), the
    old memory manager's areas and rmaps (~250 KB).
  - Left for later: 8 KB kernel stacks for user threads, fewer service
    processes and threads, a release (DBG=0) build, a pageable kernel.
* Stage 6, first part: wave output (console-confirmed, tag
  console-ok-stage6-sound): the startup sound plays at logon, PlaySound
  and waveOut work (44100/22050/11025 Hz, 16 and 8 bits, stereo and mono,
  no underruns).
  - dcaica.sys (drivers/sound/dcaica): NT4 wave driver, \\.\WaveOut0;
    the SH-4 drives two AICA channels over the G2 bus (no ARM firmware;
    register use after KallistiOS), rings of 16384 samples refilled by a
    20 ms timer DPC, silence kept ahead of the data, the tail plays out
    after the close. Loaded by its Root\DC_AICA node (dcwin32).
  - dcaica.drv (dll/win32/dcaica) on MME-Buddy, winmm, msacm32 and the
    wave mapper msacm32.drv (boot/sh4/media); system sounds in
    \ReactOS\Media; winlogon does not wait for wdmaud on SH-4.
  - IRP_MJ_CREATE: ReactOS passes what is left to grant as
    SecurityContext->DesiredAccess (nothing, once granted): the driver
    reads AccessState->OriginalDesiredAccess. MME-Buddy keeps the handle
    of an open whose format fails: dcaica.drv closes it.
  - KeStallExecutionProcessor stalls about 13% short (the AICA's position
    showed it: 755 samples in "20 ms" at 44100 Hz).
* Stage 6 (console-confirmed, build 1556, tag console-ok-stage6): the
  media player plays the test AVI (160x120 RLE, 15 fps, 11025 Hz PCM,
  boot/sh4/media/mkavi.py) through the upstream mciavi32, picture and
  sound together in 4 s, every time; mmsys.cpl, sndvol32, sndrec32,
  mplay32 with mciwave, winmine, osk and the message box sounds work.
  - Two kernel FPU bugs under it, there since the start: a new user
    thread started with SR.FD clear, so it ran on the FPU registers of
    their owner, each thread corrupting the other's (mciavi's player
    keeps its double clock in fr12-fr15: frames all due at once, or a
    player that never waited); and the creating thread's FPU state was
    overwritten by the new thread's initial context. Fixed in
    KiInitializeContextThread; every return to user mode now sets SR.FD
    for a thread that does not own the FPU (KiSh4CheckUserFpuEnable,
    which reports any case it had to fix: none so far).
  - MME-Buddy: waveOutWrite hands the header to the sound thread in a
    user APC instead of waiting for it (mciavi holds its lock around the
    write, and its WOM_DONE callback takes that lock); the sound thread
    runs at THREAD_PRIORITY_TIME_CRITICAL, like the player it feeds.
  - dcaica: mixer line change notifications (the volume and mute of the
    tray icon follow sndvol32 and mmsys.cpl live), pause.
  - stobject with only its volume icon, behind HKLM\SOFTWARE\ReactOS-DC
    TrayIcons (default 1): free memory measured with it on and off, no
    difference beyond the trimmer's 0.6 to 2.4 MB swing.
  - Mm diagnostics kept from crashes seen once during this stage (a PFN
    assertion, a garbage PTE): they have not fired since.
* 2026-12-21: Shut Down no longer bugchecks with FAT_FILE_SYSTEM: the
  paging files stay open until power off, as on Windows (ca1783de).
* Stage 6b, first part (console-confirmed, build 20261221_1951, tag
  console-ok-stage6b-16bpp): 16 bits per pixel by default, 32 switchable
  live and kept across reboots; the 2D benchmark (`dcwin32 gdibench`)
  takes 7.7 s in all at 16 bpp (23.8 s before the page color fix), 11.3 s
  at 32 bpp.
  - dcvideo.sys: modes 0 (32 bpp, 0888) and 1 (16 bpp, 565); the frame
    buffer mapped cached write-through (Device0\DcVramCache, default 1:
    fills 3.7x faster than uncached); mode 0 restored at a bugcheck.
  - win32k saves the display settings to the adapter key from
    DEVICEMAP\VIDEO (it went through the monitor list, empty here, so a
    change never reached the registry).
  - Page colors: a page is taken from the free, zeroed or standby lists
    in the cache color of the address it is mapped at (demand-zero, copy
    on write, PEB/TEB, kernel stacks, nonpaged pool, driver and section
    pages), so it no longer has to be mapped uncached. The run-to-run 2.4x
    slowdowns were win32k's own pages mapped uncached for their color.
    Trace: "Mm colors" (pages mapped uncached) before each "Mm trim".
  - Profiler: the HAL's TMU2 drives KeProfileInterrupt (NtCreateProfile);
    gdibench prints the top 256-byte buckets of the kernel and user
    modules. At 16 bpp win32k takes 79% of the samples, ftfd 9%.
  - Icons with an alpha channel keep a 32-bit color bitmap at any display
    depth (user32 cursoricon.c), as on Windows; win32k selects a 32-bit
    bitmap into a memory DC of a 16-bit display; comctl32's
    ImageList_GetIcon keeps 32 bits for a 32-bit list. The soft icon
    shadows and the shortcut arrow show at 16 bpp ("Shell Icon BPP" 32 is
    set once by dcwin32).
  - Alignment fixups split a misaligned 32-bit access at an even address
    in halfwords: video RAM drops byte writes (the display applet's
    monitor came out striped yellow); DIB_16BPP_TransparentBlt writes one
    pixel at a time. memcpy and memset write halfwords at their edges.
  - Zeroing a page through its P1 address now writes back the cache lines
    before it is mapped uncached (stale dirty lines overwrote it later).
  - The temporary timing traces in mciavi32 and MME-Buddy are gone.
* Stage 6b, text (console-confirmed, build 20261221_2102, tag
  console-ok-stage6b-text): gdibench 5.07 s in all at 16 bpp (7.8 s);
  a 54-character TextOut 2.6 ms transparent (6.9 ms), 3.7 ms opaque
  (8.2 ms).
  - IntExtTextOutW points one glyph surface at each glyph's bits (it
    created and deleted a GDI bitmap per character); the glyph cache has
    64 hash buckets (a walk of up to 256 entries per character); the
    kerning of 256 glyph pairs is cached by face, size metrics and glyphs;
    AlphaBltMask blends a 565 destination in place.
  - gdibench profiles each test on its own. The copies and fills are 90%
    the copy and fill loops themselves: video RAM moves 23-27 MB/s with
    32-bit stores, and the source prefetch added to memmove changed
    nothing. A 16x16 fill costs 118 us, spread over the GDI call path
    (xlate and brush setup, object locks, the user batch).
  - Live switches between 16 and 32 bpp keep the taskbar icons (explorer
    reports an icon the image list refuses, "Taskbar: no icon").
  - Left for this stage: faster writes to video RAM (store queues,
    measured first), the per-call cost of small GDI operations.
* Stage 6b, store queues (console-confirmed, build 20261221_2154, tag
  console-ok-stage6b-sq): at 16 bpp a full screen fill 12.4 ms (23 ms),
  a full screen scroll 25 ms (40 ms), a full screen memory to screen copy
  9.5 ms (23 ms); window moves, menus and scrolling draw correctly.
  - The boot stub measures the video RAM by write method (MMU off):
    single 16/32/64-bit writes 16-33 MB/s, store queues and movca.l line
    write-backs 81 MB/s, cached reads 42-48 MB/s, uncached 8 MB/s.
  - The TLB miss handler maps the store queue area 0xE0000000-0xE07FFFFF
    to the video RAM in 1 MB pages, outside the memory manager; dcvideo
    tests two bursts at load and hands the alias to framebuf
    (DcStoreQueues = 0 in the Device0 key switches it off).
  - framebuf hooks DrvBitBlt: solid fills and same-format copies to the
    screen write the 32-byte middle of each row through the store queues
    and invalidate those cached lines; everything else goes to EngBitBlt.
  - Fine profiles (64-byte buckets) of small fills and copies: no single
    hotspot in the per-call cost.
  - Seen in this run: text 5.2 ms transparent, with AlphaBltMask's mask
    reads stalling, after a working set trim that left 10071 kernel
    mappings uncached for their page color: ARM3 page faults still take
    pages of any color.
* Stage 6b, page colors and screen reads (console-confirmed, build
  20261222_1119, tag console-ok-stage6b-colors): gdibench 3.8 s in all at
  16 bpp (5.8 s); a 54-character TextOut 2.8 ms transparent (5.2 ms),
  3.4 ms opaque (5.9 ms), 2.4 ms into a memory bitmap; full screen fill
  9.2 ms (12.4 ms), invert 21.7 ms (39 ms), a 400x300 window move 10.8 ms
  (14.4 ms). Kernel mappings made uncached for their color: 40 in a whole
  session (10071 before the benchmark).
  - The uncached kernel mappings were not page faults (those already ask
    for the address color) but short mappings of existing pages at
    addresses of another color: the zeroing and copying of pages through
    a system PTE (MiZeroPfn, MiCopyPfn), hyperspace (MiZeroPhysicalPage)
    and MDL mappings. The first three now go through the page's P1 address
    (cached, always its own color) and write back and drop its lines when
    done, since the page may next be read uncached: a new page table whose
    PDE is written through MmSystemPagePtes (outside the self map, unseen
    by MiSh4PrepareValidPte) kept its zeros in the cache and asserted in
    MiAddMappedPtes in the first try. MDL mappings take system PTEs of the
    color of their first page (three more reserved, the ends released).
  - The trim report lists the most frequent callers of both kinds of
    color miss. Pages handed out in another color: about 290 in a
    session, two thirds of them by MmAllocPage (the ROS memory manager).
  - framebuf: DSTINVERT and solid PATINVERT through the store queues; rows
    read from the screen (dy = 0 moves, inversions) a cache line ahead
    with word loads. AlphaBltMask blends 565 pixels inline.
* Stage 6b, alpha icons (console-confirmed, build 20261222_1119 kernel,
  tag console-ok-stage6b-icons): a 32x32 alpha icon through
  ImageList_Draw (the desktop and folder icons) 1.09 ms (2.70 ms the first
  try of the new test), through DrawIconEx 0.65 ms (0.77 ms). Icons,
  shortcut arrows and selected icons look right.
  - win32k: DIB_SH_FastAlphaBlend, for a 32 bpp source with or without
    per-pixel alpha onto a 565 or 0888 surface, not stretched (called
    first by DIB_16BPP_AlphaBlend and DIB_32BPP_AlphaBlend): no division
    (x / 255 = (x + 1 + (x >> 8)) >> 8, exact for x <= 255 * 255; the
    generic code made 6 to 10 library divisions a pixel), 565 rows through
    a stack buffer written back by words, the next row prefetched.
  - comctl32 (all three copies): the premultiply in alpha_blend_image
    without division; the work DC and 32 bpp DIB section kept in the
    image list (taken while used, so two threads drawing from the system
    image list each have one); a transparent alpha image no longer makes
    the DC and bitmap ImageList_DrawIndirect does not use for it.
  - dcwin32 drag [explorer]: drags its own window (or a folder window)
    by SendInput through the real move loop, in four directions and a
    circle, over an empty area and over the desktop icons, with a profile
    of each. The dragged window always keeps up (every step moved, no
    repaint); the cost is the desktop behind it, repainted by explorer:
    about 45 ms of CPU a 16-pixel step over an empty area, about 80 ms
    over the icon column (labels and icons). Windows open over the icons
    at the top left, so moving right or down uncovers icons and costs
    more than left or up.
* Stage 6b, fonts (console-confirmed, build 20261222_1119 kernel, tag
  console-ok-stage6b): creating, selecting and drawing with a new font
  object 1.61 ms (5.57 ms with the new cache off). Realizing a font (the
  first SelectObject of a new font object) compared every installed font,
  reading its names, building its outline metrics and setting its size:
  4.08 ms a font, now 0.31 ms (94 of 100 from the cache). Text looks
  right everywhere (bold captions, menus, icon labels, Marlett buttons).
  - win32k: the style and unique names cached with the family and full
    names (each read scanned the font's whole name table); a cache of 16
    realized fonts (LOGFONT to font object), emptied when the system font
    list changes and not used by a process with private fonts; counters of
    the font work (fonts realized by process, caller and font, outline
    metrics, name reads, size requests, glyphs rendered) reported and
    switched by a private ExtEscape (0x53480001 on a NULL DC).
  - dcwin32: gdibench "font, new each time" with the cache off and on;
    the font report after each drag phase; the drag test turns full
    window drag on for itself and puts the user's setting back.
  - Drag: explorer realizes 16 to 33 fonts a phase, all from the cache
    (about 1 ms); FreeType is no longer a visible cost of the trails.
    Turning off "show window contents while dragging" removes the trails.
    Stage 6b is closed here.
* SD card speed on the SCI (console-confirmed, build 20261222_1947, tag
  console-ok-sd-sci), against DreamShell's speed test on the same console
  and card (SD IO read 1395 KB/s, file system write 1007, read 1395):
  `dcwin32 sdtest` SD IO read 1395 KB/s (817 before), file system write
  1292 KB/s (878), read 1339 KB/s (951); no retry, no CRC error.
  - sdspi.c fast transfers, after KallistiOS's SCI driver: a block read
    by DMA straight into its destination (P1, lines dropped first), the
    bytes 64 behind the transfer bit-reversed in place and added to a
    table CRC16 while the CPU clocks the next ones in; a block to write
    bit-reversed into one of two cached buffers while the other goes out
    by DMA; the pause when the SCI switches direction 1.5 us (7). Off
    (Services\DcSd FastTransfers = 0, or IOCTL_DCSD_CONTROL) the earlier
    transfers. The boot stub now moves data blocks by DMA too.
  - dcsd: reads of up to 256 sectors a command straight into the pages
    of the request (8 through a buffer before); data to write read
    through P1 after its lines are written back and dropped.
  - dcwin32 sdtest: DreamShell's three tests (512 KB raw from the first
    partition, a 2 MB file written and read 256 KB at a time, unbuffered),
    with the earlier and the fast transfers, profiles, the driver's
    counters and a message box (no serial output with the card on the
    SCIF).
  - Debug output at 781250 baud (SCBRR2 = 1, exact; 57600 before): the
    log is polled, every byte kept the processor waiting (about 4.4 s up
    to the shell). Boot-time checks off unless asked for: dcaica's 200 ms
    bring-up test (Services\dcaica SelfTest), DcG1's 1 MB speed test
    (Services\DcG1 SelfTest; the check of reads in pieces stays, over
    64 KB). dcwin32 drag accepts a window a pixel off (it waited 3 s).
* SD card speed on the SCIF (console-confirmed, same build, tag
  console-ok-sd-scif-speed), the system booted from that card through GDEMU
  (DreamShell: SD IO read 735 KB/s, file system write 1194, read 735):
  SD IO read 672 KB/s (499 before), file system write 1127 KB/s (940),
  read 653 KB/s (572), 89-94% of DreamShell. The bit loop is the same as
  KallistiOS's (two port writes and a read a bit, nothing in between);
  the rest is the system itself running from the same card during the
  test (paging, its own reads) and the profile interrupts.
* PSEH cleanup (console-confirmed, tag console-ok-pseh-cleanup): the
  bring-up check of the user-mode SEH frame list (_SEH2_SH4_CHECK_FRAMES)
  is off, so every user-mode binary changed. The new layout exposed a cache
  alias in session creation: the session data pages were mapped at
  MmSessionSpace (color 0) and through global system PTEs of another color,
  one cached and one uncached, and a dirty line of the cached one wrote
  stale zeros over SessionGlobal->ProcessList (an assertion in
  MmAccessFault from MiSessionAddProcess when csrss joined the session).
  The global PTEs and the pages now take the colors of the MmSessionSpace
  addresses. The kernel's early serial port uses the default rate
  (781250 then, 223214 since stage 7), so the boot marker line reads
  right.
* Stage 7, first part (console-confirmed, CDI reactos20261223_0001, tag
  console-ok-network-dhcp): the BBA gets an address by DHCP, `ping`
  reaches the gateway (under 1 ms) and google.com by name (about 200 ms),
  `ipconfig /all` shows the lease and the DNS server. dcbba.sys, ndis,
  tcpip, afd and the Winsock, DHCP and DNS DLLs; the registry of the
  network comes from dcnet.inf. The first try stopped on the second boot:
  Linkage\RootDevice was REG_MULTI_SZ (netcfgx writes REG_SZ), so tcpip's
  bind failed, and the failed bind left NDIS calling a freed protocol
  block on the next link change. Both fixed.
* Stage 7, second part (console-confirmed, CDI reactos20261223_1116, tag
  console-ok-network-ui): Network Connections (ncpa.cpl, netshell,
  netcfgx) lists the BBA with its status, properties and TCP/IP
  properties, and its taskbar icon lights up with traffic; Date and Time
  (timedate.cpl, w32time) sets the clock from pool.ntp.org on "Update
  now", and the HAL writes it to the console's clock (the BIOS shows it).
  The W32Time service is manual: the clock is the console's. The default
  time zone is UTC (added to the list); Brasilia lost its daylight saving
  time (abolished in 2019). dcwin32's stamps take the file times as FAT
  keeps them (local time): a new time zone made every file look changed,
  and the boot that redid the network registry and the shell registration
  at once ran out of memory. explorer stopped twice at the start on stale
  values in its stack (netshell's enumeration, in iphlpapi): the stack
  growth of a large frame committed the live page at the old limit again,
  and MiFlushTbAndCapture rebuilt its PTE without the dirty bit (the SH-4
  write enable, which the trimmer reads). The growth leaves that page
  alone and the dirty bit is kept; kernel MDL mappings of a buffer take
  the color of its address, so a user page mapped uncached is not written
  through a cached alias. Clean in the boots since. A per-page history of
  the last memory manager events, printed with a user exception for the
  stack pages, stays in until the stage 9 stress test.
* Stage 7, third part (console-confirmed, CDI reactos20261223_1212, tag
  console-ok-https): `dwnl` downloads over HTTP and HTTPS (example.com,
  google.com) through urlmon and wininet; TLS is schannel on mbedTLS,
  with crypt32, rsaenh and bcrypt (SymCrypt, generic C). The root
  certificates are 44 of boot/bootdata/caroots.inf, in
  System32\caroots.bin on the card (mkcaroots.py), which crypt32 reads
  on SH instead of the host store. `arp -a`, `netstat -an`,
  `nslookup google.com` and `tracert -d 8.8.8.8` (15 hops) work. The
  CSP providers, the SecurityProviders list (schannel) and urlmon's zone
  defaults come from dcnet.inf. mbedTLS's timer uses
  QueryPerformanceCounter (no gettimeofday on GCC for Windows). dwnl
  printed "0 bytes downloaded" for replies without a length.
* Stage 7, fourth part (console-confirmed, CDI reactos20261228_0200, tag
  console-ok-netsurf): NetSurf 3.11 (win32 front end) browses over HTTP
  and HTTPS: example.com, frogfind.com, dreampipe.net, wikipedia.org.
  boot/sh4/netsurf/prepare.sh fetches netsurf-all 3.11 and curl 8.24
  and applies patches/; libcurl uses Schannel and zlib, with
  System32\ca-bundle.crt (the same 44 roots, from mkcaroots.py). libpng
  and libjpeg export what NetSurf needs. Fixes found on the way:
  - msafd's select() computed the timeout as tv_sec * 1000 in 32 bits:
    curl's "forever" (tv_sec = LONG_MAX) overflowed, the select failed
    with WSAEINVAL and every HTTPS fetch ended with curl code 55. Now
    64 bits.
  - schannel reports the context attributes curl checks after the
    handshake (stream, confidentiality, replay and sequence detection).
  - user32 linked stand-ins for usp10 (from before usp10.dll and delay
    loads existed): every ScriptStringAnalyse failed, and the edit
    control, which has no other way to place the caret, kept it at the
    first column (NetSurf's URL bar). user32 now delay-loads usp10.
  - The debug serial output runs at 223214 baud (781250 dropped bytes).
  - dwnl's progress line.
  - Start menu shortcut: Programs, NetSurf (media/inf/shortcuts.inf;
    dcwin32 makes it again when the file changes).
  The first TLS handshake takes about 12 s (5 s of key exchange in
  mbedTLS, 2.6 s reading the 44 roots, 2.6 s checking the chain), which
  is acceptable; NetSurf logs at DEBUG level.
* Stage 8, first part (console-confirmed, ELF reactos20261228_1746, tag
  console-ok-stage8-games): Doom and Simon Tatham's puzzles.
  - Doom (boot/sh4/doom): doomgeneric with a full screen GDI back end
    (doomgeneric_dc.c), the IWAD from C:\Doom (DOOM1.WAD, put there by
    the user), default.cfg and the saved games kept, its icon. The sound
    (i_dcsound.c): the effects and Chocolate Doom 2.2.1's OPL music
    (DBOPL) mixed on one waveOut stream at 11025 Hz. `-timedemo demo1`:
    5.97 fps (every tic drawn); play feels about 15 fps, a little less
    with the music. Speed work is left for later.
  - The OPL player had a race of Chocolate Doom's own: a callback taken
    from the queue ran after I_OPL_StopSong had freed its track, kept
    the old song playing from freed memory and broke the heap (Doom hung
    starting a level). Such a callback is now dropped.
  - dcaica.sys kept its whole 16384-sample ring full (1.5 s ahead at
    11025 Hz, the delay of every sound); it now stays 100 ms ahead.
  - The profiles had no AppData\Local\Temp (%TEMP%): dcwin32 makes the
    TEMP and TMP folders at logon (Doom writes each song there as MIDI).
  - winnt.h gave programs built with windows.h the Windows CE SHx CONTEXT
    (224 bytes, another register order; windows.h defines _SH_) instead
    of the port's (272 bytes, the kernel's): GetThreadContext wrote past
    the buffer. The _SH_ layout is no longer taken for _SH4_ (only
    doom.exe, which calls it, changed).
  - The puzzles (boot/sh4/puzzles): the 40 puzzles of the 2026-11-29
    snapshot with their Windows front end, one program each in
    \SystemRoot\Puzzles (6.7 MB), their icons from the collection's XPMs
    (mkicon.py), shortcuts in Games\Puzzles. compat/tgmath.h keeps their
    float math in float (msvcrt's sqrtf, sinf...) and adds round.
* Stage 8, second part (console-confirmed, ELF reactos20261228_2226, tag
  console-ok-stage8-winboard-putty): WinBoard, PuTTY and the FTP clients.
  - WinBoard (boot/sh4/winboard): XBoard 4.9.1's Win32 front end and
    Fairy-Max 5.0b, its engine, in \SystemRoot\WinBoard; a game played
    against the engine. Fairy-Max read an int at any byte offset of a
    char array (its K macro): the SH-4 traps on a misaligned load, the
    read now goes through a packed struct. Its hash table is 2^17 entries
    (1.5 MB) instead of 2^23 (96 MB), and the shortcut asks for 2 MB. The
    move history, evaluation graph and engine output windows are owned by
    the board and covered it at 640x480: they start hidden (View menu).
  - After that misaligned read the kernel stopped with bug check 0xF
    (SPIN_LOCK_ALREADY_OWNED, on KdpDebuggerLock), not explained yet
    (stage 9): KeBugCheckEx now prints the code, its parameters and the
    stack to the serial port before anything else.
  - PuTTY 0.85 (boot/sh4/putty): putty, psftp, pscp and plink in
    System32, without GSSAPI; the default font is Terminal 9 (OEM), the
    one fixed-pitch font of the card. Its one __thread variable
    (shinydialogbox.c) became a .tbss section over .idata, and the loader
    refused putty.exe as "not a valid Win32 application": it is a plain
    static now, and the PE link script fails the link on any thread-local
    variable (the images have no TLS directory). An SSH session to a
    Raspberry Pi, SFTP and SCP transfers both ways.
  - ftp.exe, ReactOS's BSD client (msvcrt's _fmode, _timezone and
    _daylight through their __imp_ pointers, ftp_sh4.h): an anonymous
    session and a download from ftp.gnu.org.
  - mk-archive.py: an object whose file name is already in the archive
    (PuTTY has several) no longer replaces the first one.
  - The taskbar network icon went away after each copy of the card:
    dcnet.inf wrote ShowIcon 0 each time dcwin32 applied it again. It is
    now 1, written only when missing, so the user's choice stays.
  - winsock.h is skipped after winsock2.h, as Microsoft's is.
* Stage 8, Lua (console-confirmed, ELF reactos20261228_2246, tag
  console-ok-stage8-lua): Lua 5.5.1 (boot/sh4/lua), lua.exe and luac.exe
  in System32 with the core linked in, the shortcut Programs, Lua, its
  icon from the release's logo (mkicon.py, the white background made
  transparent). The interactive prompt, 64-bit integers, os.date and
  os.difftime, errors with their traceback, a script run and compiled
  with luac. msvcrt's HUGE_VAL is a variable of the DLL (luacompat.h
  takes the compiler's infinity) and it has no _difftime64 (luacompat.c).
* Stage 8, the spreadsheet (console-confirmed, ELF reactos20261229_1632,
  tag console-ok-stage8-sheet): sheet.exe (boot/sh4/sheet), our own, in
  Accessories. 1024 rows by 64 columns, a formula engine after Excel's
  (operators, ranges, SUM, AVERAGE, MIN, MAX, COUNT, IF, AND, OR, ROUND,
  CONCATENATE and more, errors as #DIV/0!, #REF!, circular references),
  references that shift on copy and paste, bold, italic, alignment,
  decimals and percent, column widths. Files: its own .sheet, CSV (values
  only) and Excel's .xlsx (xlsx.c, with minizip and zlib): the first
  sheet read with its shared strings, styles, shared formulas and widths;
  a formula with a function it lacks, another sheet or a whole column
  keeps its saved value; written with formulas, their values and the
  styles, opened by Excel and LibreOffice. An .xls is refused with a
  message. Host tests: tests/calctest.c and tests/xlsxtest.c (with the
  workbook of tests/mkxlsx.py).
  - Italic in win32k: emulated italic (a face without an italic file, as
    Tahoma) slanted the outline only, and Tahoma has bitmap strikes from 8
    to 16 pixels, the sizes of the user interface, so nothing slanted. A
    glyph to slant now loads from the outline (FT_LOAD_NO_BITMAP).
* Stage 8, the presentation program (console-confirmed, ELF
  reactos20261229_1901, tag console-ok-stage8-slides): slides.exe
  (boot/sh4/slides), our own, in Accessories. Slides of 640 by 480 units,
  the Dreamcast's screen, in three layouts (title, title and content,
  picture), paragraphs at four levels with or without bullets, text made
  smaller to fit its box, background and text colors (automatic black or
  white). Pictures PNG, JPEG and BMP (picture.c: our own PNG and BMP
  decoders, libjpeg with setjmp/longjmp for its errors, the JPEG decoded
  at 1/8 to 1/1 of its size), made 640 by 480 at most when inserted and
  kept on the card: those of the file read from it, those inserted since
  in a temporary file. Its file (.slides) is a ZIP of a text part and the
  pictures. Undo and redo of 30 steps, a full screen show (keys, mouse,
  a slide by its number, black and white screens). Host tests:
  tests/pictest.c (with the pictures of tests/mkpics.py), with ASan and
  UBSan.
  - PowerPoint (console-confirmed, ELF reactos20261229_2053, tag
    console-ok-stage8-pptx): pptx.c reads a .pptx (.ppsx, .pptm, .potx):
    of each slide the title, the text with its levels (text boxes, groups,
    the rows of tables, the fallback of mc:AlternateContent), the largest
    PNG, JPEG or BMP picture (taken out to a temporary file), the
    background of the slide, its layout or its master with the theme's
    colors (lumMod, lumOff, tint, shade, a gradient's first color), the
    text color and the bullets named or inherited; a note says what was
    not read. It writes 4:3 slides with the boxes of slide_layout (moved
    from render.c to doc.c), the text at the size drawn (render_text_fit)
    and explicit fonts, colors and bullets; LibreOffice opens and draws
    them as the program does. Saving over another program's .pptx asks
    first. `slides.exe /show <file>` shows a file and ends. Host tests:
    tests/pptxtest.c with tests/mkpptx.py (a presentation as PowerPoint
    writes one), 91 checks.
  - File types (dcnet.inf, [DcNetwork.FileTypes]): .sheet, .xlsx and .csv
    open in sheet.exe, .slides and .pptx in slides.exe (with a Show verb),
    with their icons.
* Stage 8, Remote Desktop Connection (console-confirmed, ELF
  reactos20261229_2146, tag console-ok-stage8-mstsc): ReactOS's mstsc.exe
  (base/applications/mstsc, rdesktop's RDP 5 client with a Win32 window),
  built unchanged through sh4_accessory in boot/sh4/inet, in Accessories >
  Communications. TLS through schannel (WITH_SSL); no CredSSP, so the
  server must not require Network Level Authentication. A Windows 10
  session at 16 bits: the desktop, the Start menu, the keyboard and the
  mouse, in a window with scroll bars. 1564 KB free after the session,
  as before it.
* Stage 8, C++ foundation (console-confirmed, ELF reactos20261230_0038,
  tag console-ok-stage8-cxx): C++ exceptions, RTTI and the STL for the
  user-mode modules, in C++98.
  - Exceptions: the toolchain's libsupc++ and libgcc's DWARF unwinder,
    linked into each module that uses them (sh4_cxx_exceptions,
    sh4_accessory EXCEPTIONS). cpprt/cxxeh_sh4.cpp gives them the
    KallistiOS thread calls they expect (mutexes, condition variables,
    once, keys) on Win32, a getenv for the emergency pool and the
    terminate handler (the message on the console, or in a message box
    for a GUI program, then abort). crtinit_sh4.c (sh4_um_crtinit_eh)
    registers the module's .eh_frame, gathered by the linker script from
    Sh4EhFrameBegin to a 0, before the constructors.
  - sh-pe-ld leaves R_SH_REL32 unapplied, so the unwind tables use
    absolute pointers: -fno-dwarf2-cfi-asm for our code, pe/fix-ehframe.py
    on copies of libsupc++ and libgcc (the CIE encodings lose pcrel, the
    relocations become R_SH_DIR32; the base relocations follow).
  - The STL: STLport from sdk/lib/3rdparty/stlport (the toolchain's
    libstdc++ has a 4-byte wchar_t), with Win32 file IO and the native
    exceptions, linked statically (sh4_um_stlport); cpprt/include has the
    <cxxx> headers it needs over our CRT.
  - cpprt/tests: cxxtest.exe (14 checks: throw and catch, destructors on
    unwinding, rethrow, bad_alloc, nothrow new, dynamic_cast, local
    statics, two threads; 650 ms for 1000 throws; `cxxtest terminate`)
    and stltest.exe (14 checks: containers, algorithms, strings,
    wstring, stringstreams, fstream, cout; 60 ms to sort 20000
    numbers).
  - dcwin32 removes kbswitch.exe from the Run key of the user and of
    .DEFAULT (one keyboard layout on the Dreamcast).
* Stage 8, 7-Zip (console-confirmed, ELF reactos20261230_0214, tag
  console-ok-stage8-7zip): the 7-Zip File Manager 9.20 (7zFM.exe, 2.6 MB),
  one program with the formats built in, as its Bundles/Fm makefile makes
  it: it opens, tests and extracts 7z, zip, rar, tar, gz, bz2, iso, cab
  and the others, and makes 7z, zip, tar, gz and bz2 archives; a broken
  archive gives its message (the C++ exceptions of the foundation).
  - boot/sh4/7zip: prepare.sh fetches the release into ~/reactos-dc-ext
    and applies patches/7z920.patch (7 small fixes for GCC: template
    base names, a token paste, two conversions, an include, the
    _WIN32_WINNT of StdAfx.h, PropSheet_Changed). mk7zsrc.py reads the
    sources from the nmake makefile. Its precompiled StdAfx.h is
    included in each C++ file; include/ has the headers by their Windows
    SDK names and WNetGetResourceParent; HtmlHelp is a stub (no help
    file). -Os for the user interface, -O2 for Compress, Crypto and the
    C code, as the original makefile does.
  - sh4_accessory OLDNAMES (isatty, fileno); the STLport headers and the
    C++ runtime options of sh4_cxx_exceptions apply to the C++ files
    only, so a port's C files keep the C headers.
  - In Programs, its shortcut; .7z opens in it (dcnet.inf), .zip stays
    with the compressed folders of zipfldr.
* Stage 8, Notepad++ (console-confirmed, ELF reactos20261230_1111, tag
  console-ok-stage8-npp): Notepad++ 5.9.8, the last 5.x
  (\SystemRoot\Notepad++\notepad++.exe, 3.3 MB, with its configuration
  files and doLocalConf.xml: its settings and session stay in that
  folder). Tabs, syntax highlighting with all the lexers, find and
  replace, the Preferences and the Style Configurator, the session
  opened again.
  - boot/sh4/notepadpp: prepare.sh fetches the v5.9.8 tag into
    ~/reactos-dc-ext, makes a commit for the GNU tools (its UTF-16
    source as UTF-8, forward slashes in the file names of the resource
    scripts) and applies patches/npp-5.9.8.patch. mknppsrc.py reads the
    sources, the resource scripts and the include directories of the
    Unicode Release configuration of its Visual Studio project.
  - Scintilla 2.27 is linked into the program in place of SciLexer.dll
    (STATIC_BUILD, SCI_LEXER, SCI_NAMESPACE; its classes registered by
    the first view, NPP_STATIC_SCINTILLA), -O2 for the component, -Os
    for the lexers and Notepad++.
  - include/nppsdk.h, before the precompiled header, gives what Visual
    C++ gave it, as Notepad++'s own GCC build: std::runtime_error,
    __try and __except taken out, the STATUS_* codes (STLport defines
    WIN32_NO_STATUS), min and max of two types, DWL_MSGRESULT.
    nppcompat.c: _fseeki64, _ftelli64 and _difftime64 (msvcrt of
    Windows Vista). The patch: std::runtime_error for std::exception
    with a message, const comparators, a ">>" of a template, two names
    MSVC tells apart by their type, the manifest for any processor.
  - sh4_accessory FILE (notepad++.exe). In Programs, its shortcut.
  - The first-chance access violations of a session are in kernel32's
    FindResource (wine/res.c), which catches them as on Windows.
* Stage 8, the ReactOS classics, first batch (console-confirmed, ELF
  reactos20261230_1536, tag console-ok-stage8-classics): the screen
  savers of rosapps (mazescr, starfield, circles, blankscr, matrix) and
  the console utilities: net, sc, shutdown, logoff, runas, whoami,
  systeminfo, findstr, cacls, subst, expand (with lz32.dll), extrac32,
  label, whois, finger, uptime, cat, tee, touch, screenshot (help.exe
  was there). New DLLs: netapi32 (220 KB), samlib (72 KB), lz32, netmsg
  (net.exe's messages, English only: 186 KB in place of 1.4 MB with the
  eight languages of dll/win32/netmsg).
  - The Workstation and Server services (wkssvc.dll, srvsvc.dll) in
    svchost -k netsvcs, started on demand (dcnet.inf): net config and
    net share call them; net user and net start/stop do without them.
  - wkssvc: a system that skipped the second stage of setup has no
    primary domain (syssetup's SetPrimaryDomain), and NetrWkstaGetInfo
    took wcslen of its null name (an access violation in svchost):
    ServiceInit joins WORKGROUP when it is empty, the name is copied by
    its length.
  - net.exe: EnumServicesStatusW reports a small buffer as
    ERROR_MORE_DATA (net start said "Error: 234"); net start and net stop
    take a display name too ("net start workstation"); net user names
    the local computer when the Server service is stopped.
* Stage 8, the Windows Script Host and the controllers as joysticks
  (console-confirmed, ELF reactos20261230_1811, tag
  console-ok-stage8-wsh-joystick).
  - boot/sh4/wsh: cscript and wscript (one source, ihost.tlb per host),
    jscript.dll (488 KB), vbscript.dll (316 KB), scrrun.dll (the
    FileSystemObject and Dictionary) and wshom.ocx (WScript.Shell,
    WScript.Network), with their parsers (bison), type libraries and
    IDL. dcwin32 registers the four (DllRegisterServer, the stamp of
    the shell DLLs). Double-clicking a .vbs or .js runs wscript; its
    menu has Edit, Print and "Open with Command Prompt" (cscript).
  - The file types of .js and .vbs are in the .rgs of jscript and
    vbscript, not in dcnet.inf: their registration runs after the inf
    and its ForceRemove took away the inf's verbs (.js asked for a
    program, the console verb had no name).
  - The controllers as joysticks: dcmaple.sys creates \Device\DcJoystick
    (\\.\DcJoystick, drivers/sh4/dcjoy.h), the last condition of the
    controller of each port; winejoystick.drv (dll/win32/dcjoystick, the
    driver winmm opens by that name) answers joyGetNumDevs,
    joyGetDevCaps and joyGetPos(Ex): joystick 1 is the first port with a
    controller; X and Y the stick (the D-pad at their ends), Z and R the
    triggers, the D-pad as the point of view, buttons A B X Y, the
    triggers, Start, C Z D. While a program reads the positions (in the
    last 300 ms) the controller does not move the pointer nor send keys;
    the capabilities only peek. joy.cpl lists the controllers (every two
    seconds) and Properties opens a test page.
* Stage 8, User Accounts (console-confirmed, ELF reactos20261230_1922,
  tag console-ok-stage8-usrmgr): usrmgr.cpl as upstream, on netapi32,
  samlib and samsrv (users, groups, their properties and passwords).
  joy.cpl's test page draws off the screen and only what changed (its
  controls flickered at 20 redraws a second).
  - msvcrt's _findfirst fills a _finddata_t of 32-bit times (Wine's
    headers), the SDK's io.h declares it with a 64-bit time_t: findstr
    read its file names at the wrong offset (built with
    _USE_32BIT_TIME_T); NetSurf's dirent goes through _findfirst32 and
    _findnext32.
  - The computer's name: ReactOS's placeholder COMPUTERNAME becomes
    DREAMCAST (dcwin32; a name the user gives stays).
  - Win+Print Screen runs screenshot.exe (explorer's hot keys; the held
    key's repeats ignored for a second, one screenshot.exe at a time),
    Print Screen copies the screen to the clipboard (win32k); the
    Screenshot shortcut in Accessories.
  - Upstream limits seen: net config server and net share reach
    NetrServerTransportEnum and NetrShareEnum, unimplemented in srvsvc.
* Stage 8, web server (console-confirmed, ELF reactos20261230_1946, tag
  console-ok-stage8-roshttpd): roshttpd (rosapps) serves
  \SystemRoot\roshttpd (a sample index.html on the card), or the port and
  folder given (roshttpd [port] [folder]), to the network and to NetSurf
  on localhost. Its request parser was rewritten (a request ends at the
  empty line; 4 KB), GET and HEAD with the MIME types of the usual files,
  percent-decoding, .. and drive names refused (403), a folder's
  index.html (301 to the folder with its slash), Connection: close and one
  log line per request in its console; the client threads start after
  accept and are reaped when done, a failed accept no longer ends the
  server, Ctrl+C stops it.
* Stage 8, emulators: Master System and NES (console-confirmed, ELF
  reactos20261231_0050, tag console-ok-stage8-emu-sms-nes): boot/sh4/emu,
  the cores from pinned external snapshots (prepare.sh, with their
  patches) on one Win32 front end of our own (emufront.c).
  - The front end: the frame in RGB565 scaled 1x or 2x by the program
    (movca.l lines, no reads of the DIB section) and copied as it is by
    GDI; waveOut at 22050 Hz, 16-bit stereo, 8 buffers pacing the
    emulation, the frames run without being drawn when fewer than 4 are
    queued; the keyboard and the first joystick (A and B the machine's A
    and B, Start its Start, the left trigger Select); above-normal
    priority; the screen saver's timeout zeroed in memory while a game is
    loaded; the frame rate and the time of a frame (machine, scale, blit)
    in the debug log only (a new title each 3 seconds redrew the caption,
    the menu bar and the taskbar: a visible flicker).
  - smsplus.exe: SMS Plus GX (snapshot ebb3fe1), Master System, Game
    Gear and SG-1000, games in .zip too. No FM unit: its YM2413 took R-Type
    from 11-12 to 15-21 ms a frame. Its sound core left snd.enabled set
    at shutdown, so the next game's init saved and freed the freed FM
    context again (a heap error at the second game): cleared at unload.
  - infones.exe: InfoNES (snapshot 372e343), its sound at 22050 Hz; its
    patch repairs the APU: the envelopes and sweeps never ran (unsigned
    phases tested "< 0"), so the noise of the constant-volume games (Mega
    Man 2, Contra) played at full volume; a silenced pulse or triangle
    left the rest of the frame's buffer, and the DPCM channel when off all
    of it, with older samples. The five channels mixed with the APU's
    linear weights (the DPCM was 16 times low), the DC taken away.
  - mmsystem.h: JOY_BUTTON5 to JOY_BUTTON8 were 257, 513, 1025 and 2049
    (the SDK's are 0x10 to 0x80): joy.cpl lit 1 and 9 for L, 2 and 10 for
    R, and the emulators read A as Select and Start too.
  - Measured (1x): the machine 11-12 ms a frame in both cores, scale 1.1-
    1.5 ms, blit 2.4-3.6 ms; 64 to 702 sound underruns a session (up to
    8535 before the fixes). .sms, .gg, .sg and .nes open with them
    (dcnet.inf); shortcuts in Games\Emulators.

### Open issues (found in the stage 3 tests)

1. Explorer died with an unhandled 0xC06D007E (delay load: mpr.dll not
   found) while browsing; shlwapi, shell32 and browseui delay-load mpr.
   Probably also the explorer restart after WordPad's "Save as". Fixed:
   mpr.dll on the card (console-confirmed).
2. Paint: "Failed to save the bitmap" for BMP and PNG. windowscodecs'
   DllRegisterServer failed with E_NOINTERFACE: its WINE_REGISTRY script
   needs atl100's registrar (AtlCreateRegistrar), so the codec lists never
   reached the registry (shdocvw's Wine classes failed the same way since
   stage 1). Fixed: atl100.dll on the card (console-confirmed). Before that,
   propsys and mlang had no DllMain but were linked with `_DllMain` as
   entry: ld only warned and started them at an import thunk
   (CoTaskMemAlloc(hInstance), a 1.9 GB allocation), so windowscodecs
   failed to load; sh4_pe_module now links with --require-defined.
3. A folder window of explorer froze for 3 minutes on Back (reproduced
   in a folder of the card), then an explorer crash when it was ended
   from Task Manager. Fixed (console-confirmed): Back restores the view
   with CoCreateInstance(CLSID_NULL, CLSCTX_LOCAL_SERVER); combase then
   tries to start RpcSs, and advapi32's OpenSCManagerW waited 3 minutes
   for services.exe, which the port does not run: on SH that wait is
   gone, the call fails at once. The crash: the view received a WM_SIZE
   after DestroyViewWindow released its browser
   (CDefView::_ForceStatusBarResize), now guarded. Found on the way:
   npfs.sys was never built, so \Device\NamedPipe did not exist and
   every COM endpoint and RPC pipe listen failed; it is on the card now.

## Stage 1: Control Panel and System Properties

My Computer > Properties runs `rundll32.exe shell32.dll,Control_RunDLL
sysdm.cpl`; neither exists yet, so nothing happens.

* rundll32.exe, control.exe (Control Panel folder items run through it)
* comdlg32 (common dialogs: open, save, font, color, print setup), with
  winspool (comdlg32 imports it; printing itself fails without a spooler)
* setupapi from upstream, replacing the docking-only one; powrprof,
  getuname; advapi32 grows to what these import
* CPLs: sysdm (System Properties), console, access (accessibility), intl
  (regional settings), input (keyboard layouts)
* sysdm's General page: the SH-4 processor name and the memory size

Acceptance: My Computer > Properties opens System Properties with the
Dreamcast's processor and memory; Control Panel lists the built applets
and each opens; Start > Run takes `control` and `rundll32`.

## Stage 2: Accessories

No large new dependencies beyond stage 1.

* notepad, calc, charmap, winver, regedit, taskmgr, write
* games: solitaire, spider
* magnify, fontview
* clipbrd needs hhctrl (HTML Help) for its help menu: delay-load or stub

Acceptance: each program starts from the Start menu; Notepad opens, edits
and saves a file on the card (open/save dialogs); Calculator computes;
Registry Editor browses and edits the persistent registry; Task Manager
lists processes and ends one; Solitaire plays.

## After stage 2: boot presentation

A short stage between 2 and 3 (decided 2026-12-15), so the console boots
like a released system instead of a bring-up board.

* Stub screen: a clean default screen (ReactOS name and logo, version,
  RAM, SD card state, "Loading..."); the current diagnostic screen
  (SH-4 registers, caches, MMU, SD speed test) only while a controller
  button is held at boot, and always on the serial port.
* Kernel boot logo: the ReactOS logo and progress bar of `ntoskrnl/inbv`
  (bootanim) on the framebuf boot video driver. Needs the inbv bitmaps in
  the SH-4 ntoskrnl (no kernel resources are built yet) and the 4-bit
  palette shown at 32 bits per pixel. The stub passes no `SOS` and no
  `DEBUGPORT=SCREEN` by default (logo mode); the held button keeps
  today's text mode. The serial log is unchanged in both modes.
* Measure what the bitmaps cost in kernel memory (16 MB of RAM); free
  them after boot if they weigh.
* The desktop version text comes from `git describe` (last annotated
  milestone tag, commits since, hash): keep it; milestone tags must be
  annotated.

Acceptance: a default boot shows the clean stub screen, then the logo
with the moving bar, then the desktop; holding the button shows the
diagnostic screen and the kernel text, as today.

Done 2026-12-16 (CDI reactos20261216_2102). Left for later: the bug check
message table (14 KB of kernel resources) for text on a bug check screen.

## Stage 3: Rich text and images

* riched20, riched32, msftedit: WordPad
* gdiplus and windowscodecs (with libpng, libjpeg, libtiff, propsys,
  mlang): Paint's file formats beyond BMP, the image viewer
* mspaint, wordpad, shimgvw (image preview on double click)
* desk.cpl (Display Properties: background, appearance, screen saver)
* shell extensions: fontext (Fonts folder), zipfldr (ZIP folders)

Acceptance: Paint draws and saves BMP and PNG; WordPad edits an RTF file;
double-clicking a picture opens the viewer; Display Properties changes the
desktop background (persists across boots).

## Stage 4: System services and logon

The services and logon processes of a normal boot, replacing dcwin32 at
boot (it stays for tests).

* npfs and msfs (named pipes and mailslots): local RPC, so COM calls
  between apartments and processes work (rpcss); this also removes the
  marshaling fallbacks' limits in the shell
* full advapi32, services.exe, rpcss, eventlog, umpnpmgr (Plug and Play)
* lsass (lsasrv, samsrv, samlib), winlogon, msgina, userinit
* shut down, restart and log off (the console resets through the boot ROM)
* servman (Services), msconfig, devmgr and newdev (Device Manager),
  main.cpl (Mouse, Keyboard), powercfg, hdwwiz
* regsvr32, runonce; the registration of ole32/oleaut32 proxies
* C++ exceptions and the STL in the port's C++ runtime (boot/sh4/cpprt):
  iernonce.dll (RunOnceEx entries) and the other modules upstream builds
  `WITH_EXCEPTIONS`

Acceptance: the boot reaches the logon (or auto logon) and the desktop
through winlogon; Start > Shut Down restarts or stops the console;
Services lists the running services; Device Manager lists the Dreamcast's
devices; Task Manager's Applications tab works.

## Stage 5: Storage

* G1 ATA hard disk driver (DMA only), the paging file on the disk
* GD-ROM drive (GDEMU) as a CD drive: cdfs, read-only files from the disc
* fmifs, vfatlib/ufat: format and chkdsk of FAT volumes (deferred)

Acceptance: ReactOS boots with the system on the hard disk (the SD card
for the boot stub only, or not at all), paging is faster than on the
card; the GD-ROM drive shows in My Computer and its files open.

## Stage 6: Sound and multimedia

* AICA sound driver: dcaica.sys, an NT4 wave driver (\\.\WaveOut0) with
  no ARM firmware (the SH-4 drives the channels over the G2 bus; register
  use after KallistiOS), and dcaica.drv on MME-Buddy for winmm
* winmm with its wave and MIDI paths, msacm32, msvfw32, avifil32
* mmsys.cpl (Sounds and Audio Devices), sndvol32, sndrec32, mplay32
* winmine and osk (they import winmm); system sounds
* stobject (the notification area icons explorer loads at logon): only
  its volume icon (power and hotplug have no use on the Dreamcast), behind
  a registry switch, with the free memory measured with it on and off to
  choose the default (it stays resident in explorer)

Acceptance: system sounds play at logon and on message boxes; Sound
Recorder plays a WAV; the media player plays a low-bitrate AVI; Volume
Control changes the volume; with stobject switched on, the volume icon
shows in the notification area and opens the volume control.

## Stage 6b: Video, 2D speed

The display is a plain framebuffer (dcvideo.sys + framebuf.dll), 640x480
at 32 bits per pixel. The PowerVR2's 3D engine stays unused: Direct3D and
OpenGL are out of scope (no room in 16 MB for the 3D runtimes, and little
software to run). The work is making 2D drawing faster:

* 16 bits per pixel (RGB565): half the VRAM traffic for every blit, and
  half the RAM for the compatible bitmaps programs keep (window buffers,
  icons, the desktop wallpaper); switchable back to 32 bits
* SH-4 store queues for writes to VRAM (32-byte bursts in place of single
  writes: fills, copies to the screen, text)
* framebuf fast paths for the common DrvBitBlt/DrvCopyBits cases
  (solid fills, screen to screen scrolls and window moves, which read
  VRAM, the slow direction; memory to screen copies)
* Experiment: textured quads on the PowerVR2 for large blits and
  stretching, if the 2D paths above are not enough

Acceptance: window moves, scrolling in Notepad and explorer, and menu
drawing are visibly faster than before; 16 bpp and 32 bpp both work.

## Stage 7: Network

* Broadband Adapter (RTL8139C on the G2 bus): dcbba.sys, an NDIS 5
  miniport of its own (the upstream rtl8139 needs PCI resources and DMA
  into main memory; the BBA's chip only reaches the 32 KB of GAPS SRAM),
  after KOS's broadband_adapter.c. ndis.sys loads as its import (a
  DllInitialize sets it up); the registry of the network is
  `boot/sh4/network/dcnet.inf`, which dcwin32 applies once
* tcpip, afd, ws2_32, mswsock, dnsapi, dhcpcsvc, iphlpapi, wshtcpip
  (done: DHCP, DNS and ping work)
* ping, ipconfig, ncpa.cpl/netshell (Network Connections), timedate.cpl
  (with w32time: Date and Time, Internet time) (done)
* wininet and urlmon, with HTTPS: crypt32, rsaenh, bcrypt (SymCrypt),
  secur32's schannel provider on mbedTLS; the root certificates on the
  card (System32\caroots.bin, the main authorities of caroots.inf)
  (downloads; rapps, the application manager, if memory allows)
* Command-line tools: arp, netstat, tracert, nslookup, dwnl (a download
  through urlmon)
* A web browser, a port of its own (external sources): NetSurf (its
  win32 front end: HTML 4 and CSS 2 with its own engine, small enough for
  16 MB), with a Start menu shortcut. Internet Explorer is not one:
  mshtml renders with Gecko, which does not fit. Links in graphics mode
  was dropped: NetSurf is enough, and Links needs Cygwin (a POSIX layer
  of its own) and OpenSSL

Acceptance: DHCP gets an address; ping reaches the LAN and the Internet;
the Date and Time applet syncs the clock; a file downloads over HTTPS;
NetSurf browses a web site.

## Stage 8: Applications
Ports of open source programs (external sources, fetched and patched by a
prepare.sh of their own, as NetSurf's), each a small program on the card
with its Start menu shortcut. The limits: rebuilt for the SH-4 from
source, a plain Win32 user interface (no MFC, DirectX, SDL, GTK or Qt),
16 MB of memory. In this order:
1. Doom (doomgeneric, its GDI back end for Windows): the engine in C; the
   shareware WAD on the card, put there by the user. The zone heap sized
   for 16 MB
2. Programs in C:
   * Simon Tatham's Portable Puzzle Collection (its native Windows front
     end: about 40 puzzles)
   * WinBoard (chess board) with Fairy-Max (a small chess engine, a child
     process talking through pipes)
   * PuTTY (SSH, Telnet, serial), its PSFTP (SFTP) and PSCP, and
     ReactOS's ftp.exe: the FTP and SFTP clients, in the console
   * ReactOS's Remote Desktop Connection (mstsc), RDP without NLA
   * Lua, in the console. Python is dropped (decided 2026-12-29): with
     no pip, no SSL and 16 MB its use is the language alone, which Lua
     already gives; MicroPython would only repeat it, and CPython 3.4
     (the last for XP and 2003) would be a large port at the limit of
     the memory
3. An office set of our own (WordPad is the word processor):
   * a spreadsheet (Win32): sheets of cells, formulas (SUM, AVERAGE, MIN,
     MAX, IF, references between cells), simple formatting, its own file
     format and CSV
   * then a presentation program (Win32): slides with a title, bullet
     points, BMP and PNG pictures, a background color, a full screen show
4. C++ foundation: the STL and C++ exceptions for the user-mode modules
   (boot/sh4/cpprt has the global constructors and RTTI only). If it
   works out, Notepad++ (an old 5.x) and 7-Zip (9.20) are considered again
5. The ReactOS classics left out so far (decided 2026-12-29), from the
   official sources, in this order:
   1. one batch: the GDI screen savers of rosapps (mazescr, starfield,
      matrix, circles, blankscr) and the console utilities (net, sc,
      shutdown, logoff, runas, whoami, systeminfo, findstr, help, cacls,
      subst, expand, extrac32, label, whois, finger, uptime, cat, tee,
      touch, screenshot)
   2. the Windows Script Host: cscript and wscript, with jscript and
      vbscript
   3. the Dreamcast controller as a joystick: a driver for the maple
      controller and joy.cpl (Game Controllers)
   4. user accounts: usrmgr.cpl (Users and Groups), over lsass and samsrv
   5. a web server: roshttpd (rosapps, in C++)
6. Emulators of the 8-bit consoles (decided 2026-12-30), after the
   controller driver of item 5.3, which they use. One Win32 front end
   of our own shared by the four cores: the frame drawn in RGB565, the
   screen's own format, so that it takes the store queue path, scaled
   2x by the program (no GDI stretching); the sound on waveOut at
   22050 Hz, the emulation paced by it; the keyboard and the controller
   (joyGetPosEx); the cores built with -O2. The games are the user's
   own on the card (none is shipped); tested with free homebrew ROMs.
   In this order, each measured (frames per second) before the next:
   1. Master System and Game Gear: SMS Plus (C)
   2. NES: InfoNES or another light core (C), not the accurate ones
      (Nestopia, Mesen)
   3. Game Boy: gnuboy (C)
   4. Atari 2600: an old Stella (1.x or 2.x, C++98, fits STLport); its
      TIA is emulated at every color clock, the heaviest of the four
   Doom's GDI back end draws 32 bpp to the 16 bpp screen (EngBitBlt's
   generic conversion), which may explain much of its 6 fps: to measure
   with the front end's numbers
7. A PDF reader, the most workable one (MuPDF's own Win32 viewer, in C,
   or an old SumatraPDF, in C++)
8. Last (decided 2026-12-30): NTVDM, the DOS programs from cmd
   (subsystems/mvdm). Its CPU is Fast486, an interpreter in portable C,
   so it builds for the SH-4; the 16-bit BIOS and DOS parts need an x86
   assembler and come prebuilt from the host. VGA through the console's
   graphics buffer (to check on our consrv), PC speaker only (no Sound
   Blaster or AdLib upstream); speed of a slow 286-386 expected. For DOS
   utilities and simple text, CGA and EGA games; no Win16
Acceptance: each program starts from its shortcut and does its main job
(a Doom level played; a puzzle, a chess game; an SSH session and an SFTP
transfer; a Lua script; a sheet with formulas saved and
opened again; a slide show; a screen saver, a .vbs script, the controller
in Game Controllers, a new user logged on, a page served to a browser;
a homebrew game played with the controller on each emulator; a PDF page
read; a DOS program run from cmd).

## Stage 9: Leftovers and polish

* shdocvw's Wine classes (atl100)
* explorer: Details view assert (`CDefView.cpp:1043`), shortcut creation
  errors (`CShellLink.cpp:1750`), Start menu edge cases
* winhlp32 (help files); HTML Help needs mshtml (Gecko): out of scope
* the remaining games and command-line utilities (xcopy, find, more,
  sort...), cmd's utilities; the screen savers and the utilities of
  stage 8's item 5 are no longer leftovers
* lpk.dll; `systemcompatible.manifest` (the default activation context:
  comctl32 5.82 and GdiPlus) once gdiplus is built
* Kernel bug check 0xF (SPIN_LOCK_ALREADY_OWNED, KdpDebuggerLock) after
  a user-mode exception report (stage 8: Fairy-Max's misaligned read,
  since fixed): the chain is not known; the next one prints its stack
* Running out of memory: when heavy work comes together (the network
  registry, the shell registration and the logon services in one boot),
  the free pages reach zero and the system stops on a failed pool
  allocation. The system must slow down instead (the trimmer and the page
  writer ahead of the allocations, the waits of allocations that may
  wait, a reserve for those that may not), and dcwin32 must not run its
  heavy children at once
* Long-session stress test of the uncached kernel mappings: a mapping
  whose cache color differs from its page's is made uncached (coherent,
  only slower); a session counts about 18 kernel and 185 user ones
  (MiZeroPfn, pool pages, the session's tag and working set pages,
  faults on fixed frames). Hours of use with many programs, then the
  counts, free memory and speed compared with a fresh boot; the session
  pages can take the color of their address as the session data pages
  do

Out of scope for now: HTML rendering in Internet Explorer (Gecko is too
large for 16 MB), the MSI installer, Direct3D and OpenGL (the PowerVR2 is
driven as a plain framebuffer).

## Experiments and later touches

Optional items, each behind an on/off switch, tried once the stages above
are done.

* Virtual desktop: a desktop larger than the 640x480 the Dreamcast sends
  to the monitor (1024x768 at 32 bits per pixel takes 3 MB of the 8 MB of
  VRAM, no RAM), the screen showing a 640x480 view that follows the mouse
  to the edges (the start address and line size of the PowerVR2
  framebuffer move the view). In the display drivers (dcvideo, framebuf)
  and the cursor; off by default, switched in the registry or the stub.
  A real 1024x768 output is not possible: the VGA output of the Dreamcast
  stays at 31 kHz with a fixed pixel clock.
* Spider's narrower cards look slightly washed out (corner indices and
  pips): sharpen the scaled bitmaps (a sharper filter than the area
  average, or a light unsharp pass), and use the free space on the left
  of the stacks (their placement leaves a wider margin on the left than
  on the right) for one or two more pixels per card.

## Memory

16 MB of RAM is the limit every stage measures against. A program loads
only the DLLs it needs, unused pages go to the paging file (SD card:
about 300 KB/s; the hard disk of stage 5 makes this much faster), and the
idle desktop should keep at least 2 MB free. Where a module does not fit,
the stage notes it and builds a lighter path (delay loads, smaller
features) rather than dropping the program.
