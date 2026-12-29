#!/bin/bash
#
# PROJECT:     ReactOS SH-4 port (Dreamcast)
# PURPOSE:     Fetch the external sources of PuTTY
#
# The sources are not kept in the repository: this script downloads the
# pinned release, checks it against its SHA-256 (the release's sha512sums
# file gives f52c3f58...c19d761b as its SHA-512) and unpacks it into the
# external tree (default ~/reactos-dc-ext, or $REACTOS_DC_EXT) as a git
# work tree with the release as its first commit; patches/putty.patch,
# when there is one, is applied on top.
#
#   PuTTY 0.85 (Simon Tatham and contributors, MIT licence,
#   www.chiark.greenend.org.uk/~sgtatham/putty): the SSH, Telnet, rlogin,
#   raw and serial client (putty.exe), and its command-line tools:
#   psftp.exe, pscp.exe and plink.exe.
#
# boot/sh4/putty/CMakeLists.txt builds from that tree when it exists.
#
# Usage: prepare.sh [--force]   (--force unpacks again from scratch)
#
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
EXT=${REACTOS_DC_EXT:-$HOME/reactos-dc-ext}
DL=$EXT/dl

PUTTY=putty-0.85
PUTTY_URL=https://the.earth.li/~sgtatham/putty/0.85/$PUTTY.tar.gz
PUTTY_SHA=13fd4db2936d03b73812a7bcc2a658e4dd29cc776a56c3670a7fc6f1a0ee8af8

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

unpack $PUTTY $PUTTY.tar.gz $PUTTY_URL $PUTTY_SHA putty
