#!/bin/bash
#
# PROJECT:     ReactOS SH-4 port (Dreamcast)
# PURPOSE:     Fetch the external sources of Simon Tatham's Portable Puzzle
#              Collection
#
# The sources are not kept in the repository: this script downloads the
# pinned snapshot, checks it against its SHA-256 and unpacks it into the
# external tree (default ~/reactos-dc-ext, or $REACTOS_DC_EXT) as a git
# work tree with the snapshot as its first commit; patches/puzzles.patch,
# when there is one, is applied on top.
#
#   Simon Tatham's Portable Puzzle Collection
#   (www.chiark.greenend.org.uk/~sgtatham/puzzles, MIT licence): the
#   puzzles and their native Windows front end (windows.c). The snapshot
#   is the one of 2026-11-29, commit 8291b01 of
#   https://git.tartarus.org/simon/puzzles.git (should the dated tarball
#   be gone from the site: git archive of that commit, with version.h as
#   the tarball has it).
#
# boot/sh4/puzzles/CMakeLists.txt builds from that tree when it exists.
#
# Usage: prepare.sh [--force]   (--force unpacks again from scratch)
#
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
EXT=${REACTOS_DC_EXT:-$HOME/reactos-dc-ext}
DL=$EXT/dl

PUZZLES=puzzles-20261129.8291b01
PUZZLES_URL=https://www.chiark.greenend.org.uk/~sgtatham/puzzles/$PUZZLES.tar.gz
PUZZLES_SHA=6692bd2f089c92a7fa912c5c6de32a595d20eafe422cc130f027c0349192b7e1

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
        commit -q -m "$name snapshot"
    if [ -f "$patch" ]; then
        git -C "$dir" apply --whitespace=nowarn "$patch"
    fi
    echo "unpacked $name"
}

unpack $PUZZLES $PUZZLES.tar.gz $PUZZLES_URL $PUZZLES_SHA puzzles
