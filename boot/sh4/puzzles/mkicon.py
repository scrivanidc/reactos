#!/usr/bin/env python3
#
# PROJECT:     ReactOS SH-4 port (Dreamcast)
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Make a puzzle's .ico from the icons of its GTK front end
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# The puzzle collection ships its icons as XPM images in icons/<name>-icon.c
# (made from screenshots of each puzzle, in several sizes). Its Windows
# build makes .ico files from the same screenshots with tools of its own
# (icons/*.pl, ImageMagick); this takes the 48, 32 and 16 pixel XPMs as
# they are and writes them as 32 bpp images, "None" transparent.
#
# Usage: mkicon.py <name-icon.c> <output.ico>
#
import re
import struct
import sys

SIZES = (48, 32, 16)


def parse_xpms(text):
    """The XPM arrays of the file: {size: rows of RGBA tuples}."""
    images = {}
    for body in re.findall(r'\[\]\s*=\s*\{(.*?)\};', text, re.S):
        strings = re.findall(r'"((?:[^"\\]|\\.)*)"', body)
        if not strings:
            continue
        width, height, ncolors, cpp = (int(v) for v in strings[0].split()[:4])
        colors = {}
        for line in strings[1:1 + ncolors]:
            key = line[:cpp]
            match = re.search(r'\sc\s+(#[0-9A-Fa-f]{6}|None)', line[cpp:])
            if not match or match.group(1) == 'None':
                colors[key] = (0, 0, 0, 0)
            else:
                value = int(match.group(1)[1:], 16)
                colors[key] = (value >> 16, (value >> 8) & 255, value & 255, 255)
        rows = []
        for line in strings[1 + ncolors:1 + ncolors + height]:
            rows.append([colors[line[x * cpp:(x + 1) * cpp]] for x in range(width)])
        if width == height and len(rows) == height:
            images[width] = rows
    return images


def ico_image(rows):
    size = len(rows)
    header = struct.pack('<IiiHHIIiiII', 40, size, size * 2, 1, 32, 0, 0, 0, 0, 0, 0)
    pixels = bytearray()
    mask = bytearray()
    stride = ((size + 31) // 32) * 4
    for row in reversed(rows):  # bottom-up
        bits = bytearray(stride)
        for x, (r, g, b, a) in enumerate(row):
            pixels += bytes((b, g, r, a))
            if a == 0:
                bits[x // 8] |= 0x80 >> (x % 8)
        mask += bits
    return header + bytes(pixels) + bytes(mask)


def main():
    with open(sys.argv[1], encoding='latin-1') as source:
        images = parse_xpms(source.read())
    chosen = [size for size in SIZES if size in images]
    if not chosen:
        sys.exit('%s: no %s pixel icon' % (sys.argv[1], ' or '.join(map(str, SIZES))))
    blobs = [ico_image(images[size]) for size in chosen]
    out = struct.pack('<HHH', 0, 1, len(blobs))
    offset = 6 + 16 * len(blobs)
    for size, blob in zip(chosen, blobs):
        out += struct.pack('<BBBBHHII', size % 256, size % 256, 0, 0, 1, 32, len(blob), offset)
        offset += len(blob)
    with open(sys.argv[2], 'wb') as output:
        output.write(out + b''.join(blobs))


if __name__ == '__main__':
    main()
