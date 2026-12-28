#!/usr/bin/env python3
#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Make doom.ico from the icon of doomgeneric (icon.c)
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# icon.c (from Chocolate Doom) holds a 32x32 picture as RGB bytes, black
# being the transparent colour. This writes it as a one-image .ico,
# 32 bits per pixel with alpha plus the AND mask.
#
# Usage: mkicon.py <icon.c> <out.ico>
#
import re
import struct
import sys

src = open(sys.argv[1], encoding="latin-1").read()
w = int(re.search(r"icon_w\s*=\s*(\d+)", src).group(1))
h = int(re.search(r"icon_h\s*=\s*(\d+)", src).group(1))
body = src[src.index("icon_data"):]
body = body[body.index("{") + 1:body.index("}")]
data = [int(x, 16) for x in re.findall(r"0x([0-9a-fA-F]{2})", body)]
if len(data) != w * h * 3:
    sys.exit("mkicon.py: %d bytes for %dx%d" % (len(data), w, h))

xor = bytearray()
mask = bytearray()
mask_stride = ((w + 31) // 32) * 4
for y in range(h - 1, -1, -1):          # bottom-up rows
    row = bytearray(mask_stride)
    for x in range(w):
        r, g, b = data[(y * w + x) * 3:(y * w + x) * 3 + 3]
        clear = (r | g | b) == 0
        xor += bytes((b, g, r, 0 if clear else 255))
        if clear:
            row[x // 8] |= 0x80 >> (x % 8)
    mask += row

header = struct.pack("<IiiHHIIiiII", 40, w, h * 2, 1, 32, 0,
                     len(xor) + len(mask), 0, 0, 0, 0)
image = header + xor + mask
ico = struct.pack("<HHH", 0, 1, 1)
ico += struct.pack("<BBBBHHII", w & 255, h & 255, 0, 0, 1, 32,
                   len(image), 6 + 16)
with open(sys.argv[2], "wb") as f:
    f.write(ico + image)
