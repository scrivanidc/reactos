#!/usr/bin/env python3
#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     List the sources of a 7-Zip bundle from its nmake makefile
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# 7-Zip builds each program from an nmake makefile (CPP/7zip/Bundles/*):
# groups of objects ($O\Name.obj) and one inference rule per group that
# names the directory of its sources ($(GROUP): ../../Dir/$(*B).cpp).
# This reads such a makefile with its !include files, keeps the branches
# of !IF/!IFDEF/!IFNDEF as a desktop build for no particular CPU takes
# them (UNDER_CE undefined, CPU empty), and prints the source paths, one
# per line, relative to the makefile's directory. The objects that come
# from assembler (ASM_OBJS) are taken from C/ instead, where 7-Zip keeps
# their portable C versions (AesOpt.c, 7zCrcOpt.c).
#
# Usage: mk7zsrc.py <makefile> [NAME=value ...]
#
import os
import re
import sys


def expand(text, macros):
    return re.sub(r'\$\((\w+)\)', lambda m: macros.get(m.group(1), ''), text)


def condition(expr, macros):
    expr = expand(expr, macros)
    expr = re.sub(r'"([^"]*)"', lambda m: repr(m.group(1)), expr)
    expr = expr.replace('&&', ' and ').replace('||', ' or ')
    return bool(eval(expr, {}, {}))


def read(path, macros, lines):
    with open(path, encoding='latin-1') as f:
        raw = f.read().replace('\r', '')

    # The directives apply to physical lines: a continued line goes on
    # past them (Crc.mak), so the lines are joined afterwards
    stack = []
    for line in raw.split('\n'):
        s = line.strip()
        active = all(stack)
        m = re.match(r'!(IFDEF|IFNDEF|IF|ELSEIF|ELSE|ENDIF|INCLUDE)\b\s*(.*)', s, re.I)
        if m:
            what, arg = m.group(1).upper(), m.group(2).strip()
            if what == 'IFDEF':
                stack.append(arg in macros)
            elif what == 'IFNDEF':
                stack.append(arg not in macros)
            elif what == 'IF':
                stack.append(condition(arg, macros))
            elif what == 'ELSEIF':
                stack[-1] = (not stack[-1]) and condition(arg, macros)
            elif what == 'ELSE':
                stack[-1] = not stack[-1]
            elif what == 'ENDIF':
                stack.pop()
            elif what == 'INCLUDE' and active:
                name = arg.strip('"')
                read(os.path.join(os.path.dirname(path), name), macros, lines)
            continue
        if active:
            # A plain macro (NAME = value on one line) for the conditions
            # that follow
            m = re.match(r'^(\w+)\s*=\s*([^\\]*)$', line)
            if m and not m.group(1).endswith('OBJS'):
                macros[m.group(1)] = expand(m.group(2).strip(), macros)
            lines.append(line)


def join(physical):
    joined = []
    current = ''
    for line in physical:
        if line.rstrip().endswith('\\'):
            current += line.rstrip()[:-1] + ' '
            continue
        joined.append(current + line)
        current = ''
    if current:
        joined.append(current)
    return joined


def main():
    makefile = sys.argv[1]
    macros = {'O': 'O'}
    for arg in sys.argv[2:]:
        name, _, value = arg.partition('=')
        macros[name] = value
    physical = []
    read(makefile, macros, physical)
    lines = join(physical)

    groups = {}
    rules = {}
    order = []
    for line in lines:
        m = re.match(r'^(\w+)\s*=\s*(.*)$', line)
        if m:
            name, value = m.group(1), m.group(2)
            if name == 'OBJS':
                order = re.findall(r'\$\((\w+)\)', value)
                continue
            earlier = ' '.join('$O\\%s.obj' % o for o in groups.get(name, []))
            value = re.sub(r'\$\(' + name + r'\)', lambda _m: earlier, value)
            objs = re.findall(r'\$O\\(\w+)\.obj', value)
            if objs or name.endswith('_OBJS'):
                groups[name] = objs
            else:
                macros[name] = expand(value, macros)
            continue
        m = re.match(r'^\$\((\w+)\)\s*:\s*(\S+)/\$\(\*B\)\.(\w+)', line)
        if m:
            rules[m.group(1)] = (m.group(2), m.group(3))

    seen = set()
    for group in order:
        if group in seen or group not in groups:
            continue
        seen.add(group)
        if group == 'ASM_OBJS':
            for obj in groups[group]:
                print('../../../../C/%s.c' % obj)
            continue
        if group not in rules:
            sys.exit('mk7zsrc: no rule for %s' % group)
        directory, ext = rules[group]
        for obj in groups[group]:
            print('%s/%s.%s' % (directory, obj, ext))


if __name__ == '__main__':
    main()
