#!/bin/sh
#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Package a raw boot binary as a GD-ROM image (GDI) for emulators
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# Usage: mkgdi.sh <boot.bin> <work dir> <output dir>
# MAKEIP comes from the environment (KallistiOS utils), plus mkisofs.
#
# Emulators with full SH-4 MMU emulation (MAME) boot GD-ROM images more
# reliably than self-boot CDIs. Layout of a GD-ROM:
#   track 1  data  LBA 0       (low density area, unused by the boot)
#   track 2  audio LBA 450
#   track 3  data  LBA 45000   (high density area: IP.BIN + ISO 9660)
# The boot program is not scrambled on a GD-ROM.
#
# Writes <output dir>/reactos.gdi and its tracks, replacing the previous
# ones (this is a work image, the CDIs are the archived builds).
#

set -e

if [ $# -ne 3 ]; then
    echo "usage: $0 <boot.bin> <work dir> <output dir>" >&2
    exit 1
fi

BOOT_BIN=$1
WORK_DIR=$2
OUTPUT_DIR=$3

if [ -z "$MAKEIP" ] || [ ! -x "$MAKEIP" ]; then
    echo "mkgdi.sh: missing tool '$MAKEIP' (set MAKEIP)" >&2
    exit 1
fi
command -v mkisofs >/dev/null || { echo "mkgdi.sh: mkisofs not found" >&2; exit 1; }

rm -rf "$WORK_DIR"
mkdir -p "$WORK_DIR/root" "$OUTPUT_DIR"

cp "$BOOT_BIN" "$WORK_DIR/root/1ST_READ.BIN"
"$MAKEIP" -f -g "REACTOS SH4" -c "REACTOS" "$WORK_DIR/IP.BIN"

# Track 3: the ISO 9660 file system of the high density area
mkisofs -quiet -C 0,45000 -V REACTOS_DC -G "$WORK_DIR/IP.BIN" -r -J -l \
        -o "$OUTPUT_DIR/track03.bin" "$WORK_DIR/root"

# Tracks 1 and 2: placeholders of the usual sizes
dd if=/dev/zero of="$OUTPUT_DIR/track01.bin" bs=2048 count=300 2>/dev/null
dd if=/dev/zero of="$OUTPUT_DIR/track02.raw" bs=2352 count=300 2>/dev/null

cat > "$OUTPUT_DIR/reactos.gdi" <<EOF
3
1 0 4 2048 track01.bin 0
2 450 0 2352 track02.raw 0
3 45000 4 2048 track03.bin 0
EOF

echo "GDI: $OUTPUT_DIR/reactos.gdi"
