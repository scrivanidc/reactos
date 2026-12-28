#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the NetSurf web browser (its Windows front end) with
#              libcurl on Schannel as its fetcher (ROADMAP-SH4.md stage 7)
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# NetSurf 3.11 (its libraries included) and curl 8.24.0 are not in the
# repository: prepare.sh fetches the release tarballs into the external
# tree (REACTOS_DC_EXT, default ~/reactos-dc-ext), applies patches/*.patch
# and generates what their makefiles generate with host tools, the source
# lists of the libraries among them (gen/<library>.txt). Without that tree
# nothing here is built.
#
# Everything links statically into netsurf.exe; its resources (style
# sheets, the welcome page, the English messages) are in the image, so
# the card holds the one file. Not built: JavaScript (duktape), SVG, WebP,
# JPEG XL, PDF export, libnslog (NetSurf logs on its own). curl keeps only
# HTTP and HTTPS; TLS and the certificate checks are Schannel's and
# crypt32's (the roots of System32\caroots.bin).
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../pe/sh4pe.cmake)

if(DEFINED ENV{REACTOS_DC_EXT})
    set(NS_EXT $ENV{REACTOS_DC_EXT})
else()
    set(NS_EXT $ENV{HOME}/reactos-dc-ext)
endif()
set(NS_ROOT ${NS_EXT}/netsurf-all-3.11)
set(NS_GEN ${NS_ROOT}/gen)
set(CURL_DIR ${NS_EXT}/curl-8.24.0)
if(NOT EXISTS ${NS_GEN}/testament.h OR NOT EXISTS ${CURL_DIR}/lib/Makefile.inc)
    message(STATUS "NetSurf: ${NS_EXT} is not prepared (boot/sh4/netsurf/prepare.sh), not built")
    return()
endif()

set(NS_DIR ${NS_ROOT}/netsurf)
set(NS_COMPAT ${CMAKE_CURRENT_SOURCE_DIR}/compat)
set(LIBS_INCLUDE ${REACTOS_SOURCE_DIR}/sdk/include/reactos/libs)
set(NS_LIBRARIES libwapcaplet libparserutils libhubbub libdom libcss libnsbmp
    libnsgif libnsutils libutf8proc libnspsl)

# The public headers of every library, and the POSIX pieces the C runtime
# lacks (compat)
set(NS_INCLUDES ${NS_COMPAT} ${NS_GEN}/include)
foreach(_lib ${NS_LIBRARIES})
    list(APPEND NS_INCLUDES ${NS_ROOT}/${_lib}/include)
endforeach()
list(APPEND NS_INCLUDES ${NS_ROOT}/libutf8proc/include/libutf8proc)

# Options common to the external code: its own warnings are not ours to
# fix (-w); C99 with the GNU extensions; the Vista API (curl's minimum);
# the POSIX names of the C runtime (oldnames) and the missing ones
# (compat/nscompat.h)
set(NS_OPTIONS -w -std=gnu99 -U_WIN32_WINNT -D_WIN32_WINNT=0x600 -UWINVER -DWINVER=0x600
    "SHELL:-include ${NS_COMPAT}/nscompat.h")
set(NS_DEFINITIONS _BSD_SOURCE _DEFAULT_SOURCE UTF8PROC_STATIC CURL_STATICLIB
    _CRT_DECLARE_NONSTDC_NAMES=1 _CRT_NONSTDC_NO_DEPRECATE _USE_MATH_DEFINES)

function(sh4_ns_objects TARGET)
    cmake_parse_arguments(O "" "" "SOURCES;INCLUDES;DEFINITIONS" ${ARGN})
    add_library(${TARGET} OBJECT ${O_SOURCES})
    target_include_directories(${TARGET} BEFORE PRIVATE ${O_INCLUDES} ${NS_INCLUDES})
    target_compile_definitions(${TARGET} PRIVATE ${NS_DEFINITIONS} ${O_DEFINITIONS})
    target_compile_options(${TARGET} PRIVATE ${NS_OPTIONS})
    set_target_properties(${TARGET} PROPERTIES SH4_USER_MODE TRUE)
    add_dependencies(${TARGET} psdk xdk)
endfunction()

#
# The NetSurf libraries, one object library each (their private headers
# share names: utils/utils.h is in several)
#
set(NS_LIBRARY_TARGETS)
foreach(_lib ${NS_LIBRARIES})
    file(STRINGS ${NS_GEN}/${_lib}.txt _files)
    list(TRANSFORM _files PREPEND ${NS_ROOT}/${_lib}/)
    set(_definitions)
    if(_lib STREQUAL libnsgif)
        set(_definitions NSGIF_NAME=nsgif NSGIF_VERSION=1.0.0)
    elseif(_lib STREQUAL libparserutils)
        # Its own codecs only: NetSurf converts the rest in utils/utf8.c
        set(_definitions WITHOUT_ICONV_FILTER)
    endif()
    sh4_ns_objects(sh4_ns_${_lib}
        SOURCES ${_files}
        INCLUDES ${NS_ROOT}/${_lib}/src ${NS_ROOT}/${_lib}/include
        DEFINITIONS ${_definitions})
    list(APPEND NS_LIBRARY_TARGETS sh4_ns_${_lib})
