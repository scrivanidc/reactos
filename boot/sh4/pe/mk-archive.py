#!/usr/bin/env python3
#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Archive the library objects of a PE module, selectany-style
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# mk-archive.py --nm <sh-elf-nm> --objcopy <sh-elf-objcopy> --ar <ar>
#               --workdir <dir> --output <lib.a> <objects...>
#
# The GUIDs are __declspec(selectany) data: the same GUID may be defined by
# several objects of a library (sdk/lib/uuid: the widl _i.c files, and
# otherguids.c or shguids.c, which include the headers with INITGUID), and
# the linker keeps one of them. ELF GCC makes selectany weak, which the PE
# linker does not take out of an archive, so the SH-4 port defines them
# strongly (guiddef.h), and two archive members defining the same GUID
# would collide. Here the first object defining a read-only symbol keeps
# it; in the others, copied to the work directory, it becomes local.
#
# ar keeps one member per file name ("ar r" replaces a member of the same
# name): an object whose name an earlier one has (PuTTY's config.c and
# windows/config.c) goes in as a copy with a name of its own.
#

import argparse
import os
import subprocess
import sys


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--nm", required=True)
    parser.add_argument("--objcopy", required=True)
    parser.add_argument("--ar", required=True)
    parser.add_argument("--workdir", required=True)
    parser.add_argument("--output", required=True)
    parser.add_argument("--module", action="append", default=[],
                        help="an object linked whole: its definitions come first")
    parser.add_argument("objects", nargs="*")
    args = parser.parse_args()

    # Read-only global definitions of each object
    owner = {}
    localize = {}
    for obj in args.module + args.objects:
        out = subprocess.run([args.nm, "-P", "--defined-only", obj], check=True,
                             capture_output=True, text=True).stdout
        for line in out.splitlines():
            fields = line.split()
            if len(fields) < 2 or fields[1] != "R":
                continue
            name = fields[0]
            if name not in owner:
                owner[name] = obj
            elif owner[name] != obj and obj not in args.module:
                localize.setdefault(obj, []).append(name)

    os.makedirs(args.workdir, exist_ok=True)
    members = []
    basenames = set()
    for index, obj in enumerate(args.objects):
        names = localize.get(obj)
        basename = os.path.basename(obj)
        if not names and basename not in basenames:
            basenames.add(basename)
            members.append(obj)
            continue
        copy = os.path.join(args.workdir, "%d_%s" % (index, basename))
        basenames.add(os.path.basename(copy))
        command = [args.objcopy]
        for name in names or []:
            command += ["--localize-symbol", name]
        subprocess.run(command + [obj, copy], check=True)
        members.append(copy)

    if os.path.exists(args.output):
        os.remove(args.output)
    subprocess.run([args.ar, "rcs", args.output] + members, check=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
