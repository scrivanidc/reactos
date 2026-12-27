#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build COM: rpcrt4, combase, coml2, ole32 and oleaut32
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# The unchanged sources, definitions and imports of the upstream
# CMakeLists.txt files. The IDL files are compiled here, each DLL in its own
# directory (they would all write proxy.dlldata.c, and combase and ole32
# have a dcom.idl each). widl builds for i386 (sdk/cmake/widl-support.cmake):
# the stack layouts of the format strings are those of i386, and
# rpcrt4/thunks.c converts them from and to the SH-4 calling convention.
# The image bases are those of sdk/cmake/baseaddress.cmake.
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

set(WIN32_DIR ${REACTOS_SOURCE_DIR}/dll/win32)
set(WINE_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/wine)
set(WINE_BINARY_INCLUDE ${REACTOS_BINARY_DIR}/sdk/include/wine)
set(PSEH_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/lib/pseh/include)
set(RPCRT4_DIR ${WIN32_DIR}/rpcrt4)
set(COMBASE_DIR ${WIN32_DIR}/combase)
set(COML2_DIR ${WIN32_DIR}/coml2)
set(OLE32_DIR ${WIN32_DIR}/ole32)
set(OLEAUT32_DIR ${WIN32_DIR}/oleaut32)

#
# sh4_widl(<output> <idl file> <widl options...>)
# One widl output, with the include directories of this directory and the
# directory of the IDL file.
#
function(sh4_widl OUTPUT IDL)
    get_includes(_includes)
    get_filename_component(_idl_dir ${IDL} DIRECTORY)
    get_filename_component(_out_dir ${OUTPUT} DIRECTORY)
    add_custom_command(
        OUTPUT ${OUTPUT}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${_out_dir}
        COMMAND native-widl ${_includes} -I${_idl_dir} ${IDL_FLAGS} ${ARGN} -o ${OUTPUT} ${IDL}
        DEPENDS ${IDL} native-widl
        WORKING_DIRECTORY ${_idl_dir})
endfunction()

#
# sh4_widl_proxies(<output directory> <idl files...>)
# The proxies and stubs of the IDL files (<name>_p.c, <name>_p.h) and
# their proxy.dlldata.c, as add_rpcproxy_files() makes them.
#
function(sh4_widl_proxies OUT_DIR)
    get_includes(_includes)
    set(_names)
    foreach(_idl ${ARGN})
        get_filename_component(_name ${_idl} NAME_WLE)
        get_filename_component(_idl_dir ${_idl} DIRECTORY)
        sh4_widl(${OUT_DIR}/${_name}_p.c ${_idl} -Oicf -p -H ${_name}_p.h)
        sh4_widl(${OUT_DIR}/${_name}_p.h ${_idl} -Oicf -h)
        list(APPEND _names ${_name}.idl)
    endforeach()
    add_custom_command(
        OUTPUT ${OUT_DIR}/proxy.dlldata.c
        COMMAND ${CMAKE_COMMAND} -E make_directory ${OUT_DIR}
        COMMAND native-widl ${_includes} ${IDL_FLAGS} -Oicf --dlldata-only
                -o ${OUT_DIR}/proxy.dlldata.c ${_names}
        DEPENDS ${ARGN} native-widl
        WORKING_DIRECTORY ${_idl_dir})
endfunction()

# Delay-loaded by the COM DLLs, built later (boot/sh4/network,
# boot/sh4/inet; windowscodecs: boot/sh4/imaging). rpcrt4 needs Winsock
# only for the TCP and HTTP transports, so it delay-loads ws2_32 too.
sh4_pe_declare_import(ws2_32 ws2_32.dll ${WIN32_DIR}/ws2_32/ws2_32.spec)
sh4_pe_declare_import(iphlpapi iphlpapi.dll ${WIN32_DIR}/iphlpapi/iphlpapi.spec)
sh4_pe_declare_import(wininet wininet.dll ${WIN32_DIR}/wininet/wininet.spec)
# secur32: declared with advapi32 (boot/sh4/gui), which delay-loads it too
sh4_pe_declare_import(urlmon urlmon.dll ${WIN32_DIR}/urlmon/urlmon.spec)
sh4_pe_declare_import(windowscodecs windowscodecs.dll ${WIN32_DIR}/windowscodecs/windowscodecs.spec)

