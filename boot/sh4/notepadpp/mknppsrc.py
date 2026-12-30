#!/usr/bin/env python3
#
# PROJECT:     ReactOS SH-4 port (Dreamcast)
# PURPOSE:     List the sources of notepad++.exe from its Visual Studio project
#
# Usage: mknppsrc.py <notepadPlus.vcproj>
#
# Prints the C++ files and the resource scripts of the project, one per
# line as "cpp <path>" or "rc <path>", then the include directories of its
# Unicode Release configuration as "inc <path>", paths relative to the
# project's folder with forward slashes. The project names some files in
# another case than the release has them (Misc for MISC): each path is
# matched against the files on disk, case ignored; an include directory
# that is not there (Win32Explr) is left out.
#
import os
import re
import sys


def resolve(base, rel, missing_ok=False):
    """The path of rel under base as it is on disk, case ignored."""
    path = base
    out = []
    for part in rel.split('/'):
        if part in ('', '.'):
            continue
        if part == '..':
            path = os.path.dirname(path)
            out.append(part)
            continue
        names = os.listdir(path)
        if part not in names:
            low = [n for n in names if n.lower() == part.lower()]
            if len(low) != 1:
                if missing_ok:
                    return None
                sys.exit('mknppsrc.py: %s not found under %s' % (part, path))
            part = low[0]
        path = os.path.join(path, part)
        out.append(part)
    return '/'.join(out)


def main():
    if len(sys.argv) != 2:
        sys.exit('usage: mknppsrc.py <vcproj>')
    project = sys.argv[1]
    base = os.path.dirname(os.path.abspath(project))
    with open(project, 'rb') as f:
        text = f.read().decode('latin-1')
    seen = set()
    for rel in re.findall(r'RelativePath="([^"]+)"', text):
        rel = rel.replace('\\', '/')
        ext = os.path.splitext(rel)[1].lower()
        if ext not in ('.cpp', '.rc'):
            continue
        path = resolve(base, rel)
        if path.lower() in seen:
            continue
        seen.add(path.lower())
        print('%s %s' % (ext[1:], path))
    config = text.find('Name="Unicode Release|Win32"')
    if config < 0:
        sys.exit('mknppsrc.py: no Unicode Release configuration')
    dirs = re.search(r'AdditionalIncludeDirectories="([^"]+)"', text[config:])
    for rel in dirs.group(1).split(';'):
        path = resolve(base, rel.replace('\\', '/'), True)
        if path is not None:
            print('inc %s' % path)


if __name__ == '__main__':
    main()
