#!/usr/bin/env python3
#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Presentation: the pictures of tests/pictest.c
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# Writes PNG pictures of every color type and bit depth (with tRNS, the
# five filters and Adam7 interlacing) and BMP pictures (1, 4, 8, 16, 24
# and 32 bits, bit fields with alpha, top-down rows, RLE), each with
# <name>.rgba, the pixels it holds (8 bits R G B A from the top), and
# list.txt: "<file> <width> <height> <expected>", the expected being ok or
# unsupported.
#
# Usage: mkpics.py <directory>
#
import os
import struct
import sys
import zlib


def chunk(kind, data):
    return (struct.pack(">I", len(data)) + kind + data +
            struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF))


def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    return b if pb <= pc else c


def filter_row(kind, row, prev, bpp):
    out = bytearray([kind])
    for i, v in enumerate(row):
        a = row[i - bpp] if i >= bpp else 0
        b = prev[i]
        c = prev[i - bpp] if i >= bpp else 0
        if kind == 0:
            f = v
        elif kind == 1:
            f = v - a
        elif kind == 2:
            f = v - b
        elif kind == 3:
            f = v - ((a + b) >> 1)
        else:
            f = v - paeth(a, b, c)
        out.append(f & 255)
    return out


def pack_samples(samples, depth):
    """A row of samples of depth bits as bytes"""
    if depth == 8:
        return bytearray(samples)
    if depth == 16:
        out = bytearray()
        for s in samples:
            out += struct.pack(">H", s)
        return out
    out = bytearray()
    acc = nbits = 0
    for s in samples:
        acc = (acc << depth) | s
        nbits += depth
        if nbits == 8:
            out.append(acc)
            acc = nbits = 0
    if nbits:
        out.append(acc << (8 - nbits))
    return out


ADAM7 = [(0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4),
         (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2)]


def write_png(path, w, h, ctype, depth, pixels, plte=None, trns=None, interlace=False):
    """pixels[y][x]: a tuple of the samples of the color type"""
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ctype]
    bpp = max(1, channels * depth // 8)
    raw = bytearray()
    passes = ADAM7 if interlace else [(0, 0, 1, 1)]
    n = 0
    for x0, y0, dx, dy in passes:
        xs = list(range(x0, w, dx))
        ys = list(range(y0, h, dy))
        if not xs or not ys:
            continue
        prev = None
        for y in ys:
            samples = []
            for x in xs:
                samples += list(pixels[y][x])
            row = pack_samples(samples, depth)
            if prev is None:
                prev = bytearray(len(row))
            raw += filter_row(n % 5, row, prev, bpp)
            prev = row
            n += 1
    data = b"\x89PNG\r\n\x1a\n"
    data += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, depth, ctype, 0, 0, 1 if interlace else 0))
    data += chunk(b"tEXt", b"Comment\0a chunk to skip")
    if plte:
        data += chunk(b"PLTE", bytes(sum(plte, ())))
    if trns is not None:
        data += chunk(b"tRNS", trns)
    z = zlib.compress(bytes(raw), 9)
    # IDAT in pieces, as encoders do
    for i in range(0, len(z), 97):
        data += chunk(b"IDAT", z[i:i + 97])
    data += chunk(b"IEND", b"")
    open(path, "wb").write(data)


def scale(v, depth):
    if depth == 16:
        return v >> 8
    return v * 255 // ((1 << depth) - 1)


def save_rgba(path, rgba):
    out = bytearray()
    for row in rgba:
        for p in row:
            out += bytes(p)
    open(path, "wb").write(out)


