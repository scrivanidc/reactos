#!/usr/bin/env python3
#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Draw sheet.ico, the icon of the spreadsheet
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# A sheet of cells drawn at 64x64 (its blue header row, the row numbers
# column, the grid, some values and the active cell), scaled down by
# averaging to the 32x32 and 16x16 images of the .ico, 32 bits per pixel
# with alpha plus the AND mask.
#
# Usage: mkicon.py <out.ico>
#
import struct
import sys

SIZE = 64
SIZES = (32, 16)

WHITE = (255, 255, 255, 255)
BORDER = (80, 80, 80, 255)
HEADER = (60, 110, 190, 255)
ROWHEAD = (214, 214, 214, 255)
GRID = (170, 170, 170, 255)
INK = (40, 40, 40, 255)
ACCENT = (30, 140, 80, 255)
ACTIVE = (20, 40, 120, 255)


def draw():
    img = [[(0, 0, 0, 0)] * SIZE for _ in range(SIZE)]

    def rect(x1, y1, x2, y2, colour):
        for y in range(y1, y2):
            for x in range(x1, x2):
                img[y][x] = colour

    # all at even coordinates: whole pixels at 32x32
    left, top, right, bottom = 4, 6, 60, 58
    rect(left, top, right, bottom, BORDER)
    rect(left + 2, top + 2, right - 2, bottom - 2, WHITE)
    rect(left + 2, top + 2, right - 2, 18, HEADER)                  # column names
    rect(left + 2, 18, 14, bottom - 2, ROWHEAD)                     # row numbers
    for x in (14, 28, 44):
        rect(x, 18, x + 2, bottom - 2, GRID)
    for y in (28, 38, 48):
        rect(left + 2, y, right - 2, y + 2, GRID)
    # values: text on the left, numbers on the right
    rect(18, 22, 26, 24, INK)
    rect(32, 22, 42, 24, INK)
    rect(48, 22, 56, 24, INK)
    rect(18, 32, 24, 34, INK)
    rect(34, 32, 42, 34, INK)
    rect(50, 32, 56, 34, INK)
    rect(18, 42, 26, 44, INK)
    rect(34, 42, 42, 44, INK)
    rect(48, 42, 56, 44, ACCENT)
    # the active cell, a sum
    rect(44, 48, 60, 50, ACTIVE)
    rect(44, 56, 60, 58, ACTIVE)
    rect(44, 48, 46, 58, ACTIVE)
    rect(58, 48, 60, 58, ACTIVE)
    rect(48, 52, 56, 54, ACCENT)
    return img


def scale(img, size):
    f = SIZE // size
    out = []
    for y in range(size):
        line = []
        for x in range(size):
            sr = sg = sb = sa = 0
            for yy in range(y * f, (y + 1) * f):
                for xx in range(x * f, (x + 1) * f):
                    r, g, b, a = img[yy][xx]
                    sr += r * a
                    sg += g * a
                    sb += b * a
                    sa += a
            n = f * f
            if sa:
                line.append((sr // sa, sg // sa, sb // sa, (sa + n // 2) // n))
            else:
                line.append((0, 0, 0, 0))
        out.append(line)
    return out


def icon_image(pixels, size):
    xor, mask = bytearray(), bytearray()
    mask_stride = ((size + 31) // 32) * 4
    for y in range(size - 1, -1, -1):          # bottom-up rows
        row = bytearray(mask_stride)
        for x in range(size):
            r, g, b, a = pixels[y][x]
            xor += bytes((b, g, r, a))
            if a < 128:
                row[x // 8] |= 0x80 >> (x % 8)
        mask += row
    header = struct.pack("<IiiHHIIiiII", 40, size, size * 2, 1, 32, 0,
                         len(xor) + len(mask), 0, 0, 0, 0)
    return header + xor + mask


def main():
    img = draw()
    images = [icon_image(scale(img, s), s) for s in SIZES]
    out = struct.pack("<HHH", 0, 1, len(images))
    offset = 6 + 16 * len(images)
    for size, image in zip(SIZES, images):
        out += struct.pack("<BBBBHHII", size, size, 0, 0, 1, 32,
                           len(image), offset)
        offset += len(image)
    for image in images:
        out += image
    open(sys.argv[1], "wb").write(out)


if __name__ == "__main__":
    main()
