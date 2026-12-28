#!/usr/bin/env python3
#
# PROJECT:     ReactOS SH-4 port (Dreamcast)
# PURPOSE:     List the C sources of a NetSurf library from its makefiles
#
# Usage: nssources.py <library directory> <output list> [extra list]
#
# The NetSurf libraries name their sources in DIR_SOURCES of each
# src/**/Makefile (buildsystem Makefile.subdir); this prints them, one
# path relative to the library per line. $(...) references are dropped;
# the extra list (generated sources, relative to a directory given as
# "dir:file") is appended.
#
import os
import re
import sys

def sources(libdir, top='src'):
    result = []
    for root, dirs, files in os.walk(os.path.join(libdir, top)):
        dirs.sort()
        if 'Makefile' not in files:
            continue
        with open(os.path.join(root, 'Makefile')) as f:
            text = f.read().replace('\\\n', ' ')
        rel = os.path.relpath(root, libdir)
        for m in re.finditer(r'^\s*DIR_SOURCES\s*[:+]?=(.*)$', text, re.M):
            for word in m.group(1).split():
                if word.startswith('$(') or not word.endswith('.c'):
                    continue
                path = os.path.join(rel, word)
                if path not in result:
                    result.append(path)
    return result

def main():
    libdir, output = sys.argv[1], sys.argv[2]
    files = sources(libdir)
    if len(sys.argv) > 3:
        subdir, listfile = sys.argv[3].split(':', 1)
        with open(listfile) as f:
            files += [os.path.join(subdir, l.strip()) for l in f if l.strip()]
    missing = [p for p in files if not os.path.exists(os.path.join(libdir, p))]
    if missing:
        sys.exit('missing sources: ' + ' '.join(missing))
    with open(output, 'w') as f:
        f.write('\n'.join(files) + '\n')

if __name__ == '__main__':
    main()
