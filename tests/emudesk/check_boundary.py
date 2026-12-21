#!/usr/bin/env python3
#
# check_boundary.py - prove that EMUDESK.PRG only uses public interfaces
#
# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.
#
# usage: check_boundary.py <nm> <object>...
#
# Fails (exit 1) if:
#   1. a symbol is referenced that none of the given objects defines
#      (other than libgcc helpers "__*"): i.e. something would have to
#      come from the AES, BIOS, BDOS or VDI;
#   2. an object built from aes/, bios/, bdos/ or vdi/ is in the link;
#   3. deskext.o defines a symbol not listed in replaced_symbols.txt,
#      or another object defines one of the listed symbols, so every
#      re-implemented internal is accounted for and reviewed.

import os
import subprocess
import sys

FORBIDDEN_SOURCES = ('aes', 'bios', 'bdos', 'vdi')

def c_name(sym, tool):
    # the MiNT (a.out) toolchain prefixes every C symbol with one '_':
    # remove exactly that one, so that libgcc's "__mulsi3" (seen as
    # "___mulsi3") is still recognised by its "__" prefix
    if os.path.basename(tool).startswith('m68k-atari-mint') and sym.startswith('_'):
        return sym[1:]
    return sym

def nm(tool, obj):
    out = subprocess.run([tool, obj], capture_output=True, text=True, check=True).stdout
    defined, undefined = set(), set()
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 2 and parts[0] == 'U':
            undefined.add(c_name(parts[1], tool))
        elif len(parts) == 3 and parts[1] in 'TDBRCGS':
            defined.add(c_name(parts[2], tool))
    return defined, undefined

def main():
    tool, objs = sys.argv[1], sys.argv[2:]
    here = os.path.dirname(os.path.abspath(__file__))
    extra_defined = set()
    if os.environ.get('EXTRA_DEFINED'):     # host mode: symbols from .S files
        extra_defined = set(open(os.environ['EXTRA_DEFINED']).read().split())
    replaced = set()
    for line in open(os.path.join(here, 'replaced_symbols.txt')):
        line = line.split('#', 1)[0].split()
        if line:
            replaced.add(line[0])

    root = os.path.abspath(os.path.join(here, '..', '..'))
    status = 0
    defs, undefs = {}, set()
    for o in objs:
        d, u = nm(tool, o)
        defs[os.path.basename(o)] = d
        undefs |= u
        base = os.path.splitext(os.path.basename(o))[0]
        for comp in FORBIDDEN_SOURCES:
            for ext in ('.c', '.S'):
                if os.path.exists(os.path.join(root, comp, base + ext)) and \
                   not os.path.exists(os.path.join(root, 'desk', base + ext)) and \
                   not os.path.exists(os.path.join(root, 'util', base + ext)):
                    print('FAIL: %s is built from %s/%s%s' % (o, comp, base, ext))
                    status = 1

    alldefs = set().union(*defs.values()) | extra_defined
    # "__" names are compiler support routines from libgcc (-lgcc),
    # e.g. __mulsi3 and __udivsi3 for 32-bit multiply/divide on a 68000
    missing = sorted(s for s in undefs - alldefs if not s.startswith('__')
                     and s not in ('_GLOBAL_OFFSET_TABLE_',))
    for s in missing:
        print('FAIL: unresolved symbol %s (would come from another component)' % s)
        status = 1

    ext = defs.get('deskext.o', set())
    for s in sorted(ext - replaced):
        print('FAIL: deskext.o defines %s, which is not in replaced_symbols.txt' % s)
        status = 1
    for obj, d in sorted(defs.items()):
        if obj == 'deskext.o':
            continue
        for s in sorted(d & replaced):
            print('FAIL: %s defines %s, which only deskext.o may replace' % (obj, s))
            status = 1

    print('%s: %d objects, %d external references, %d replaced internals' %
          ('FAILED' if status else 'OK', len(objs), len(undefs), len(ext & replaced)))
    return status

if __name__ == '__main__':
    sys.exit(main())
