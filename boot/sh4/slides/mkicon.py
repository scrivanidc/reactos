#!/usr/bin/env python3
#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Draw slides.ico, the icon of the presentation program
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# A projection screen drawn at 64x64 (a slide with its title, three
# points and a picture, on a stand), scaled down by averaging to the 32x32
# and 16x16 images of the .ico, 32 bits per pixel with alpha plus the AND
# mask.
#
# Usage: mkicon.py <out.ico>
#
import struct
import sys

SIZE = 64
SIZES = (32, 16)

WHITE = (255, 255, 255, 255)
BORDER = (70, 70, 80, 255)
TITLE = (220, 110, 30, 255)
INK = (60, 60, 70, 255)
SKY = (90, 160, 225, 255)
HILL = (60, 150, 70, 255)
SUN = (250, 200, 50, 255)
STAND = (110, 110, 120, 255)


def draw():
    img = [[(0, 0, 0, 0)] * SIZE for _ in range(SIZE)]

    def rect(x1, y1, x2, y2, colour):
        for y in range(y1, y2):
            for x in range(x1, x2):
                img[y][x] = colour

    # all at even coordinates: whole pixels at 32x32
    rect(28, 44, 36, 56, STAND)                 # the stand
    rect(18, 56, 46, 60, STAND)
    rect(2, 4, 62, 46, BORDER)                  # the screen
    rect(4, 6, 60, 44, WHITE)
    rect(8, 10, 44, 16, TITLE)                  # the title
    for y in (22, 28, 34):                      # the points
        rect(8, y, 12, y + 4, INK)
        rect(14, y, 30, y + 2, INK)
    rect(34, 20, 56, 40, SKY)                   # the picture
    rect(34, 32, 56, 40, HILL)
    rect(40, 28, 50, 32, HILL)
    rect(48, 22, 52, 26, SUN)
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
