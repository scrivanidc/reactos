# SPDX-License-Identifier: GPL-2.0-or-later
option(SH4_PACKED_DLL_BASES "Pack the user-mode DLLs by how often they are loaded" ON)
if(NOT SH4_PACKED_DLL_BASES)
    return()
endif()

# SH-4 (16 MB): the user-mode DLLs packed by how often they are loaded,
# from 0x7CC00000 down, so that a process maps its DLLs with few page
# tables (one 4 KB page table maps 4 MB; the old scattered bases cost each
# process 7 to 15 page tables for its DLLs alone). Each slot is the image
# size plus about 25% for growth, in 64 KB units. Generated from the image
# sizes of the build of 2026-12-19; when a DLL outgrows its slot the next
# one down overlaps it and the loader relocates it (see checkbases.py).

# every Win32 process
set(SH4_PE_BASE_ntdll            0x7CB60000)  #  512 KB image,  640 KB slot
set(SH4_PE_BASE_kernel32         0x7C890000)  # 2256 KB image, 2880 KB slot
set(SH4_PE_BASE_kernelbase_ros   0x7C870000)  #   96 KB image,  128 KB slot
set(SH4_PE_BASE_kernel32_vista   0x7C860000)  #   36 KB image,   64 KB slot
set(SH4_PE_BASE_ntdll_vista      0x7C840000)  #   64 KB image,  128 KB slot
set(SH4_PE_BASE_msvcrt           0x7C7D0000)  #  352 KB image,  448 KB slot
set(SH4_PE_BASE_advapi32         0x7C770000)  #  300 KB image,  384 KB slot
set(SH4_PE_BASE_advapi32_vista   0x7C760000)  #   44 KB image,   64 KB slot
set(SH4_PE_BASE_rpcrt4           0x7C6E0000)  #  360 KB image,  512 KB slot
set(SH4_PE_BASE_secur32          0x7C6B0000)  #  104 KB image,  192 KB slot
set(SH4_PE_BASE_user32           0x7C5C0000)  #  744 KB image,  960 KB slot
set(SH4_PE_BASE_gdi32            0x7C580000)  #  200 KB image,  256 KB slot
set(SH4_PE_BASE_imm32            0x7C540000)  #  168 KB image,  256 KB slot
set(SH4_PE_BASE_usp10            0x7C500000)  #  188 KB image,  256 KB slot
set(SH4_PE_BASE_userenv          0x7C4D0000)  #  108 KB image,  192 KB slot
set(SH4_PE_BASE_version          0x7C4B0000)  #   52 KB image,  128 KB slot
set(SH4_PE_BASE_uxtheme          0x7C470000)  #  168 KB image,  256 KB slot
set(SH4_PE_BASE_msimg32          0x7C460000)  #   36 KB image,   64 KB slot

# common to GUI and COM programs
set(SH4_PE_BASE_shlwapi          0x7C400000)  #  276 KB image,  384 KB slot
set(SH4_PE_BASE_comctl32         0x7C310000)  #  760 KB image,  960 KB slot
set(SH4_PE_BASE_ole32            0x7C290000)  #  396 KB image,  512 KB slot
set(SH4_PE_BASE_combase          0x7C250000)  #  188 KB image,  256 KB slot
set(SH4_PE_BASE_coml2            0x7C240000)  #   48 KB image,   64 KB slot
set(SH4_PE_BASE_oleaut32         0x7C1A0000)  #  512 KB image,  640 KB slot
set(SH4_PE_BASE_shcore           0x7C180000)  #   88 KB image,  128 KB slot
set(SH4_PE_BASE_psapi            0x7C170000)  #   36 KB image,   64 KB slot
set(SH4_PE_BASE_mpr              0x7C150000)  #   72 KB image,  128 KB slot
set(SH4_PE_BASE_setupapi         0x7C020000)  #  948 KB image, 1216 KB slot
set(SH4_PE_BASE_powrprof         0x7C000000)  #   52 KB image,  128 KB slot
set(SH4_PE_BASE_winspool         0x7BFD0000)  #  152 KB image,  192 KB slot

# servers (csrss, lsass, services, svchost, winlogon)
set(SH4_PE_BASE_csrsrv           0x7BFB0000)  #   56 KB image,  128 KB slot
set(SH4_PE_BASE_basesrv          0x7BF90000)  #   52 KB image,  128 KB slot
set(SH4_PE_BASE_winsrv           0x7BF50000)  #  188 KB image,  256 KB slot
set(SH4_PE_BASE_console          0x7BF30000)  #   84 KB image,  128 KB slot
set(SH4_PE_BASE_lsasrv           0x7BEF0000)  #  156 KB image,  256 KB slot
set(SH4_PE_BASE_samsrv           0x7BEC0000)  #  152 KB image,  192 KB slot
set(SH4_PE_BASE_msv1_0           0x7BEA0000)  #   68 KB image,  128 KB slot
set(SH4_PE_BASE_ntmarta          0x7BE90000)  #   36 KB image,   64 KB slot
set(SH4_PE_BASE_msgina           0x7BE10000)  #  392 KB image,  512 KB slot
set(SH4_PE_BASE_dcomlaunch       0x7BE00000)  #   36 KB image,   64 KB slot
set(SH4_PE_BASE_umpnpmgr         0x7BDE0000)  #   68 KB image,  128 KB slot
set(SH4_PE_BASE_newdev           0x7BDB0000)  #  128 KB image,  192 KB slot
set(SH4_PE_BASE_iernonce         0x7BD90000)  #   68 KB image,  128 KB slot