endforeach()

#
# libcurl: the sources of lib/Makefile.inc, configured by config-win32.h
# and these definitions
#
file(READ ${CURL_DIR}/lib/Makefile.inc _inc)
string(REGEX REPLACE "\\\\\r?\n" " " _inc "${_inc}")
set(CURL_SOURCES)
# (vquic and vssh build to the stubs of no HTTP/3 and no SSH)
foreach(_var LIB_CFILES LIB_VAUTH_CFILES LIB_VDNS_CFILES LIB_VTLS_CFILES
        LIB_VQUIC_CFILES LIB_VSSH_CFILES LIB_CURLX_CFILES)
    string(REGEX MATCH "\n${_var}[ \t]*=([^\n]*)" _match "${_inc}")
    separate_arguments(_files UNIX_COMMAND "${CMAKE_MATCH_1}")
    list(TRANSFORM _files PREPEND ${CURL_DIR}/lib/)
    list(APPEND CURL_SOURCES ${_files})
endforeach()
sh4_ns_objects(sh4_ns_curl
    SOURCES ${CURL_SOURCES}
    INCLUDES ${CURL_DIR}/lib ${CURL_DIR}/include ${LIBS_INCLUDE}/zlib
    DEFINITIONS HAVE_CONFIG_H BUILDING_LIBCURL USE_SCHANNEL USE_WINDOWS_SSPI CURL_HAVE_ZLIB
        CURL_DISABLE_LDAP CURL_DISABLE_DICT
        CURL_DISABLE_TELNET CURL_DISABLE_TFTP CURL_DISABLE_POP3
        CURL_DISABLE_IMAP CURL_DISABLE_SMTP CURL_DISABLE_GOPHER
        CURL_DISABLE_MQTT CURL_DISABLE_RTSP CURL_DISABLE_SMB CURL_DISABLE_FTP
        CURL_DISABLE_FILE CURL_DISABLE_WEBSOCKETS CURL_DISABLE_IPFS
        CURL_DISABLE_NTLM CURL_DISABLE_KERBEROS_AUTH CURL_DISABLE_NEGOTIATE_AUTH
        CURL_DISABLE_ALTSVC CURL_DISABLE_HSTS CURL_DISABLE_NETRC)

#
# NetSurf: the core and the Windows front end, as its makefiles list them
# with these features (Makefile.defaults, frontends/windows/Makefile)
#
set(NS_CORE_SOURCES
    # content
    content.c content_factory.c fetch.c hlcache.c llcache.c mimesniff.c
    textsearch.c urldb.c no_backing_store.c
    fetchers/data.c fetchers/resource.c fetchers/curl.c
    fetchers/about/about.c fetchers/about/blank.c fetchers/about/certificate.c
    fetchers/about/chart.c fetchers/about/choices.c fetchers/about/config.c
    fetchers/about/imagecache.c fetchers/about/nscolours.c fetchers/about/query.c
    fetchers/about/query_auth.c fetchers/about/query_fetcherror.c
    fetchers/about/query_privacy.c fetchers/about/query_timeout.c
    fetchers/about/testament.c
    fetchers/file/dirlist.c fetchers/file/file.c
    handlers/css/css.c handlers/css/dump.c handlers/css/internal.c
    handlers/css/hints.c handlers/css/select.c
    handlers/javascript/none/none.c handlers/javascript/fetcher.c
    handlers/html/box_construct.c handlers/html/box_inspect.c
    handlers/html/box_manipulate.c handlers/html/box_normalise.c
    handlers/html/box_special.c handlers/html/box_textarea.c handlers/html/css.c
    handlers/html/css_fetcher.c handlers/html/dom_event.c handlers/html/font.c
    handlers/html/form.c handlers/html/forms.c handlers/html/html.c
    handlers/html/imagemap.c handlers/html/interaction.c handlers/html/layout.c
    handlers/html/layout_flex.c handlers/html/object.c handlers/html/redraw.c
    handlers/html/redraw_border.c handlers/html/script.c handlers/html/table.c
    handlers/html/textselection.c
    handlers/text/textplain.c
    handlers/image/image.c handlers/image/image_cache.c handlers/image/bmp.c
    handlers/image/gif.c handlers/image/ico.c handlers/image/jpeg.c
    handlers/image/png.c)