def png_cases(d, lst):
    w, h = 13, 11
    for depth in (1, 2, 4, 8, 16):
        mx = (1 << depth) - 1
        px = [[((x * 3 + y * 5) % (mx + 1),) for x in range(w)] for y in range(h)]
        trns_v = 1 % (mx + 1)
        name = "gray%d" % depth
        write_png(os.path.join(d, name + ".png"), w, h, 0, depth, px,
                  trns=struct.pack(">H", trns_v))
        save_rgba(os.path.join(d, name + ".rgba"),
                  [[(scale(p[0], depth),) * 3 + (0 if p[0] == trns_v else 255,) for p in row]
                   for row in px])
        lst.append((name + ".png", w, h, "ok"))
    for depth in (8, 16):
        mx = (1 << depth) - 1
        px = [[((x * 997 + y * 31) & mx, (x * 7 + y * 4099) & mx, (x * y * 13) & mx)
               for x in range(w)] for y in range(h)]
        trns = px[2][3]
        for interlace in (False, True):
            name = "rgb%d%s" % (depth, "i" if interlace else "")
            write_png(os.path.join(d, name + ".png"), w, h, 2, depth, px,
                      trns=struct.pack(">HHH", *trns), interlace=interlace)
            save_rgba(os.path.join(d, name + ".rgba"),
                      [[tuple(scale(v, depth) for v in p) + (0 if p == trns else 255,)
                        for p in row] for row in px])
            lst.append((name + ".png", w, h, "ok"))
        px4 = [[p + (((p[0] + p[1]) & mx),) for p in row] for row in px]
        name = "rgba%d" % depth
        write_png(os.path.join(d, name + ".png"), w, h, 6, depth, px4)
        save_rgba(os.path.join(d, name + ".rgba"),
                  [[tuple(scale(v, depth) for v in p) for p in row] for row in px4])
        lst.append((name + ".png", w, h, "ok"))
        pxga = [[(p[0], p[1]) for p in row] for row in px]
        name = "graya%d" % depth
        write_png(os.path.join(d, name + ".png"), w, h, 4, depth, pxga)
        save_rgba(os.path.join(d, name + ".rgba"),
                  [[(scale(p[0], depth),) * 3 + (scale(p[1], depth),) for p in row]
                   for row in pxga])
        lst.append((name + ".png", w, h, "ok"))
    for depth in (1, 2, 4, 8):
        n = 1 << depth
        plte = [((i * 53) & 255, (i * 101) & 255, (i * 197) & 255) for i in range(n)]
        alphas = bytes(((i * 77) & 255) for i in range(min(n, 3)))
        px = [[((x + y * 2) % n,) for x in range(w)] for y in range(h)]
        for interlace in (False, True):
            name = "pal%d%s" % (depth, "i" if interlace else "")
            write_png(os.path.join(d, name + ".png"), w, h, 3, depth, px, plte=plte, trns=alphas,
                      interlace=interlace)
            save_rgba(os.path.join(d, name + ".rgba"),
                      [[plte[p[0]] + (alphas[p[0]] if p[0] < len(alphas) else 255,)
                        for p in row] for row in px])
            lst.append((name + ".png", w, h, "ok"))
    # a 1x1 and a picture of one row, interlaced (empty passes)
    for (ww, hh) in ((1, 1), (9, 1), (1, 9)):
        px = [[((x * 40 + y * 20) & 255, 7, 200) for x in range(ww)] for y in range(hh)]
        name = "tiny%dx%d" % (ww, hh)
        write_png(os.path.join(d, name + ".png"), ww, hh, 2, 8, px, interlace=True)
        save_rgba(os.path.join(d, name + ".rgba"), [[p + (255,) for p in row] for row in px])
        lst.append((name + ".png", ww, hh, "ok"))


def bmp(path, w, h, bpp, rows, palette=None, compression=0, masks=None, v5=False,
        topdown=False):
    """rows: the bytes of each row from the top, unpadded"""
    stride = (w * bpp + 31) // 32 * 4
    body = bytearray()
    order = rows if topdown else list(reversed(rows))
    for r in order:
        body += r + bytes(stride - len(r))
    if v5:
        header = struct.pack("<IiiHHIIiiII", 124, w, -h if topdown else h, 1, bpp, compression,
                             len(body), 2835, 2835, 0, 0)
        header += struct.pack("<IIII", *masks) + b"BGRs" + bytes(36) + bytes(12) + bytes(16)
        extra = b""
    else:
        header = struct.pack("<IiiHHIIiiII", 40, w, -h if topdown else h, 1, bpp, compression,
                             len(body), 2835, 2835, len(palette) if palette else 0, 0)
        extra = struct.pack("<III", *masks[:3]) if masks else b""
    pal = b""
    if palette:
        for (r, g, b) in palette:
            pal += bytes((b, g, r, 0))
    offset = 14 + len(header) + len(extra) + len(pal)
    data = b"BM" + struct.pack("<IHHI", offset + len(body), 0, 0, offset) + header + extra + pal
    open(path, "wb").write(data + body)