# shell
set(SH4_PE_BASE_shell32          0x7B540000)  # 6792 KB image, 8512 KB slot
set(SH4_PE_BASE_browseui         0x7B450000)  #  724 KB image,  960 KB slot
set(SH4_PE_BASE_shdocvw          0x7B410000)  #  192 KB image,  256 KB slot
set(SH4_PE_BASE_comdlg32         0x7B3B0000)  #  268 KB image,  384 KB slot
set(SH4_PE_BASE_propsys          0x7B390000)  #   92 KB image,  128 KB slot
set(SH4_PE_BASE_atl100           0x7B370000)  #   68 KB image,  128 KB slot
set(SH4_PE_BASE_zipfldr          0x7B2B0000)  #  592 KB image,  768 KB slot
set(SH4_PE_BASE_fontext          0x7B290000)  #   96 KB image,  128 KB slot

# other programs
set(SH4_PE_BASE_riched20         0x7B230000)  #  284 KB image,  384 KB slot
set(SH4_PE_BASE_riched32         0x7B220000)  #   44 KB image,   64 KB slot
set(SH4_PE_BASE_msftedit         0x7B210000)  #   44 KB image,   64 KB slot
set(SH4_PE_BASE_gdiplus          0x7B1A0000)  #  344 KB image,  448 KB slot
set(SH4_PE_BASE_windowscodecs    0x7B130000)  #  340 KB image,  448 KB slot
set(SH4_PE_BASE_libpng           0x7B0F0000)  #  164 KB image,  256 KB slot
set(SH4_PE_BASE_libjpeg          0x7B0C0000)  #  148 KB image,  192 KB slot
set(SH4_PE_BASE_libtiff          0x7B040000)  #  400 KB image,  512 KB slot
set(SH4_PE_BASE_mlang            0x7B010000)  #  104 KB image,  192 KB slot
set(SH4_PE_BASE_shimgvw          0x7AFD0000)  #  192 KB image,  256 KB slot
set(SH4_PE_BASE_cards            0x7AF00000)  #  640 KB image,  832 KB slot
set(SH4_PE_BASE_devmgr           0x7AEC0000)  #  160 KB image,  256 KB slot
set(SH4_PE_BASE_getuname         0x7ACE0000)  # 1500 KB image, 1920 KB slot
set(SH4_PE_BASE_input            0x7ACB0000)  #  108 KB image,  192 KB slot
set(SH4_PE_BASE_intl             0x7AC90000)  #   88 KB image,  128 KB slot
set(SH4_PE_BASE_access           0x7AC70000)  #   80 KB image,  128 KB slot
set(SH4_PE_BASE_sysdm            0x7ABF0000)  #  400 KB image,  512 KB slot
set(SH4_PE_BASE_main             0x7AB20000)  #  640 KB image,  832 KB slot
set(SH4_PE_BASE_desk             0x7AAE0000)  #  184 KB image,  256 KB slot
set(SH4_PE_BASE_powercfg         0x7AA90000)  #  244 KB image,  320 KB slot
set(SH4_PE_BASE_hdwwiz           0x7AA60000)  #  152 KB image,  192 KB slot


# sound (stage 6)
set(SH4_PE_BASE_winmm            0x7AA20000)  #  168 KB image,  256 KB slot
set(SH4_PE_BASE_msacm32          0x7AA00000)  #   84 KB image,  128 KB slot
set(SH4_PE_BASE_wavemap          0x7A9E0000)  #   56 KB image,  128 KB slot
set(SH4_PE_BASE_dcaica_drv       0x7A9D0000)  #   44 KB image,   64 KB slot
set(SH4_PE_BASE_mciwave          0x7A9B0000)  #   52 KB image,  128 KB slot
set(SH4_PE_BASE_msvfw32          0x7A990000)  #   72 KB image,  128 KB slot
set(SH4_PE_BASE_mciavi32         0x7A970000)  #   80 KB image,  128 KB slot
set(SH4_PE_BASE_iccvid           0x7A960000)  #   48 KB image,   64 KB slot
set(SH4_PE_BASE_msrle32          0x7A940000)  #   56 KB image,  128 KB slot
set(SH4_PE_BASE_msvidc32         0x7A930000)  #   44 KB image,   64 KB slot
set(SH4_PE_BASE_stobject         0x7A810000)  #  new in stage 6,     512 KB slot