list(TRANSFORM NS_CORE_SOURCES PREPEND ${NS_DIR}/content/)
set(_utils
    utils/bloom.c utils/corestrings.c utils/file.c utils/filename.c
    utils/filepath.c utils/hashmap.c utils/hashtable.c utils/idna.c
    utils/libdom.c utils/log.c utils/messages.c utils/nscolour.c
    utils/nsoption.c utils/punycode.c utils/ssl_certs.c utils/talloc.c
    utils/time.c utils/url.c utils/useragent.c utils/utf8.c utils/utils.c
    utils/http/challenge.c utils/http/generics.c utils/http/primitives.c
    utils/http/parameter.c utils/http/cache-control.c
    utils/http/content-disposition.c utils/http/content-type.c
    utils/http/strict-transport-security.c utils/http/www-authenticate.c
    utils/nsurl/nsurl.c utils/nsurl/parse.c
    desktop/cookie_manager.c desktop/knockout.c desktop/hotlist.c
    desktop/mouse.c desktop/plot_style.c desktop/print.c desktop/search.c
    desktop/searchweb.c desktop/scrollbar.c desktop/textarea.c
    desktop/version.c desktop/system_colour.c desktop/local_history.c
    desktop/global_history.c desktop/treeview.c desktop/page-info.c
    desktop/bitmap.c desktop/browser.c desktop/browser_window.c
    desktop/browser_history.c desktop/download.c desktop/frames.c
    desktop/netsurf.c desktop/cw_helper.c desktop/save_complete.c
    desktop/save_text.c desktop/selection.c desktop/textinput.c
    desktop/gui_factory.c desktop/save_pdf.c desktop/font_haru.c
    frontends/windows/main.c frontends/windows/window.c
    frontends/windows/gui.c frontends/windows/clipboard.c
    frontends/windows/drawable.c frontends/windows/plot.c
    frontends/windows/findfile.c frontends/windows/font.c
    frontends/windows/bitmap.c frontends/windows/about.c
    frontends/windows/prefs.c frontends/windows/download.c
    frontends/windows/fetch.c frontends/windows/file.c
    frontends/windows/local_history.c frontends/windows/schedule.c
    frontends/windows/windbg.c frontends/windows/pointers.c
    frontends/windows/corewindow.c frontends/windows/hotlist.c
    frontends/windows/cookies.c frontends/windows/global_history.c)
list(TRANSFORM _utils PREPEND ${NS_DIR}/)
list(APPEND NS_CORE_SOURCES ${_utils})

sh4_ns_objects(sh4_ns_netsurf
    SOURCES ${NS_CORE_SOURCES} ${NS_COMPAT}/compat.c ${NS_COMPAT}/compat_win.c
    INCLUDES ${NS_DIR} ${NS_DIR}/include ${NS_DIR}/frontends
        ${NS_DIR}/content/handlers ${NS_GEN} ${CURL_DIR}/include
        ${LIBS_INCLUDE}/libpng ${LIBS_INCLUDE}/libjpeg ${LIBS_INCLUDE}/zlib
        ${REACTOS_SOURCE_DIR}/sdk/lib/3rdparty/libwin-iconv
    DEFINITIONS nswin32 WITH_CURL WITH_UTF8PROC WITH_PNG WITH_BMP WITH_GIF
        WITH_JPEG WITH_NSPSL
        # Logs down to DEBUG are compiled in; only -v or -V prints them
        NETSURF_LOG_LEVEL=DEBUG)
# The settings with spaces in them (compat/nsconfig.h)
target_compile_options(sh4_ns_netsurf PRIVATE "SHELL:-include ${NS_COMPAT}/nsconfig.h")

# iconv for utils/utf8.c, on MultiByteToWideChar (sdk/lib/3rdparty)
sh4_ns_objects(sh4_ns_iconv
    SOURCES ${REACTOS_SOURCE_DIR}/sdk/lib/3rdparty/libwin-iconv/win_iconv.c)

sh4_pe_module(netsurf
    FILE netsurf.exe
    BASE 0x01000000
    ENTRY _WinMainCRTStartup
    SUBSYSTEM windows
    OBJECTS sh4_ns_netsurf
    LIBRARIES sh4_um_crtinit sh4_um_winmaincrt ${NS_LIBRARY_TARGETS} sh4_ns_curl sh4_ns_iconv
        sh4_um_zlib sh4_um_crtex_vista
    IMPORTS libpng libjpeg comctl32 comdlg32 shell32 shlwapi gdi32 user32
        bcrypt crypt32 secur32 ws2_32 msvcrt kernel32_vista kernel32
    OLDNAMES
    RESOURCES ${NS_DIR}/frontends/windows/res/resource.rc)
