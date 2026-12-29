#!/usr/bin/env python3
#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Make lua.ico from the Lua logo of the release (doc/logo.png)
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# doc/logo.png is a 128x128 RGBA picture (8 bits a channel, no
# interlacing), opaque on a white background. It is read with zlib alone;
# the background, the near-white pixels reached from the border, is made
# transparent (the white moon inside the blue disc stays); then it is
# scaled down by averaging (each colour weighted by its alpha) and written
# as a .ico of two images, 32x32 and 16x16, 32 bits per pixel with alpha
# plus the AND mask.
#
# Usage: mkicon.py <logo.png> <out.ico>
#
import struct
import sys
import zlib

SIZES = (32, 16)


def read_png(path):
    data = open(path, "rb").read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        sys.exit("mkicon.py: %s is not a PNG file" % path)
    pos, idat, header = 8, b"", None
    while pos < len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if kind == b"IHDR":
            header = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            idat += body
        elif kind == b"IEND":
            break
    width, height, depth, colour, _, _, interlace = header
    if depth != 8 or colour != 6 or interlace != 0:
        sys.exit("mkicon.py: only 8-bit RGBA PNG without interlacing")
    raw = zlib.decompress(idat)
    stride, bpp = width * 4, 4
    rows, prev, pos = [], bytearray(stride), 0
    for _ in range(height):
        kind, line = raw[pos], bytearray(raw[pos + 1:pos + 1 + stride])
        pos += 1 + stride
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if kind == 1:
                line[i] = (line[i] + a) & 255
            elif kind == 2:
                line[i] = (line[i] + b) & 255
            elif kind == 3:
                line[i] = (line[i] + (a + b) // 2) & 255
            elif kind == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pred = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                line[i] = (line[i] + pred) & 255
        rows.append(line)
        prev = line
    return width, height, rows


def clear_background(width, height, rows, level=0xE0):
    def light(x, y):
        r, g, b, a = rows[y][x * 4:x * 4 + 4]
        return a and r >= level and g >= level and b >= level
    todo = [(x, y) for x in range(width) for y in (0, height - 1)]
    todo += [(x, y) for y in range(height) for x in (0, width - 1)]
    while todo:
        x, y = todo.pop()
        if 0 <= x < width and 0 <= y < height and light(x, y):
            rows[y][x * 4 + 3] = 0
            todo += [(x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)]


def scale(width, height, rows, size):
    if width % size or height % size:
        sys.exit("mkicon.py: %dx%d does not scale to %d" % (width, height, size))
    fx, fy = width // size, height // size
    out = []
    for y in range(size):
        line = []
        for x in range(size):
            sr = sg = sb = sa = 0
            for yy in range(y * fy, (y + 1) * fy):
                row = rows[yy]
                for xx in range(x * fx, (x + 1) * fx):
                    r, g, b, a = row[xx * 4:xx * 4 + 4]
                    sr += r * a
                    sg += g * a
                    sb += b * a
                    sa += a
            n = fx * fy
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
    width, height, rows = read_png(sys.argv[1])
    clear_background(width, height, rows)
    images = [icon_image(scale(width, height, rows, s), s) for s in SIZES]
    out = struct.pack("<HHH", 0, 1, len(images))
    offset = 6 + 16 * len(images)
    for size, image in zip(SIZES, images):
        out += struct.pack("<BBBBHHII", size, size, 0, 0, 1, 32,
                           len(image), offset)
        offset += len(image)
    for image in images:
        out += image
    open(sys.argv[2], "wb").write(out)


if __name__ == "__main__":
    main()
