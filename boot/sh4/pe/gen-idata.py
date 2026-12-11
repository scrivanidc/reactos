#!/usr/bin/env python3
#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Generate the PE import directory of a module
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# gen-idata.py --nm <sh-elf-nm> --dll <name.dll> --def <name_implib.def>
#              [--dll <name.dll> --def <name_implib.def>...]
#              [--delay-dll <name.dll> --delay-def <name_implib.def>...]
#              --output <imports.S> [--terminator] <objects and archives...>
#
# The sh-pe ld has no DLL support for SH (no import libraries), so the
# import directory is written here as assembly for sh-pe-as, which emits
# .rva relocations (sdk/tools/sh4/binutils-sh-rva.patch): .idata$2
# descriptors, .idata$4 lookup tables, .idata$5 address tables (IAT),
# .idata$6 hints and names, .idata$7 DLL names. ld sorts the .idata$N
# sections and fills the import and IAT data directories.
#
# All the descriptors of a module must come from one file: sh-pe-as pads
# every section to 16 bytes, so the 20-byte descriptors of separate files
# would be separated by zeros, which end the directory.
#
# The .def is the import library one (spec2def --implib): "Name[=Symbol]"
# exports Name; "Symbol==Name" (-impsym) imports Name as Symbol; DATA
# marks variables. Only what the module references is imported: the
# symbols its objects leave undefined (and do not define elsewhere), from
# the first DLL (in command line order) that exports them.
# sh-elf-gcc ignores dllimport, so a function F is called as _F: each one
# gets a thunk _F jumping through its IAT slot __imp_F. Data imports are
# referenced through __imp_F directly (the SDK headers' import macros).
#
# --terminator ends the directory with the null descriptor (once per
# module, so the module's only gen-idata.py output must have it).
#
# --delay-dll/--delay-def: DLLs loaded on the first call to one of their
# functions, as with link.exe /DELAYLOAD. Their delay import descriptors
# (.didat$2, attributes 1: RVAs), name tables (.didat$4), names (.didat$6,
# .didat$7) and IAT (.didat$5, writable) have the layout delayimp.c
# (__delayLoadHelper2) reads. Each IAT slot starts out pointing to a stub
# that calls __delayLoadHelper2, which loads the DLL, stores the
# function's address in the slot and returns it; the stub then jumps
# there with the caller's arguments. The stub keeps what the SH-4 calling
# convention passes in registers: r4-r7, fr4-fr11 and r2 (the address of
# a returned structure). Only functions are delay-loaded, and the normal
# DLLs take a symbol first.
#
# --exports <module.def> adds the targets of the module's own export
# aliases ("Name=Target", gdi32 exports EngUnicodeToMultiByteN as ntdll's
# RtlUnicodeToMultiByteN): the export directory refers to them, so a
# target the module does not define is imported.
#

import argparse
import re
import subprocess
import sys


def read_exports(def_path):
    """Importable symbol -> (exported name, is data)"""
    symbols = {}
    with open(def_path) as f:
        for line in f:
            # spec2def indents the entries; sdk/lib/crt/moldname-msvcrt.def
            # (OLDNAMES) does not
            if re.match(r"^\s*(LIBRARY|EXPORTS|;)", line):
                continue
            m = re.match(r"^\s*([A-Za-z0-9_@?$]+)(==?)?([A-Za-z0-9_@?$.]+)?( @[0-9]+)?"
                         r"( NONAME)?( DATA)?( PRIVATE)?\s*$", line)
            if not m:
                continue
            name, alias, target, data = m.group(1), m.group(2), m.group(3), bool(m.group(6))
            if alias == "==":
                symbols[name] = (target, data)      # import alias
            else:
                symbols.setdefault(name, (name, data))
    return symbols


def read_symbols(nm, files):
    defined, undefined = set(), set()
    output = subprocess.run([nm, "-P"] + files, check=True,
                            capture_output=True, text=True).stdout
    for line in output.splitlines():
        parts = line.split()
        # "name type [value size]", archive members as "lib.a[member.o]:"
        if len(parts) < 2 or parts[0].endswith(":"):
            continue
        name, kind = parts[0], parts[1]
        if kind == "U":
            undefined.add(name)
        elif kind not in ("w", "v"):
            defined.add(name)
    return defined, undefined - defined


def thunks(out, functions):
    """_F: jump through the IAT slot __imp_F"""
    out.append("    .text")
    for symbol in functions:
        out.append("    .global _%s" % symbol)
        out.append("    .balign 4")
        out.append("_%s:" % symbol)
        out.append("    mov.l   Lthunk_%s, r0" % symbol)
        out.append("    mov.l   @r0, r0")
        out.append("    jmp     @r0")
        out.append("    nop")
        out.append("Lthunk_%s:" % symbol)
        out.append("    .long   __imp_%s" % symbol)
    out.append("")


