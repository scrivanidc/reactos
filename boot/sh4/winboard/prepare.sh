#!/bin/bash
#
# PROJECT:     ReactOS SH-4 port (Dreamcast)
# PURPOSE:     Fetch the external sources of WinBoard and Fairy-Max
#
# The sources are not kept in the repository: this script downloads the
# pinned releases, checks them against their SHA-256 and unpacks them into
# the external tree (default ~/reactos-dc-ext, or $REACTOS_DC_EXT), each
# as a git work tree with the release as its first commit;
# patches/<name>.patch, when there is one, is applied on top.
#
#   XBoard 4.9.1 (www.gnu.org/software/xboard, GPL-3.0-or-later): its
#   winboard/ folder is WinBoard, the Win32 front end, built with the
#   shared back end of the release (backend.c, moves.c, parser.c...).
#   Fairy-Max 5.0b (H.G. Muller; free to use for any purpose, see its
#   copyright file): the chess engine WinBoard runs as a child process,
#   talking the xboard protocol through pipes. The Debian pool keeps the
#   release tarball.
#
# boot/sh4/winboard/CMakeLists.txt builds from those trees when they
# exist.
#
# Usage: prepare.sh [--force]   (--force unpacks again from scratch)
#
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
EXT=${REACTOS_DC_EXT:-$HOME/reactos-dc-ext}
DL=$EXT/dl

XBOARD=xboard-4.9.1
XBOARD_URL=https://ftp.gnu.org/gnu/xboard/$XBOARD.tar.gz
XBOARD_SHA=2b2e53e8428ad9b6e8dc8a55b3a5183381911a4dae2c0072fa96296bbb1970d6

FAIRYMAX=fairymax-5.0b
FAIRYMAX_FILE=fairymax_5.0b.orig.tar.gz
FAIRYMAX_URL=http://deb.debian.org/debian/pool/main/f/fairymax/$FAIRYMAX_FILE
FAIRYMAX_SHA=3e36ba168aa10179225f8dd6953d1c39c4cd4526572765b2e9c77717efe3e52f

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

    if [ -d "$dir/.git" ] && [ "$FORCE" != 1 ]; then
        return 0
    fi
    rm -rf "$dir"
    tar -C "$EXT" -xzf "$file"
    git -C "$dir" init -q
    git -C "$dir" add -A
    git -C "$dir" -c user.name=release -c user.email=release@localhost \
        commit -q -m "$name release"
    if [ -f "$patch" ]; then
        git -C "$dir" apply --whitespace=nowarn "$patch"
    fi
    echo "unpacked $name"
}

unpack $XBOARD $XBOARD.tar.gz $XBOARD_URL $XBOARD_SHA xboard
unpack $FAIRYMAX $FAIRYMAX_FILE $FAIRYMAX_URL $FAIRYMAX_SHA fairymax