# The DLLs that import from each other
sh4_pe_declare_import(ole32 ole32.dll ${OLE32_DIR}/ole32.spec)
sh4_pe_declare_import(oleaut32 oleaut32.dll ${OLEAUT32_DIR}/oleaut32.spec)
sh4_pe_declare_import(combase combase.dll ${COMBASE_DIR}/combase.spec)
sh4_pe_declare_import(coml2 coml2.dll ${COML2_DIR}/coml2.spec)

# libwine's registration and DllCanUnloadNow helpers
set(LIBWINE_DIR ${REACTOS_SOURCE_DIR}/sdk/lib/3rdparty/libwine)
add_library(sh4_um_wine_dll_register OBJECT ${LIBWINE_DIR}/dll_register.c)
add_library(sh4_um_wine_dll_canunload OBJECT ${LIBWINE_DIR}/dll_canunload.c)
foreach(_target sh4_um_wine_dll_register sh4_um_wine_dll_canunload)
    target_compile_definitions(${_target} PRIVATE __WINESRC__ _WINE)
    target_include_directories(${_target} BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
    set_target_properties(${_target} PROPERTIES SH4_USER_MODE TRUE)
    add_dependencies(${_target} psdk xdk)
endforeach()

# pathcch_static (ole32)
add_library(sh4_um_pathcch OBJECT
    ${WIN32_DIR}/kernelbase/wine/path.c
    ${REACTOS_SOURCE_DIR}/sdk/lib/pathcch/StrRChrW.c)
target_compile_definitions(sh4_um_pathcch PRIVATE
    wcsnicmp=_wcsnicmp PATHCCH_NO_DEPRECATE WINSHLWAPI= STATIC_PATHCCH)
target_include_directories(sh4_um_pathcch BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
set_target_properties(sh4_um_pathcch PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_um_pathcch psdk xdk)

#
# rpcrt4.dll
#
set(RPCRT4_GEN ${CMAKE_CURRENT_BINARY_DIR}/rpcrt4_idl)
sh4_widl(${RPCRT4_GEN}/epm_c.c ${RPCRT4_DIR}/epm.idl -Oicf -Oif -c -H epm_c.h)
sh4_widl(${RPCRT4_GEN}/epm_c.h ${RPCRT4_DIR}/epm.idl -Oicf -Oif -h)
sh4_widl(${RPCRT4_GEN}/ndr_types.h ${RPCRT4_DIR}/ndr_types.idl -Oicf -h)
sh4_widl_proxies(${RPCRT4_GEN} ${RPCRT4_DIR}/ndr_types.idl)
add_custom_target(sh4_rpcrt4_idl DEPENDS
    ${RPCRT4_GEN}/epm_c.h ${RPCRT4_GEN}/ndr_types.h ${RPCRT4_GEN}/ndr_types_p.h)

sh4_sources_from(RPCRT4_SOURCE ${RPCRT4_DIR}/CMakeLists.txt)
sh4_sources_from(RPCRT4_SKIP_SOURCE ${RPCRT4_DIR}/CMakeLists.txt LIST PCH_SKIP_SOURCE)
list(APPEND RPCRT4_SOURCE ${RPCRT4_SKIP_SOURCE}
    ${RPCRT4_GEN}/epm_c.c ${RPCRT4_GEN}/ndr_types_p.c ${RPCRT4_GEN}/proxy.dlldata.c)
list(REMOVE_DUPLICATES RPCRT4_SOURCE)
add_library(sh4_rpcrt4_objs OBJECT ${RPCRT4_SOURCE})
# WIN32: MinGW GCC predefines it, sh-elf GCC does not; without it
# winsock2.h packs all of windows.h to 4 bytes
target_compile_definitions(sh4_rpcrt4_objs PRIVATE
    _RPCRT4_ COM_NO_WINDOWS_H _CRT_NON_CONFORMING_SWPRINTFS MSWMSG __WINESRC__ WIN32)
target_compile_options(sh4_rpcrt4_objs PRIVATE -U_WIN32_WINNT -D_WIN32_WINNT=0x600)
target_include_directories(sh4_rpcrt4_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
target_include_directories(sh4_rpcrt4_objs PRIVATE ${RPCRT4_DIR} ${RPCRT4_GEN} ${PSEH_INCLUDE})
set_target_properties(sh4_rpcrt4_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_rpcrt4_objs psdk xdk wineheaders sh4_rpcrt4_idl)

sh4_pe_module(rpcrt4
    DLL
    FILE rpcrt4.dll
    BASE 0x7bbf0000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${RPCRT4_DIR}/rpcrt4.spec
    OBJECTS sh4_rpcrt4_objs
    LIBRARIES sh4_um_wine sh4_um_wine_dll_register sh4_um_uuid sh4_um_pseh
    IMPORTS advapi32 advapi32_vista kernel32_vista msvcrt kernel32 ntdll
    OLDNAMES
    DELAY_IMPORTS ws2_32 iphlpapi wininet secur32 user32 ole32 oleaut32
    RESOURCES ${RPCRT4_DIR}/rpcrt4.rc)

#
# combase.dll
#
set(COMBASE_GEN ${CMAKE_CURRENT_BINARY_DIR}/combase_idl)
sh4_widl(${COMBASE_GEN}/dcom.h ${COMBASE_DIR}/dcom.idl -Oicf -h)
sh4_widl(${COMBASE_GEN}/irpcss_c.c ${COMBASE_DIR}/irpcss.idl -Oicf -Oif -c -H irpcss_c.h)
sh4_widl(${COMBASE_GEN}/irpcss_c.h ${COMBASE_DIR}/irpcss.idl -Oicf -Oif -h)
add_custom_target(sh4_combase_idl DEPENDS ${COMBASE_GEN}/dcom.h ${COMBASE_GEN}/irpcss_c.h)

sh4_sources_from(COMBASE_SOURCE ${COMBASE_DIR}/CMakeLists.txt)
add_library(sh4_combase_objs OBJECT ${COMBASE_SOURCE} ${COMBASE_GEN}/irpcss_c.c)
target_compile_definitions(sh4_combase_objs PRIVATE
    wcsdup=_wcsdup wcsicmp=_wcsicmp _ROAPI_ __WINESRC__)
target_compile_options(sh4_combase_objs PRIVATE -U_WIN32_WINNT -D_WIN32_WINNT=0x600)
target_include_directories(sh4_combase_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
target_include_directories(sh4_combase_objs PRIVATE ${COMBASE_DIR} ${COMBASE_GEN} ${PSEH_INCLUDE})
set_target_properties(sh4_combase_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_combase_objs psdk xdk wineheaders sh4_combase_idl)

sh4_pe_module(combase
    DLL
    FILE combase.dll
    BASE 0x78a00000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${COMBASE_DIR}/combase.spec
    OBJECTS sh4_combase_objs
    LIBRARIES sh4_um_wine sh4_um_uuid sh4_um_pseh
    IMPORTS advapi32 ole32 oleaut32 user32 gdi32 rpcrt4 msvcrt kernel32_vista kernel32 ntdll)

#
# coml2.dll (structured storage)
#
sh4_sources_from(COML2_SOURCE ${COML2_DIR}/CMakeLists.txt)
add_library(sh4_coml2_objs OBJECT ${COML2_SOURCE})
target_compile_options(sh4_coml2_objs PRIVATE -Wno-discarded-qualifiers)
target_include_directories(sh4_coml2_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
target_include_directories(sh4_coml2_objs PRIVATE ${COML2_DIR} ${PSEH_INCLUDE})
set_target_properties(sh4_coml2_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_coml2_objs psdk xdk wineheaders)

sh4_pe_module(coml2
    DLL
    FILE coml2.dll
    BASE 0x789a0000
    ENTRY 0
    SUBSYSTEM console
    SPEC ${COML2_DIR}/coml2.spec
    OBJECTS sh4_coml2_objs
    LIBRARIES sh4_um_wine sh4_um_uuid sh4_um_pseh
    IMPORTS advapi32 ole32 oleaut32 user32 gdi32 rpcrt4 msvcrt kernel32 ntdll)

#
# ole32.dll
#
set(OLE32_GEN ${CMAKE_CURRENT_BINARY_DIR}/ole32_idl)
sh4_widl(${OLE32_GEN}/dcom_i.c ${OLE32_DIR}/dcom.idl -Os -u)
sh4_widl(${OLE32_GEN}/dcom.h ${OLE32_DIR}/dcom.idl -Oicf -h)
sh4_widl(${OLE32_GEN}/irot.h ${OLE32_DIR}/irot.idl -Oicf -h)
sh4_widl(${OLE32_GEN}/irot_c.c ${OLE32_DIR}/irot.idl -Oicf -Oif -c -H irot_c.h)
sh4_widl(${OLE32_GEN}/irot_c.h ${OLE32_DIR}/irot.idl -Oicf -Oif -h)
set(OLE32_PROXY_IDLS ${OLE32_DIR}/dcom.idl ${OLE32_DIR}/ole32_unknwn.idl
    ${OLE32_DIR}/ole32_objidl.idl ${OLE32_DIR}/ole32_oleidl.idl)
sh4_widl_proxies(${OLE32_GEN} ${OLE32_PROXY_IDLS})
# The registry scripts of DllRegisterServer (upstream add_idl_reg_scripts):
# the classes (standard marshaler, monikers, component categories)
set(OLE32_REG_RES)
foreach(_idl dcom ole32_objidl ole32_oleidl ole32_unknwn)
    sh4_widl(${OLE32_GEN}/${_idl}_r.res ${OLE32_DIR}/${_idl}.idl -Oicf -r)
    list(APPEND OLE32_REG_RES ${OLE32_GEN}/${_idl}_r.res)
endforeach()
add_custom_target(sh4_ole32_idl DEPENDS
    ${OLE32_GEN}/dcom.h ${OLE32_GEN}/irot.h ${OLE32_GEN}/irot_c.h
    ${OLE32_GEN}/dcom_p.h ${OLE32_GEN}/ole32_unknwn_p.h
    ${OLE32_GEN}/ole32_objidl_p.h ${OLE32_GEN}/ole32_oleidl_p.h)

sh4_sources_from(OLE32_SOURCE ${OLE32_DIR}/CMakeLists.txt EXCLUDE msvc-thiscall.c)
sh4_sources_from(OLE32_SKIP_SOURCE ${OLE32_DIR}/CMakeLists.txt LIST PCH_SKIP_SOURCE)
list(APPEND OLE32_SOURCE ${OLE32_SKIP_SOURCE}
    ${OLE32_GEN}/dcom_i.c ${OLE32_GEN}/irot_c.c ${OLE32_GEN}/dcom_p.c
    ${OLE32_GEN}/ole32_unknwn_p.c ${OLE32_GEN}/ole32_objidl_p.c
    ${OLE32_GEN}/ole32_oleidl_p.c ${OLE32_GEN}/proxy.dlldata.c)
list(REMOVE_DUPLICATES OLE32_SOURCE)
add_library(sh4_ole32_objs OBJECT ${OLE32_SOURCE})
target_compile_definitions(sh4_ole32_objs PRIVATE
    _OLE32_ __ROS_LONG64__ COM_NO_WINDOWS_H ENTRY_PREFIX=OLE32_
    PROXY_CLSID=CLSID_PSFactoryBuffer WINE_REGISTER_DLL _ROAPI_ STATIC_PATHCCH __WINESRC__)
target_compile_options(sh4_ole32_objs PRIVATE -U_WIN32_WINNT -D_WIN32_WINNT=0x600)
target_include_directories(sh4_ole32_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
target_include_directories(sh4_ole32_objs PRIVATE ${OLE32_DIR} ${OLE32_GEN} ${PSEH_INCLUDE})
set_target_properties(sh4_ole32_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_ole32_objs psdk xdk wineheaders sh4_ole32_idl)

sh4_pe_module(ole32
    DLL
    FILE ole32.dll
    BASE 0x7b8d0000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${OLE32_DIR}/ole32.spec
    OBJECTS sh4_ole32_objs
    LIBRARIES sh4_um_wine sh4_um_wine_dll_register sh4_um_uuid sh4_um_pathcch sh4_um_pseh
    IMPORTS combase coml2 kernel32_vista advapi32 user32 gdi32 rpcrt4 msvcrt kernel32 ntdll
    OLDNAMES
    DELAY_IMPORTS oleaut32
    RESOURCES ${OLE32_DIR}/ole32res.rc ${OLE32_REG_RES}
    RC_DEPENDS ${OLE32_REG_RES})

#
# oleaut32.dll
#
set(OLEAUT32_GEN ${CMAKE_CURRENT_BINARY_DIR}/oleaut32_idl)
sh4_widl(${OLEAUT32_GEN}/oleaut32_oaidl.h ${OLEAUT32_DIR}/oleaut32_oaidl.idl -Oicf -h)
sh4_widl_proxies(${OLEAUT32_GEN}
    ${OLEAUT32_DIR}/oleaut32_oaidl.idl ${OLEAUT32_DIR}/oleaut32_ocidl.idl)
set(OLEAUT32_REG_RES)
foreach(_idl oleaut32_oaidl oleaut32_ocidl)
    sh4_widl(${OLEAUT32_GEN}/${_idl}_r.res ${OLEAUT32_DIR}/${_idl}.idl -Oicf -r)
    list(APPEND OLEAUT32_REG_RES ${OLEAUT32_GEN}/${_idl}_r.res)
endforeach()
add_custom_target(sh4_oleaut32_idl DEPENDS
    ${OLEAUT32_GEN}/oleaut32_oaidl.h ${OLEAUT32_GEN}/oleaut32_oaidl_p.h
    ${OLEAUT32_GEN}/oleaut32_ocidl_p.h)

sh4_sources_from(OLEAUT32_SOURCE ${OLEAUT32_DIR}/CMakeLists.txt)
list(APPEND OLEAUT32_SOURCE
    ${OLEAUT32_GEN}/oleaut32_oaidl_p.c ${OLEAUT32_GEN}/oleaut32_ocidl_p.c
    ${OLEAUT32_GEN}/proxy.dlldata.c)
add_library(sh4_oleaut32_objs OBJECT ${OLEAUT32_SOURCE})
target_compile_definitions(sh4_oleaut32_objs PRIVATE
    _OLEAUT32_ PROXY_DELEGATION WINE_REGISTER_DLL ENTRY_PREFIX=OLEAUTPS_
    PROXY_CLSID=CLSID_PSFactoryBuffer __WINESRC__)
target_compile_options(sh4_oleaut32_objs PRIVATE
    -U_WIN32_WINNT -D_WIN32_WINNT=0x600 -Wno-misleading-indentation)
target_include_directories(sh4_oleaut32_objs BEFORE PRIVATE ${WINE_INCLUDE} ${WINE_BINARY_INCLUDE})
target_include_directories(sh4_oleaut32_objs PRIVATE ${OLEAUT32_DIR} ${OLEAUT32_GEN} ${PSEH_INCLUDE})
set_target_properties(sh4_oleaut32_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_oleaut32_objs psdk xdk wineheaders sh4_oleaut32_idl)

sh4_pe_module(oleaut32
    DLL
    FILE oleaut32.dll
    BASE 0x7aa40000
    ENTRY _DllMain
    SUBSYSTEM console
    SPEC ${OLEAUT32_DIR}/oleaut32.spec
    OBJECTS sh4_oleaut32_objs
    LIBRARIES sh4_um_wine sh4_um_wine_dll_register sh4_um_wine_dll_canunload
              sh4_um_uuid sh4_um_pseh
    IMPORTS ole32 rpcrt4 user32 gdi32 advapi32 kernel32_vista msvcrt kernel32 ntdll
    OLDNAMES
    DELAY_IMPORTS comctl32 urlmon windowscodecs
    RESOURCES ${OLEAUT32_DIR}/oleaut32.rc ${OLEAUT32_REG_RES}
    RC_DEPENDS ${OLEAUT32_REG_RES})

# dccom.dll: the COM test DLL of dcwin32 (boot/sh4/dcwin32)
set(DCWIN32_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../dcwin32)
add_library(sh4_dccom_objs OBJECT ${DCWIN32_DIR}/dccom.c)
target_compile_definitions(sh4_dccom_objs PRIVATE UNICODE _UNICODE)
set_target_properties(sh4_dccom_objs PROPERTIES SH4_USER_MODE TRUE)
add_dependencies(sh4_dccom_objs psdk xdk)

sh4_pe_module(dccom
    DLL
    FILE dccom.dll
    BASE 0x10100000
    ENTRY _DllMain
    SUBSYSTEM windows
    SPEC ${DCWIN32_DIR}/dccom.spec
    OBJECTS sh4_dccom_objs
    LIBRARIES sh4_um_uuid
    IMPORTS ole32 oleaut32 user32 gdi32 kernel32 ntdll)
