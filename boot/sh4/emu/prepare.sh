#!/bin/bash
#
# PROJECT:     ReactOS SH-4 port (Dreamcast)
# PURPOSE:     Fetch the external sources of the emulators
#
# The sources are not kept in the repository: this script downloads the
# pinned snapshots, checks them against their SHA-256 and unpacks them
# into the external tree (default ~/reactos-dc-ext, or $REACTOS_DC_EXT),
# each as a git work tree with the snapshot as its first commit;
# patches/<name>.patch, when there is one, is applied on top.
#
#   SMS Plus GX (github.com/libretro/smsplus-gx, GPL-2.0-or-later): the
#   Sega Master System, Game Gear and SG-1000.
#   InfoNES (github.com/jay-kumogata/InfoNES, Apache-2.0): the NES; its
#   patch makes the sound 22050 Hz and repairs the APU (envelopes and
#   sweeps that never ran, silenced channels that replayed old samples).
#
# boot/sh4/emu/CMakeLists.txt builds from those trees when they exist. No
# game is part of the build: users put their own on the card.
#
# Usage: prepare.sh [--force]   (--force unpacks again from scratch)
#
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
EXT=${REACTOS_DC_EXT:-$HOME/reactos-dc-ext}
DL=$EXT/dl

SMSPLUS_COMMIT=ebb3fe198834b655162aed6a58cba270ff3de508
SMSPLUS=smsplus-gx-$SMSPLUS_COMMIT
SMSPLUS_URL=https://github.com/libretro/smsplus-gx/archive/$SMSPLUS_COMMIT.tar.gz
SMSPLUS_SHA=b8dc181c989a6455da1ab9bb0f884e3fb2f4508e685f4dd36e9228170c75c157

INFONES_COMMIT=372e34307f3df4248a3b1da06795f48000d22482
INFONES=InfoNES-$INFONES_COMMIT
INFONES_URL=https://github.com/jay-kumogata/InfoNES/archive/$INFONES_COMMIT.tar.gz
INFONES_SHA=6c836ec55d8fe62887833569f995e81b7b848de7a4d78d203aa74cf5c6be408f

FORCE=0
[ "$1" = "--force" ] && FORCE=1
mkdir -p "$DL"

# unpack <tree name> <tarball name> <url> <sha256> <patch name>
unpack() {
    local name=$1 file=$DL/$2 url=$3 sha=$4 patch=$HERE/patches/$5.patch
    local dir=$EXT/$name

    if [ ! -f "$file" ]; then
        curl -sSfL -o "$file.part" "$url"
        mv "$file.part" "$file"
    fi
    echo "$sha  $file" | sha256sum -c --quiet -

    if [ -d "$dir" ] && [ "$FORCE" != 1 ]; then
        return 0
    fi
    rm -rf "$dir"
    tar -C "$EXT" -xzf "$file"
    git -C "$dir" init -q
    git -C "$dir" add -A
    git -C "$dir" -c user.name=release -c user.email=release@localhost \
        commit -q -m "$name snapshot"
    if [ -f "$patch" ]; then
        git -C "$dir" apply --whitespace=nowarn "$patch"
    fi
    echo "unpacked $name"
}

unpack $SMSPLUS $SMSPLUS.tar.gz $SMSPLUS_URL $SMSPLUS_SHA smsplus-gx
unpack $INFONES $INFONES.tar.gz $INFONES_URL $INFONES_SHA infones