def imports(out, dlls, terminator):
    """The import directory"""
    # The descriptors, back to back
    out.append('    .section .idata$2, "dr"')
    out.append("    .balign 4")
    for dll, tag, _, _, _ in dlls:
        out.append("    .rva    Lilt_%s" % tag)
        out.append("    .long   0, 0")
        out.append("    .rva    Lname_%s" % tag)
        out.append("    .rva    Liat_%s" % tag)
    if terminator:
        out.append("    .long   0, 0, 0, 0, 0")
    out.append("")

    for dll, tag, symbols, functions, data_imports in dlls:
        names = functions + data_imports

        out.append('    .section .idata$4, "dr"')
        out.append("    .balign 4")
        out.append("Lilt_%s:" % tag)
        for i in range(len(names)):
            out.append("    .rva    Lhint_%s_%d" % (tag, i))
        out.append("    .long   0\n")

        out.append('    .section .idata$5, "dr"')
        out.append("    .balign 4")
        out.append("Liat_%s:" % tag)
        for i, symbol in enumerate(names):
            # __imp_F for the thunks, ___imp_F for C (sh-elf GCC prefixes
            # an underscore to C names)
            out.append("    .global __imp_%s" % symbol)
            out.append("__imp_%s:" % symbol)
            if symbol in data_imports:
                out.append("    .global ___imp_%s" % symbol)
                out.append("___imp_%s:" % symbol)
            out.append("    .rva    Lhint_%s_%d" % (tag, i))
        out.append("    .long   0\n")

        out.append('    .section .idata$6, "dr"')
        for i, symbol in enumerate(names):
            out.append("    .balign 2")
            out.append("Lhint_%s_%d:" % (tag, i))
            out.append("    .short  0")
            out.append('    .asciz  "%s"' % symbols[symbol][0])
        out.append("")

        out.append('    .section .idata$7, "dr"')
        out.append("Lname_%s:" % tag)
        out.append('    .asciz  "%s"\n' % dll)

        if functions:
            thunks(out, functions)


