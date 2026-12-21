#!/usr/bin/env python3
#
# memreport.py - report EmuTOS memory use per component from GNU ld maps
#
# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your option
# any later version.  See doc/license.txt for details.
#
# Usage:
#   memreport.py [--src DIR] MAP [MAP...]
#
# For each map file prints text (ROM or program code + read-only data),
# data and bss per component (BIOS, BDOS, VDI, AES, DESK, util, ...),
# and the RAM each component costs at run time.  For a ROM image, RAM is
# data+bss (the code stays in ROM); for a program (.PRG) it is
# text+data+bss, because the whole program is loaded into RAM.
#
# With two or more maps, a final table compares the totals of each map
# against the first one; with three or more, also all the others together
# (for "make memreport": the AES-only ROM plus EMUDESK.PRG against the
# full ROM).

import os
import re
import sys

COMPONENT_DIRS = ['bios', 'bdos', 'vdi', 'aes', 'desk', 'util', 'cli']

SECTION_HDR = re.compile(r'^\.(text|data|bss)\s')
INPUT_FULL = re.compile(r'^ \.(?:text|data|bss|rodata|sdata|sbss|COMMON)\S*\s+'
                        r'0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S+)')
INPUT_NAME_ONLY = re.compile(r'^ (\.(?:text|data|bss|rodata|sdata|sbss)\S*|COMMON)\s*$')
INPUT_CONT = re.compile(r'^\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S+)')


def build_index(src):
    """map object base name -> component, by looking at the source tree"""
    index = {}
    for d in COMPONENT_DIRS:
        path = os.path.join(src, d)
        if not os.path.isdir(path):
            continue
        for name in os.listdir(path):
            base, ext = os.path.splitext(name)
            if ext in ('.c', '.S', '.s'):
                index.setdefault(base, d)
    return index


def component(objfile, index):
    if 'libgcc' in objfile or objfile.endswith('.a') or '.a(' in objfile:
        return 'libgcc'
    if '/deskprg/' in objfile:
        base = os.path.splitext(os.path.basename(objfile))[0]
        return 'util' if index.get(base) == 'util' else (
            'desk' if base not in ('version',) else 'other')
    base = os.path.splitext(os.path.basename(objfile))[0]
    if base.endswith('.tr'):
        base = base[:-3]
    return index.get(base, 'other')


def parse_map(path, index):
    sizes = {}      # component -> [text, data, bss]
    out = None
    pending = False
    started = False
    with open(path, errors='replace') as f:
        for line in f:
            if line.startswith('Linker script and memory map'):
                started = True
                continue
            if not started:
                continue
            m = SECTION_HDR.match(line)
            if m:
                out = m.group(1)
                pending = False
                continue
            if line and not line[0].isspace() and not line.startswith('.'):
                out = None      # some other output section
                continue
            if out is None:
                continue
            m = INPUT_FULL.match(line)
            if not m and pending:
                m = INPUT_CONT.match(line)
            pending = False
            if not m:
                if INPUT_NAME_ONLY.match(line):
                    pending = True
                continue
            size = int(m.group(2), 16)
            if size == 0:
                continue
            comp = component(m.group(3), index)
            col = {'text': 0, 'data': 1, 'bss': 2}[out]
            sizes.setdefault(comp, [0, 0, 0])[col] += size
    return sizes


def is_program(path):
    name = os.path.basename(path).lower()
    return not (name.startswith('etos') or name.startswith('emutos'))


def report(path, sizes):
    prg = is_program(path)
    print('%s (%s)' % (path, 'program: RAM = text+data+bss' if prg
                        else 'ROM: RAM = data+bss'))
    print('  %-8s %9s %9s %9s %10s' % ('', 'text', 'data', 'bss', 'RAM'))
    tot = [0, 0, 0, 0]
    order = sorted(sizes, key=lambda c: (c == 'other', c == 'libgcc', c))
    for comp in order:
        t, d, b = sizes[comp]
        ram = (t if prg else 0) + d + b
        print('  %-8s %9d %9d %9d %10d' % (comp, t, d, b, ram))
        for i, v in enumerate((t, d, b, ram)):
            tot[i] += v
    print('  %-8s %9d %9d %9d %10d' % ('total', tot[0], tot[1], tot[2], tot[3]))
    print()
    return tot


def main(argv):
    src = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
    if len(argv) > 2 and argv[1] == '--src':
        src = argv[2]
        argv = argv[:1] + argv[3:]
    maps = argv[1:]
    if not maps:
        sys.stderr.write(__doc__ if __doc__ else 'usage: memreport.py MAP...\n')
        sys.stderr.write('usage: memreport.py [--src DIR] MAP [MAP...]\n')
        return 2
    index = build_index(src)
    totals = []
    for m in maps:
        if not os.path.exists(m):
            print('%s: not found, skipped\n' % m)
            continue
        totals.append((m, report(m, parse_map(m, index))))
    if len(totals) > 1:
        base = totals[0][1]
        print('Totals compared with %s' % totals[0][0])
        print('  %-40s %9s %9s %9s %10s' % ('', 'text', 'data', 'bss', 'RAM'))
        for m, t in totals:
            print('  %-40s %+9d %+9d %+9d %+10d' % (m[-40:], *(t[i] - base[i] for i in range(4))))
        if len(totals) > 2:
            # e.g. full ROM against AES-only ROM + EMUDESK.PRG together
            both = [sum(t[i] for _, t in totals[1:]) for i in range(4)]
            print('  %-40s %+9d %+9d %+9d %+10d' % ('all but the first, together',
                                                  *(both[i] - base[i] for i in range(4))))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
