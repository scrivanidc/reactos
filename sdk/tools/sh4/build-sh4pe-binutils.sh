#!/bin/sh
#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build the sh-pe binutils used to link SH-4 PE images
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# Usage: build-sh4pe-binutils.sh [prefix] [work dir]
#   prefix   install location (default: $HOME/sh4pe-tools)
#   work dir scratch space for the source and build trees (default: /tmp/sh4pe),
#            removed at the end
#
# The compiler stays the sh-elf GCC (KallistiOS toolchain); these binutils
# (ld, as, objcopy, windres, windmc) link its ELF objects into PE images.
# binutils-shl-arch.patch lets windres/windmc detect the "sh" architecture
# from the "pe-shl" target name; binutils-sh-rva.patch lets gas emit .rva
# (image-relative) relocations, used by the PE import and export tables.
#

set -e

VERSION=2.45.1
PREFIX=${1:-$HOME/sh4pe-tools}
WORK=${2:-/tmp/sh4pe}
PATCH_DIR=$(cd "$(dirname "$0")" && pwd)

mkdir -p "$WORK"
cd "$WORK"

if [ ! -d "binutils-$VERSION" ]; then
    [ -f "binutils-$VERSION.tar.xz" ] || \
        curl -sSLO "https://ftp.gnu.org/gnu/binutils/binutils-$VERSION.tar.xz"
    tar xf "binutils-$VERSION.tar.xz"
    for PATCH in "$PATCH_DIR"/binutils-*.patch; do
        (cd "binutils-$VERSION" && patch -p1 < "$PATCH")
    done
fi

rm -rf build
mkdir build
cd build
"../binutils-$VERSION/configure" \
    --target=sh-pe --enable-targets=sh-elf --prefix="$PREFIX" \
    --disable-nls --disable-werror --disable-gdb --disable-gdbserver \
    --disable-sim --disable-gprof --disable-gprofng --disable-libctf \
    --disable-readline --without-zstd > configure.log 2>&1
make -j"$(nproc)" all-ld all-gas all-binutils > make.log 2>&1
make install-ld install-gas install-binutils > install.log 2>&1

rm -rf "$PREFIX/share"
strip "$PREFIX"/bin/* "$PREFIX"/sh-pe/bin/* 2>/dev/null || true

cd /
rm -rf "$WORK"
echo "sh-pe binutils $VERSION installed in $PREFIX"
