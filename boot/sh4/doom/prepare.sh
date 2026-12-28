#!/bin/bash
#
# PROJECT:     ReactOS SH-4 port (Dreamcast)
# PURPOSE:     Fetch the external sources of Doom (doomgeneric and the OPL
#              music of Chocolate Doom)
#
# The sources are not kept in the repository: this script downloads the
# pinned snapshots, checks them against their SHA-256 and unpacks them
# into the external tree (default ~/reactos-dc-ext, or $REACTOS_DC_EXT),
# each as a git work tree with the snapshot as its first commit;
# patches/<name>.patch, when there is one, is applied on top.
#
#   doomgeneric (github.com/ozkl/doomgeneric, GPL-2.0): the engine.
#   Chocolate Doom 2.2.1 (github.com/chocolate-doom, GPL-2.0): only its OPL
#   library (opl/, the DBOPL emulator of DOSBox) and its OPL music player
#   (src/i_oplmusic.c, src/midifile.c). 2.2.1 is the last release with
#   DBOPL, which makes its samples at the output rate; later releases
#   emulate the chip at its own 49716 Hz, too slow for the SH-4.
#
# boot/sh4/doom/CMakeLists.txt builds from those trees when they exist. The
# game data (an IWAD such as the shareware DOOM1.WAD) is not part of the
# build: the user puts it on the card.
#
# Usage: prepare.sh [--force]   (--force unpacks again from scratch)
#
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
EXT=${REACTOS_DC_EXT:-$HOME/reactos-dc-ext}
DL=$EXT/dl

DOOMGENERIC_COMMIT=e257a09527062bfb986b6e5e0780839b6cbd5b71
DOOMGENERIC=doomgeneric-$DOOMGENERIC_COMMIT
DOOMGENERIC_URL=https://github.com/ozkl/doomgeneric/archive/$DOOMGENERIC_COMMIT.tar.gz
DOOMGENERIC_SHA=26f8f60daa6c6e4d3c01e5eac9fb700d592dede803d13ac848154ff356b2a2e7

CHOCOLATE=chocolate-doom-chocolate-doom-2.2.1
CHOCOLATE_FILE=chocolate-doom-2.2.1.tar.gz
CHOCOLATE_URL=https://github.com/chocolate-doom/chocolate-doom/archive/refs/tags/chocolate-doom-2.2.1.tar.gz
CHOCOLATE_SHA=aa924052f3cadc4f0a8b8b92c69d134f9ca4d35add1b0a86bf9e04b6c1b71d90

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

unpack $DOOMGENERIC $DOOMGENERIC.tar.gz $DOOMGENERIC_URL $DOOMGENERIC_SHA doomgeneric
unpack $CHOCOLATE $CHOCOLATE_FILE $CHOCOLATE_URL $CHOCOLATE_SHA chocolate-doom
