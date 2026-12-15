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
* Next: the rest of stage 2. Task Manager stops on a misaligned read: the
  TEB exception list is 1 when user32 leaves the SEH frame around the tab
  control's window procedure (comctl32 `TAB_WindowProc`, while the main
  dialog creates it); not a frame left by a callback (KeUserModeCallback
  restores the list now, and saw no change). Start menu shortcuts.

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
* fmifs, vfatlib/ufat: format and chkdsk of FAT volumes

Acceptance: ReactOS boots with the system on the hard disk (the SD card
for the boot stub only, or not at all), paging is faster than on the
card; the GD-ROM drive shows in My Computer and its files open.

## Stage 6: Sound and multimedia

* AICA sound driver (kernel; the ARM7 runs a small firmware)
* winmm with its wave and MIDI paths, msacm32, msvfw32, avifil32
* mmsys.cpl (Sounds and Audio Devices), sndvol32, sndrec32, mplay32
* winmine and osk (they import winmm); system sounds

Acceptance: system sounds play at logon and on message boxes; Sound
Recorder plays a WAV; the media player plays a low-bitrate AVI; Volume
Control changes the volume.

## Stage 7: Network

* Broadband Adapter (RTL8139C on the G2 bus): the upstream rtl8139 NDIS
  driver with a G2 bus front end
* tcpip, afd, ws2_32, mswsock, dnsapi, dhcpcsvc, iphlpapi, wshtcpip
* ping, ipconfig, ncpa.cpl/netshell (Network Connections), timedate.cpl
  (with w32time: Date and Time, Internet time)
* wininet and urlmon (downloads; rapps, the application manager, if
  memory allows)

Acceptance: DHCP gets an address; ping reaches the LAN and the Internet;
the Date and Time applet syncs the clock.

## Stage 8: Leftovers and polish

* shdocvw's Wine classes (atl100)
* explorer: Details view assert (`CDefView.cpp:1043`), shortcut creation
  errors (`CShellLink.cpp:1750`), Start menu edge cases
* winhlp32 (help files); HTML Help needs mshtml (Gecko): out of scope
* screen savers, the remaining games and command-line utilities (xcopy,
  find, more, sort...), cmd's utilities
* lpk.dll; `systemcompatible.manifest` (the default activation context:
  comctl32 5.82 and GdiPlus) once gdiplus is built

Out of scope for now: Internet Explorer and HTML rendering (Gecko is too
large for 16 MB), the MSI installer, Direct3D and OpenGL (the PowerVR2 is
driven as a plain framebuffer).

## Memory

16 MB of RAM is the limit every stage measures against. A program loads
only the DLLs it needs, unused pages go to the paging file (SD card:
about 300 KB/s; the hard disk of stage 5 makes this much faster), and the
idle desktop should keep at least 2 MB free. Where a module does not fit,
the stage notes it and builds a lighter path (delay loads, smaller
features) rather than dropping the program.
