#!/bin/sh
#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Package a raw boot binary as a self-booting Dreamcast CDI
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# Usage: mkcdi.sh <boot.bin> <work dir> <output dir>
# Tools come from the environment: SCRAMBLE, MAKEIP (KallistiOS utils),
# CDI4DC (BootDreams cdi4dc), plus mkisofs from the host.
#
# The image is named reactosYYYYMMDD_HHMM.cdi and an existing file is never
# overwritten: a numeric suffix is added instead.
#

set -e

if [ $# -ne 3 ]; then
    echo "usage: $0 <boot.bin> <work dir> <output dir>" >&2
    exit 1
fi

BOOT_BIN=$1
WORK_DIR=$2
OUTPUT_DIR=$3

for tool in "$SCRAMBLE" "$MAKEIP" "$CDI4DC"; do
    if [ -z "$tool" ] || [ ! -x "$tool" ]; then
        echo "mkcdi.sh: missing tool '$tool' (set SCRAMBLE, MAKEIP and CDI4DC)" >&2
        exit 1
    fi
done
command -v mkisofs >/dev/null || { echo "mkcdi.sh: mkisofs not found" >&2; exit 1; }

rm -rf "$WORK_DIR"
mkdir -p "$WORK_DIR/root" "$OUTPUT_DIR"

"$SCRAMBLE" "$BOOT_BIN" "$WORK_DIR/root/1ST_READ.BIN"
"$MAKEIP" -f -g "REACTOS SH4" -c "REACTOS" "$WORK_DIR/IP.BIN"

# Session 2 of a self-boot disc starts at sector 11702
mkisofs -quiet -C 0,11702 -V REACTOS_DC -G "$WORK_DIR/IP.BIN" -r -J -l \
        -o "$WORK_DIR/reactos.iso" "$WORK_DIR/root"

STAMP=$(date +%Y%m%d_%H%M)
NAME="reactos$STAMP"
N=2
while [ -e "$OUTPUT_DIR/$NAME.cdi" ]; do
    NAME="reactos${STAMP}_$N"
    N=$((N + 1))
done

# cdi4dc writes next to the current directory; run it from the work dir
( cd "$WORK_DIR" && "$CDI4DC" reactos.iso reactos.cdi >/dev/null )
cp "$WORK_DIR/reactos.cdi" "$OUTPUT_DIR/$NAME.cdi"
echo "CDI: $OUTPUT_DIR/$NAME.cdi"
