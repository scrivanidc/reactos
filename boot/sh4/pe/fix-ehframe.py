#!/usr/bin/env python3
#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Absolute pointers in the unwind tables of ELF objects
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# The PE linker (sh-pe-ld) leaves the R_SH_REL32 relocations of ELF input
# at 0: the pc-relative pointers of .eh_frame, which the assembler writes
# for the CFI directives of GCC (the "R" encoding 0x1b of each CIE: an
# FDE's first address), would all point at themselves, and the unwinder
# would find no function. The modules built with C++ exceptions compile
# with -fno-dwarf2-cfi-asm, which writes absolute pointers (R_SH_DIR32,
# with base relocations); the objects of the toolchain (libsupc++, the
# unwinder of libgcc) come built, so this rewrites them, in place and at
# the same sizes: each CIE's pointer encodings (R, P, L) lose the
# pc-relative bit, and the R_SH_REL32 relocations of .eh_frame become
# R_SH_DIR32. Every changed pointer must have its relocation.
#
# Usage: fix-ehframe.py <archive or object>...
#

import struct
import sys

R_SH_DIR32 = 1
R_SH_REL32 = 2
SHT_RELA = 4
DW_EH_PE_omit = 0xFF
DW_EH_PE_pcrel = 0x10


def uleb(data, pos):
    value = shift = 0
    while True:
        byte = data[pos]
        pos += 1
        value |= (byte & 0x7F) << shift
        shift += 7
        if byte < 0x80:
            return value, pos


def pointer_size(encoding):
    form = encoding & 0x0F
    if form in (0x00, 0x03, 0x0B):
        return 4
    if form in (0x02, 0x0A):
        return 2
    if form in (0x04, 0x0C):
        return 8
    raise ValueError("pointer encoding 0x%02x" % encoding)


def fix_object(obj, name):
    """Rewrite one ELF object (a bytearray); return the pointers changed"""
    if obj[:4] != b"\x7fELF":
        return 0
    if obj[4] != 1 or obj[5] != 1:
        sys.exit("fix-ehframe: %s: not a 32-bit little-endian ELF object" % name)
    shoff = struct.unpack_from("<I", obj, 0x20)[0]
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", obj, 0x2E)
    sections = []
    for index in range(shnum):
        sections.append(struct.unpack_from("<10I", obj, shoff + index * shentsize))
    strtab = sections[shstrndx][4]

    def section_name(header):
        start = strtab + header[0]
        return bytes(obj[start:obj.index(b"\0", start)]).decode()

    eh_index = None
    for index, header in enumerate(sections):
        if section_name(header) == ".eh_frame":
            eh_index = index
    if eh_index is None:
        return 0
    eh_offset, eh_size = sections[eh_index][4], sections[eh_index][5]

    # The CIEs: the pc-relative encodings lose the bit, and the fields
    # written with them are listed (FDE first addresses, personality,
    # LSDA pointers), as offsets in .eh_frame
    changed = set()
    cies = {}
    pos = 0
    while pos < eh_size:
        length = struct.unpack_from("<I", obj, eh_offset + pos)[0]
        if length == 0:
            break
        if length == 0xFFFFFFFF:
            sys.exit("fix-ehframe: %s: 64-bit .eh_frame entry" % name)
        entry = pos
        body = pos + 4
        cie_id = struct.unpack_from("<I", obj, eh_offset + body)[0]
        if cie_id == 0:
            p = eh_offset + body + 4
            version = obj[p]
            p += 1
            end = obj.index(b"\0", p)
            augmentation = bytes(obj[p:end]).decode()
            p = end + 1
            _, p = uleb(obj, p)                 # code alignment
            _, p = uleb(obj, p)                 # data alignment (sleb, same length)
            if version == 1:
                p += 1
            else:
                _, p = uleb(obj, p)
            fde_encoding = 0x00
            lsda_encoding = DW_EH_PE_omit
            if augmentation.startswith("z"):
                _, p = uleb(obj, p)
                for letter in augmentation[1:]:
                    if letter in "PLR":
                        encoding = obj[p]
                        if encoding != DW_EH_PE_omit and (encoding & 0x70) == DW_EH_PE_pcrel:
                            encoding &= ~0x70
                            obj[p] = encoding
                            pcrel = True
                        else:
                            pcrel = False
                        p += 1
                        if letter == "P":
                            if pcrel:
                                changed.add(p - eh_offset)
                            p += pointer_size(encoding)
                        elif letter == "L":
                            lsda_encoding = encoding | (DW_EH_PE_pcrel if pcrel else 0)
                        else:
                            fde_encoding = encoding | (DW_EH_PE_pcrel if pcrel else 0)
                    elif letter not in "SB":
                        sys.exit("fix-ehframe: %s: augmentation %r" % (name, augmentation))
            cies[entry] = (augmentation, fde_encoding, lsda_encoding)
        else:
            cie = body - cie_id
            if cie not in cies:
                sys.exit("fix-ehframe: %s: FDE at 0x%x without its CIE" % (name, entry))
            augmentation, fde_encoding, lsda_encoding = cies[cie]
            p = body + 4
            if (fde_encoding & 0x70) == DW_EH_PE_pcrel:
                changed.add(p)
            size = pointer_size(fde_encoding & ~0x70)
            p += 2 * size
            if augmentation.startswith("z"):
                _, q = uleb(obj, eh_offset + p)
                p = q - eh_offset
                if "L" in augmentation and lsda_encoding != DW_EH_PE_omit \
                        and (lsda_encoding & 0x70) == DW_EH_PE_pcrel:
                    changed.add(p)
        pos += 4 + length

    # The relocations of those fields
    relocated = set()
    for header in sections:
        if header[1] != SHT_RELA or header[7] != eh_index:
            continue
        offset, size = header[4], header[5]
        for r in range(offset, offset + size, 12):
            r_offset, r_info = struct.unpack_from("<II", obj, r)
            if (r_info & 0xFF) == R_SH_REL32:
                if r_offset not in changed:
                    sys.exit("fix-ehframe: %s: R_SH_REL32 at .eh_frame+0x%x is no pointer"
                             " of a pc-relative encoding" % (name, r_offset))
                struct.pack_into("<I", obj, r + 4, (r_info & ~0xFF) | R_SH_DIR32)
                relocated.add(r_offset)
    missing = changed - relocated
    if missing:
        sys.exit("fix-ehframe: %s: pc-relative pointers without a relocation at %s"
                 % (name, ", ".join(hex(m) for m in sorted(missing))))
    return len(changed)


def fix_file(path):
    data = bytearray(open(path, "rb").read())
    total = 0
    if data[:8] == b"!<arch>\n":
        pos = 8
        long_names = b""
        while pos + 60 <= len(data):
            header = data[pos:pos + 60]
            member = header[:16].decode().strip()
            size = int(header[48:58].decode().strip())
            start = pos + 60
            if member == "//":
                long_names = bytes(data[start:start + size])
            elif member != "/":
                if member.startswith("/") and long_names:
                    index = int(member[1:])
                    member = long_names[index:long_names.index(b"/\n", index)].decode()
                obj = data[start:start + size]
                total += fix_object(obj, "%s(%s)" % (path, member.rstrip("/")))
                data[start:start + size] = obj
            pos = start + size + (size & 1)
    else:
        total = fix_object(data, path)
    open(path, "wb").write(data)
    return total


def main():
    for path in sys.argv[1:]:
        print("fix-ehframe: %s: %d pointers made absolute" % (path, fix_file(path)))


if __name__ == "__main__":
    main()
