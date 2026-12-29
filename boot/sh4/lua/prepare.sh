#!/bin/bash
#
# PROJECT:     ReactOS SH-4 port (Dreamcast)
# PURPOSE:     Fetch the external sources of Lua
#
# The sources are not kept in the repository: this script downloads the
# pinned release, checks it against its SHA-256 (the one www.lua.org/ftp
# publishes) and unpacks it into the external tree (default
# ~/reactos-dc-ext, or $REACTOS_DC_EXT) as a git work tree with the
# release as its first commit; patches/lua.patch, when there is one, is
# applied on top.
#
#   Lua 5.5.1 (www.lua.org, MIT licence, see its doc/readme.html): the
#   interpreter (lua.exe) and the compiler (luac.exe).
#
# boot/sh4/lua/CMakeLists.txt builds from that tree when it exists.
#
# Usage: prepare.sh [--force]   (--force unpacks again from scratch)
#
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
EXT=${REACTOS_DC_EXT:-$HOME/reactos-dc-ext}
DL=$EXT/dl

LUA=lua-5.5.1
LUA_URL=https://www.lua.org/ftp/$LUA.tar.gz
LUA_SHA=1c4b4068d67061f2a2231ad2b5422e77acea1487ea9890f6320af614f4373dce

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

unpack $LUA $LUA.tar.gz $LUA_URL $LUA_SHA lua