def delay_imports(out, dlls):
    """The delay import descriptors, their tables and the loading stubs"""
    # ImgDelayDescr: grAttrs, rvaDLLName, rvaHmod, rvaIAT, rvaINT,
    # rvaBoundIAT, rvaUnloadIAT, dwTimeStamp
    out.append('    .section .didat$2, "dr"')
    out.append("    .balign 4")
    for dll, tag, _, _ in dlls:
        out.append("Ldesc_%s:" % tag)
        out.append("    .long   1")
        out.append("    .rva    Ldname_%s" % tag)
        out.append("    .rva    Lhmod_%s" % tag)
        out.append("    .rva    Ldiat_%s" % tag)
        out.append("    .rva    Ldint_%s" % tag)
        out.append("    .long   0, 0, 0")
    out.append("    .long   0, 0, 0, 0, 0, 0, 0, 0\n")

    for dll, tag, symbols, functions in dlls:
        out.append('    .section .didat$4, "dr"')
        out.append("    .balign 4")
        out.append("Ldint_%s:" % tag)
        for i in range(len(functions)):
            out.append("    .rva    Ldhint_%s_%d" % (tag, i))
        out.append("    .long   0\n")

        out.append('    .section .didat$5, "dw"')
        out.append("    .balign 4")
        out.append("Ldiat_%s:" % tag)
        for symbol in functions:
            out.append("    .global __imp_%s" % symbol)
            out.append("__imp_%s:" % symbol)
            out.append("    .long   Lload_%s" % symbol)
        out.append("    .long   0\n")

        out.append('    .section .didat$6, "dr"')
        for i, symbol in enumerate(functions):
            out.append("    .balign 2")
            out.append("Ldhint_%s_%d:" % (tag, i))
            out.append("    .short  0")
            out.append('    .asciz  "%s"' % symbols[symbol][0])
        out.append("")

        out.append('    .section .didat$7, "dr"')
        out.append("Ldname_%s:" % tag)
        out.append('    .asciz  "%s"\n' % dll)

        # The module handle, written by __delayLoadHelper2
        out.append("    .data")
        out.append("    .balign 4")
        out.append("Lhmod_%s:" % tag)
        out.append("    .long   0\n")

        thunks(out, functions)

        # First call: r0 = the IAT slot, then the common part (a jump: a
        # DLL with many functions puts it out of reach of bra)
        for symbol in functions:
            out.append("    .balign 4")
            out.append("Lload_%s:" % symbol)
            out.append("    mov.l   Lslot_%s, r0" % symbol)
            out.append("    mov.l   Lmergeaddr_%s, r1" % symbol)
            out.append("    jmp     @r1")
            out.append("    nop")
            out.append("Lslot_%s:" % symbol)
            out.append("    .long   __imp_%s" % symbol)
            out.append("Lmergeaddr_%s:" % symbol)
            out.append("    .long   Lmerge_%s" % tag)

        # __delayLoadHelper2(descriptor, slot), the arguments kept around it
        out.append("    .balign 4")
        out.append("Lmerge_%s:" % tag)
        out.append("    sts.l   pr, @-r15")
        for reg in ("r2", "r4", "r5", "r6", "r7"):
            out.append("    mov.l   %s, @-r15" % reg)
        for reg in range(4, 12):
            out.append("    fmov.s  fr%d, @-r15" % reg)
        out.append("    mov     r0, r5")
        out.append("    mov.l   Ldescaddr_%s, r4" % tag)
        out.append("    mov.l   Lhelper_%s, r1" % tag)
        out.append("    jsr     @r1")
        out.append("    nop")
        for reg in range(11, 3, -1):
            out.append("    fmov.s  @r15+, fr%d" % reg)
        for reg in ("r7", "r6", "r5", "r4", "r2"):
            out.append("    mov.l   @r15+, %s" % reg)
        out.append("    lds.l   @r15+, pr")
        out.append("    jmp     @r0")
        out.append("    nop")
        out.append("    .balign 4")
        out.append("Ldescaddr_%s:" % tag)
        out.append("    .long   Ldesc_%s" % tag)
        out.append("Lhelper_%s:" % tag)
        out.append("    .long   ___delayLoadHelper2")
        out.append("")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--nm", required=True)
    parser.add_argument("--dll", action="append", default=[])
    parser.add_argument("--def", dest="def_files", action="append", default=[])
    parser.add_argument("--delay-dll", dest="delay_dll", action="append", default=[])
    parser.add_argument("--delay-def", dest="delay_def_files", action="append", default=[])
    parser.add_argument("--output", required=True)
    parser.add_argument("--terminator", action="store_true")
    parser.add_argument("--exports")
    parser.add_argument("files", nargs="*")
    args = parser.parse_args()
    if not args.dll:
        sys.exit("gen-idata: no --dll")
    if len(args.dll) != len(args.def_files):
        sys.exit("gen-idata: one --def per --dll")
    if len(args.delay_dll) != len(args.delay_def_files):
        sys.exit("gen-idata: one --delay-def per --delay-dll")

    defined, undefined = read_symbols(args.nm, args.files) if args.files else (set(), set())

    # Export aliases to routines defined elsewhere (forwarders excluded),
    # and exports the module does not define: it exports the routine it
    # imports (ole32 GetConvertStg from coml2), as the MinGW import
    # libraries' thunks let it
    if args.exports:
        with open(args.exports) as f:
            for line in f:
                m = re.match(r"^\s*[A-Za-z0-9_@?$]+=([A-Za-z0-9_@?$]+)(\s|$)", line)
                if not m:
                    m = re.match(r"^\s*([A-Za-z0-9_@?$]+)(\s+@\d+)?(\s+(NONAME|PRIVATE))*\s*$", line)
                    if m and m.group(1) in ("LIBRARY", "EXPORTS"):
                        m = None
                if m and ("_" + m.group(1)) not in defined:
                    undefined.add("_" + m.group(1))

    # What each DLL provides: functions as _F, data as __imp_F
    dlls = []
    taken = set()
    for dll, def_file in zip(args.dll, args.def_files):
        symbols = read_exports(def_file)
        functions = sorted(s for s, (_, data) in symbols.items()
                           if not data and "_" + s in undefined and s not in taken)
        # Data imports: C references to __imp_X (sh4kdata.h, rtltypes.h) are
        # ___imp_X; the WDK headers rename object types to __imp_X itself
        # (__CREATE_NTOS_DATA_IMPORT_ALIAS, #pragma redefine_extname)
        data_imports = sorted(s for s in symbols
                              if ("___imp_" + s in undefined or "__imp_" + s in undefined)
                              and s not in functions and s not in taken)
        taken.update(functions, data_imports)
        # Unique: OLDNAMES adds a second msvcrt.dll
        tag = "%s_%d" % (re.sub(r"[^A-Za-z0-9]", "_", dll), len(dlls))
        if functions or data_imports:
            dlls.append((dll, tag, symbols, functions, data_imports))
        sys.stderr.write("gen-idata: %s: %d functions, %d data imports\n"
                         % (dll, len(functions), len(data_imports)))

    delay_dlls = []
    for dll, def_file in zip(args.delay_dll, args.delay_def_files):
        symbols = read_exports(def_file)
        functions = sorted(s for s, (_, data) in symbols.items()
                           if not data and "_" + s in undefined and s not in taken)
        taken.update(functions)
        tag = "d_" + re.sub(r"[^A-Za-z0-9]", "_", dll)
        if functions:
            delay_dlls.append((dll, tag, symbols, functions))
        sys.stderr.write("gen-idata: %s: %d delay-loaded functions\n" % (dll, len(functions)))

    out = ["/* Generated by gen-idata.py: imports of %s - do not edit */\n"
           % ", ".join(args.dll + args.delay_dll)]
    imports(out, dlls, args.terminator)
    if delay_dlls:
        delay_imports(out, delay_dlls)

    with open(args.output, "w") as f:
        f.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
