#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Checks that the user-mode DLLs of the SH-4 build do not overlap: a DLL
# that outgrew its slot of boot/sh4/pe/bases.cmake would be relocated by
# the loader in each process (its pages private, no longer shared).
#
#   python3 checkbases.py <System32 folder of the build output>
#
import glob
import os
import struct
import sys


def image(path):
    with open(path, 'rb') as f:
        data = f.read(4096)
    if data[:2] != b'MZ':
        return None
    pe = struct.unpack_from('<I', data, 0x3c)[0]
    if data[pe:pe + 4] != b'PE\0\0':
        return None
    characteristics = struct.unpack_from('<H', data, pe + 22)[0]
    if not characteristics & 0x2000:    # IMAGE_FILE_DLL
        return None
    base = struct.unpack_from('<I', data, pe + 24 + 28)[0]
    size = struct.unpack_from('<I', data, pe + 24 + 56)[0]
    return base, size


def main():
    images = []
    for path in glob.glob(os.path.join(sys.argv[1], '*')):
        if os.path.splitext(path)[1].lower() not in ('.dll', '.drv', '.cpl'):
            continue
        found = image(path)
        if found and found[0] >= 0x10000000:    # user mode, not drivers
            images.append((found[0], found[1], os.path.basename(path)))
    images.sort()
    overlaps = 0
    for (base, size, name), (next_base, _, next_name) in zip(images, images[1:]):
        if base + size > next_base:
            print('%s (%08x-%08x) overlaps %s (%08x)' % (name, base, base + size, next_name, next_base))
            overlaps += 1
    print('%d DLLs, %d overlaps' % (len(images), overlaps))
    return 1 if overlaps else 0


if __name__ == '__main__':
    sys.exit(main())