# network (stage 7): svchost of netsvcs (DHCP, DnsCache) and the programs
# that use sockets; sizes estimated, checkbases.py tells
set(SH4_PE_BASE_ws2_32           0x7A7C0000)  #  new in stage 7,     320 KB slot
set(SH4_PE_BASE_ws2help          0x7A7B0000)  #  new in stage 7,      64 KB slot
set(SH4_PE_BASE_msafd            0x7A780000)  #  new in stage 7,     192 KB slot
set(SH4_PE_BASE_wshtcpip         0x7A770000)  #  new in stage 7,      64 KB slot
set(SH4_PE_BASE_mswsock          0x7A750000)  #  new in stage 7,     128 KB slot
set(SH4_PE_BASE_iphlpapi         0x7A710000)  #  new in stage 7,     256 KB slot
set(SH4_PE_BASE_dhcpcsvc         0x7A6D0000)  #  new in stage 7,     256 KB slot
set(SH4_PE_BASE_dnsapi           0x7A690000)  #  new in stage 7,     256 KB slot
set(SH4_PE_BASE_dnsrslvr         0x7A670000)  #  new in stage 7,     128 KB slot
set(SH4_PE_BASE_wsock32          0x7A660000)  #  new in stage 7,      64 KB slot
set(SH4_PE_BASE_w32time          0x7A640000)  #   36 KB image,  128 KB slot
set(SH4_PE_BASE_timedate         0x7A5B0000)  #  272 KB image,  448 KB slot
set(SH4_PE_BASE_ncpa             0x7A620000)  #   24 KB image,   64 KB slot
set(SH4_PE_BASE_netcfgx          0x7A560000)  #  188 KB image,  320 KB slot
set(SH4_PE_BASE_netshell         0x7A500000)  #  240 KB image,  384 KB slot

# Internet (stage 7): TLS, wininet and urlmon, in the programs that go on
# the Internet
set(SH4_PE_BASE_wininet          0x7A4B0000)  #  252 KB image,  320 KB slot
set(SH4_PE_BASE_crypt32          0x7A430000)  #  384 KB image,  512 KB slot
set(SH4_PE_BASE_bcrypt           0x7A3D0000)  #  260 KB image,  384 KB slot
set(SH4_PE_BASE_mbedtls          0x7A380000)  #  224 KB image,  320 KB slot
set(SH4_PE_BASE_rsaenh           0x7A330000)  #  212 KB image,  320 KB slot
set(SH4_PE_BASE_schannel         0x7A310000)  #   68 KB image,  128 KB slot
set(SH4_PE_BASE_normaliz         0x7A300000)  #   48 KB image,   64 KB slot
set(SH4_PE_BASE_urlmon           0x7A290000)  #  332 KB image,  448 KB slot
set(SH4_PE_BASE_cryptnet         0x7A270000)  #   68 KB image,  128 KB slot
set(SH4_PE_BASE_snmpapi          0x7A260000)  #   48 KB image,   64 KB slot

# The ReactOS classics (stage 8): net.exe and systeminfo.exe, expand.exe
set(SH4_PE_BASE_netapi32         0x7A210000)  #  220 KB image,  320 KB slot
set(SH4_PE_BASE_samlib           0x7A1F0000)  #   72 KB image,  128 KB slot
set(SH4_PE_BASE_lz32             0x7A1E0000)  #   16 KB image,   64 KB slot
set(SH4_PE_BASE_netmsg           0x7A1A0000)  #  ~190 KB image, 256 KB slot
# The Workstation and Server services (svchost -k netsvcs)
set(SH4_PE_BASE_wkssvc           0x7A180000)  #  new,           128 KB slot
set(SH4_PE_BASE_srvsvc           0x7A160000)  #  new,           128 KB slot
# The Windows Script Host (stage 8): the engines and the script objects
set(SH4_PE_BASE_wshom            0x7A130000)  #  124 KB image,  192 KB slot
set(SH4_PE_BASE_scrrun           0x7A100000)  #  144 KB image,  192 KB slot
set(SH4_PE_BASE_vbscript         0x7A090000)  #  316 KB image,  448 KB slot
set(SH4_PE_BASE_jscript          0x79FF0000)  #  488 KB image,  640 KB slot
# The controllers as joysticks (stage 8): winmm's driver, Game Controllers
set(SH4_PE_BASE_winejoystick_drv 0x79FE0000)  #  new,            64 KB slot
set(SH4_PE_BASE_joy              0x79FC0000)  #  new,           128 KB slot
# User Accounts (stage 8)
set(SH4_PE_BASE_usrmgr           0x79F90000)  #  new,           192 KB slot
set(SH4_PE_BASE_mmsys            0x7A890000)  #  460 KB image,  640 KB slot
