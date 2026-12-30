#!/bin/bash
#
# PROJECT:     ReactOS SH-4 port (Dreamcast)
# PURPOSE:     Fetch the external sources of Notepad++
#
# The sources are not kept in the repository: this script downloads the
# pinned release, checks it against its SHA-256 and unpacks it into the
# external tree (default ~/reactos-dc-ext, or $REACTOS_DC_EXT) as a git
# work tree with the release as its first commit (and in a second, the
# changes the GNU tools need: its one UTF-16 source as UTF-8, forward
# slashes in the file names of its resource scripts);
# patches/npp-5.9.8.patch, when there is one, is applied on top.
#
#   Notepad++ 5.9.8 (the last 5.x, notepad-plus-plus.org, GNU GPL v2 or
#   later): PowerEditor (notepad++.exe) and the Scintilla 2.27 it comes
#   with, from the v5.9.8 tag of its GitHub repository.
#
# boot/sh4/notepadpp/CMakeLists.txt builds from that tree when it exists.
#
# Usage: prepare.sh [--force]   (--force unpacks again from scratch)
#
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
EXT=${REACTOS_DC_EXT:-$HOME/reactos-dc-ext}
DL=$EXT/dl

NPP=npp-5.9.8
NPP_URL=https://github.com/notepad-plus-plus/notepad-plus-plus/archive/refs/tags/v5.9.8.tar.gz
NPP_SHA=4002d5f9e72c85abf4cfa70b7cb2accb77dc81edd7fdd908ec01f86cd161721c

FORCE=0
[ "$1" = "--force" ] && FORCE=1
mkdir -p "$DL"

file=$DL/npp-v5.9.8.tar.gz
dir=$EXT/$NPP
patch=$HERE/patches/$NPP.patch
if [ ! -f "$file" ]; then
    curl -sSfL -o "$file.part" "$NPP_URL"
    mv "$file.part" "$file"
fi
echo "$NPP_SHA  $file" | sha256sum -c --quiet -

if [ -d "$dir/.git" ] && [ "$FORCE" != 1 ]; then
    exit 0
fi
rm -rf "$dir"
mkdir -p "$dir"
tar -C "$dir" --strip-components=1 -xzf "$file"
git -C "$dir" init -q
# The release is kept as it is: no line ending conversion
git -C "$dir" config core.autocrlf false
git -C "$dir" add -A
git -C "$dir" -c user.name=release -c user.email=release@localhost \
    commit -q -m "$NPP release"
# A commit of its own that the patch applies on, for the GNU tools: GCC
# reads no UTF-16 source (localizationString.h becomes UTF-8), windres
# opens no file named with backslashes (the icons, bitmaps and cursors of
# the resource scripts)
f=PowerEditor/src/localizationString.h
iconv -f UTF-16 -t UTF-8 "$dir/$f" > "$dir/$f.utf8"
mv "$dir/$f.utf8" "$dir/$f"
python3 -I - "$dir/PowerEditor/src" <<'PY'
import os, re, sys
name = re.compile(r'[^\s"]+\.(ico|bmp|cur|manifest)\b', re.I)
for top, dirs, files in os.walk(sys.argv[1]):
    for f in files:
        if f.lower().endswith('.rc'):
            p = os.path.join(top, f)
            data = open(p, 'rb').read().decode('latin-1')
            new = name.sub(lambda m: re.sub(r'\\+', '/', m.group(0)), data)
            if new != data:
                open(p, 'wb').write(new.encode('latin-1'))
PY
git -C "$dir" -c user.name=release -c user.email=release@localhost \
    commit -q -a -m "Sources for the GNU tools"
if [ -f "$patch" ]; then
    git -C "$dir" apply --whitespace=nowarn "$patch"
fi
echo "unpacked $NPP"
