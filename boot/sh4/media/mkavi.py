#!/usr/bin/env python3
#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Make the test video of the media player (dctest.avi)
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# A short AVI with what mciavi32 plays on the Dreamcast: 160x120 8-bit
# Microsoft RLE video (decoded by msrle32.dll) at 15 frames per second,
# moving color bars over a band that changes color each second, and
# 11025 Hz 8-bit mono PCM audio: a beep at the start of each second, its
# pitch rising, so that picture and sound can be seen to keep together.
# The file is written only when its content changes.
#
# Usage: mkavi.py <output.avi>
#

import math
import os
import struct
import sys

WIDTH, HEIGHT = 160, 120
FPS = 15
SECONDS = 4
FRAMES = FPS * SECONDS
RATE = 11025
SAMPLES_PER_FRAME = RATE // FPS

PALETTE = [
    (0, 0, 0), (255, 255, 255), (255, 255, 0), (0, 255, 255),
    (0, 255, 0), (255, 0, 255), (255, 0, 0), (0, 0, 255),
    (64, 64, 64), (128, 0, 0), (0, 128, 0), (0, 0, 128),
]


def chunk(fourcc, data):
    pad = b'\0' if len(data) & 1 else b''
    return fourcc + struct.pack('<I', len(data)) + data + pad


def riff_list(kind, fourcc, data):
    return kind + struct.pack('<I', len(data) + 4) + fourcc + data


def pixel(x, y, frame):
    if y < HEIGHT // 3:
        # Bottom band (DIB rows go up): one color per second
        return 8 + (frame // FPS) % 4
    return 1 + ((x + frame * 4) // 20) % 7


def rle8_row(row):
    out = bytearray()
    x = 0
    while x < len(row):
        value = row[x]
        run = 1
        while x + run < len(row) and row[x + run] == value and run < 255:
            run += 1
        out += bytes((run, value))
        x += run
    return out


def rle8_frame(frame):
    out = bytearray()
    for y in range(HEIGHT):
        out += rle8_row([pixel(x, y, frame) for x in range(WIDTH)])
        out += b'\0\0'          # end of line
    out[-2:] = b'\0\1'          # end of bitmap
    return bytes(out)


def audio(frame):
    samples = bytearray()
    second = frame // FPS
    frequency = 440 * (2 ** (second / 4))
    for index in range(SAMPLES_PER_FRAME):
        t = (frame % FPS) * SAMPLES_PER_FRAME + index
        if t < RATE // 5:       # 200 ms beep
            value = 128 + int(80 * math.sin(2 * math.pi * frequency * t / RATE))
        else:
            value = 128
        samples.append(value)
    return bytes(samples)


def build():
    videos = [rle8_frame(f) for f in range(FRAMES)]
    sounds = [audio(f) for f in range(FRAMES)]
    max_video = max(len(v) for v in videos)

    avih = struct.pack('<14I', 1000000 // FPS, (max_video + SAMPLES_PER_FRAME) * FPS, 0,
                       0x10 | 0x100, FRAMES, 0, 2, max_video + SAMPLES_PER_FRAME,
                       WIDTH, HEIGHT, 0, 0, 0, 0)
    vstrh = struct.pack('<4s4sIHHIIIIIIiI4h', b'vids', b'mrle', 0, 0, 0, 0, 1, FPS, 0,
                        FRAMES, max_video, -1, 0, 0, 0, WIDTH, HEIGHT)
    palette = b''.join(struct.pack('<4B', b, g, r, 0) for (r, g, b) in
                       PALETTE + [(0, 0, 0)] * (256 - len(PALETTE)))
    vstrf = struct.pack('<IiiHHIIiiII', 40, WIDTH, HEIGHT, 1, 8, 1, max_video, 0, 0,
                        256, 0) + palette
    astrh = struct.pack('<4s4sIHHIIIIIIiI4h', b'auds', b'\0\0\0\0', 0, 0, 0, 0, 1, RATE, 0,
                        FRAMES * SAMPLES_PER_FRAME, SAMPLES_PER_FRAME, -1, 1, 0, 0, 0, 0)
    astrf = struct.pack('<HHIIHHH', 1, 1, RATE, RATE, 1, 8, 0)

    hdrl = riff_list(b'LIST', b'hdrl',
                     chunk(b'avih', avih) +
                     riff_list(b'LIST', b'strl', chunk(b'strh', vstrh) + chunk(b'strf', vstrf)) +
                     riff_list(b'LIST', b'strl', chunk(b'strh', astrh) + chunk(b'strf', astrf)))

    movi = bytearray()
    index = bytearray()
    for f in range(FRAMES):
        for fourcc, data in ((b'01wb', sounds[f]), (b'00dc', videos[f])):
            # Offsets from the 'movi' fourcc
            index += struct.pack('<4sIII', fourcc, 0x10, 4 + len(movi), len(data))
            movi += chunk(fourcc, data)
    body = hdrl + riff_list(b'LIST', b'movi', bytes(movi)) + chunk(b'idx1', bytes(index))
    return riff_list(b'RIFF', b'AVI ', body)


def main():
    data = build()
    path = sys.argv[1]
    try:
        with open(path, 'rb') as old:
            if old.read() == data:
                return
    except OSError:
        pass
    os.makedirs(os.path.dirname(path) or '.', exist_ok=True)
    with open(path, 'wb') as out:
        out.write(data)


if __name__ == '__main__':
    main()