def bmp_cases(d, lst):
    w, h = 13, 9
    for bpp in (1, 4, 8):
        n = 1 << bpp
        palette = [((i * 29) & 255, (i * 71) & 255, (i * 113) & 255) for i in range(n)]
        idx = [[(x * 3 + y) % n for x in range(w)] for y in range(h)]
        rows = [pack_samples(r, bpp) for r in idx]
        for topdown in (False, True):
            name = "bmp%d%s" % (bpp, "t" if topdown else "")
            bmp(os.path.join(d, name + ".bmp"), w, h, bpp, rows, palette=palette, topdown=topdown)
            save_rgba(os.path.join(d, name + ".rgba"),
                      [[palette[i] + (255,) for i in r] for r in idx])
            lst.append((name + ".bmp", w, h, "ok"))
    px = [[((x * 19) & 255, (y * 23) & 255, (x * y) & 255) for x in range(w)] for y in range(h)]
    rows = [bytearray(sum(((b, g, r) for (r, g, b) in row), ())) for row in px]
    bmp(os.path.join(d, "bmp24.bmp"), w, h, 24, rows)
    save_rgba(os.path.join(d, "bmp24.rgba"), [[p + (255,) for p in row] for row in px])
    lst.append(("bmp24.bmp", w, h, "ok"))
    rows = [bytearray(sum(((b, g, r, 0) for (r, g, b) in row), ())) for row in px]
    bmp(os.path.join(d, "bmp32.bmp"), w, h, 32, rows)
    save_rgba(os.path.join(d, "bmp32.rgba"), [[p + (255,) for p in row] for row in px])
    lst.append(("bmp32.bmp", w, h, "ok"))
    # 32 bits with alpha (a V5 header)
    pxa = [[p + (((p[0] ^ p[1]) & 255),) for p in row] for row in px]
    rows = [bytearray(sum(((b, g, r, a) for (r, g, b, a) in row), ())) for row in pxa]
    bmp(os.path.join(d, "bmp32a.bmp"), w, h, 32, rows, compression=3,
        masks=(0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000), v5=True, topdown=True)
    save_rgba(os.path.join(d, "bmp32a.rgba"), pxa)
    lst.append(("bmp32a.bmp", w, h, "ok"))
    # 16 bits: 555 and 565
    v = [[((x * 3) & 31, (y * 5) & 31, (x + y) & 31) for x in range(w)] for y in range(h)]
    rows = [bytearray(sum((tuple(struct.pack("<H", (r << 10) | (g << 5) | b)) for (r, g, b) in row),
                          ())) for row in v]
    bmp(os.path.join(d, "bmp555.bmp"), w, h, 16, rows)
    save_rgba(os.path.join(d, "bmp555.rgba"),
              [[(r * 255 // 31, g * 255 // 31, b * 255 // 31, 255) for (r, g, b) in row]
               for row in v])
    lst.append(("bmp555.bmp", w, h, "ok"))
    v6 = [[((x * 3) & 31, (y * 7) & 63, (x + y) & 31) for x in range(w)] for y in range(h)]
    rows = [bytearray(sum((tuple(struct.pack("<H", (r << 11) | (g << 5) | b)) for (r, g, b) in row),
                          ())) for row in v6]
    bmp(os.path.join(d, "bmp565.bmp"), w, h, 16, rows, compression=3,
        masks=(0xF800, 0x07E0, 0x001F))
    save_rgba(os.path.join(d, "bmp565.rgba"),
              [[(r * 255 // 31, g * 255 // 63, b * 255 // 31, 255) for (r, g, b) in row]
               for row in v6])
    lst.append(("bmp565.bmp", w, h, "ok"))
    # RLE8: not read
    bmp(os.path.join(d, "bmprle.bmp"), 4, 1, 8, [bytearray(b"\x04\x01\x00\x01")],
        palette=[(0, 0, 0), (255, 255, 255)], compression=1)
    lst.append(("bmprle.bmp", 4, 1, "unsupported"))


def main():
    d = sys.argv[1]
    os.makedirs(d, exist_ok=True)
    lst = []
    png_cases(d, lst)
    bmp_cases(d, lst)
    # a large picture of one color with a gradient band, for the scaler
    w, h = 1000, 700
    px = [[(200, 100, 50) if y < 600 else (0, 0, x * 255 // (w - 1)) for x in range(w)]
          for y in range(h)]
    write_png(os.path.join(d, "big.png"), w, h, 2, 8, px)
    with open(os.path.join(d, "list.txt"), "w") as f:
        for name, w, h, expect in lst:
            f.write("%s %d %d %s\n" % (name, w, h, expect))


if __name__ == "__main__":
    main()
