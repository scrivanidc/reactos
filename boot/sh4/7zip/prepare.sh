#!/bin/bash
#
# PROJECT:     ReactOS SH-4 port (Dreamcast)
# PURPOSE:     Fetch the external sources of 7-Zip
#
# The sources are not kept in the repository: this script downloads the
# pinned release, checks it against its SHA-256 and unpacks it into the
# external tree (default ~/reactos-dc-ext, or $REACTOS_DC_EXT) as a git
# work tree with the release as its first commit; patches/7z920.patch,
# when there is one, is applied on top.
#
#   7-Zip 9.20 (www.7-zip.org, GNU LGPL with the unRAR restriction, see
#   its DOC/License.txt): the File Manager (7zFM.exe) with the archive
#   formats built in, as its Bundles/Fm makefile builds it.
#
# boot/sh4/7zip/CMakeLists.txt builds from that tree when it exists.
#
# Usage: prepare.sh [--force]   (--force unpacks again from scratch)
#
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
EXT=${REACTOS_DC_EXT:-$HOME/reactos-dc-ext}
DL=$EXT/dl

SZ=7z920
SZ_URL=https://www.7-zip.org/a/$SZ.tar.bz2
SZ_SHA=a151d8faced15ed3035f0aac43679b512dd66ae7885898cc2bc8a5823aad81fb

FORCE=0
[ "$1" = "--force" ] && FORCE=1
mkdir -p "$DL"

file=$DL/$SZ.tar.bz2
dir=$EXT/$SZ
patch=$HERE/patches/$SZ.patch
if [ ! -f "$file" ]; then
    curl -sSfL -o "$file.part" "$SZ_URL"
    mv "$file.part" "$file"
fi
echo "$SZ_SHA  $file" | sha256sum -c --quiet -

if [ -d "$dir/.git" ] && [ "$FORCE" != 1 ]; then
    exit 0
fi
# The release has no top directory of its own
rm -rf "$dir"
mkdir -p "$dir"
tar -C "$dir" -xjf "$file"
git -C "$dir" init -q
git -C "$dir" add -A
git -C "$dir" -c user.name=release -c user.email=release@localhost \
    commit -q -m "$SZ release"
if [ -f "$patch" ]; then
    git -C "$dir" apply --whitespace=nowarn "$patch"
fi
echo "unpacked $SZ"
