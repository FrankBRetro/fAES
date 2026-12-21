#!/usr/bin/env python3
#
# profile_summary.py - turn a Hatari CPU profile of EmuTOS into time per
#                      component and per function
#
# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.
#
# usage: profile_summary.py <rom .sym file> <rom .map file> <profile>...
#
# Reads the per-instruction profile lines (address, executions, cycles)
# from the first <profile> that has them: the file written by Hatari's
# "profile save", or Hatari's own output, where some Hatari versions
# print them.  It adds up the cycles per EmuTOS function (from
# the .sym file) and per component (AES, VDI, BIOS, GEMDOS, util, from
# the object files in the .map file).  Idle time (the CPU stopped in
# _stop_until_interrupt) is reported separately and left out of the
# percentages.  Static functions have no symbol: their time is shown
# against the object file ("vdi_main.o") or the global symbol before them.

import bisect
import collections
import re
import sys

GEMDOS = {'bdosmain', 'console', 'fsbuf', 'fsdir', 'fsdrive', 'fsfat', 'fsglob',
          'fshand', 'fsio', 'fsmain', 'fsopnclo', 'iumem', 'kpgmld', 'osmem',
          'proc', 'rwa', 'time', 'umem'}
UTIL = {'cookie', 'doprintf', 'intmath', 'langs', 'memmove', 'memset', 'miscasm',
        'nls', 'setjmp', 'string', 'lisautil', 'miscutil', 'gemdos', 'optimize',
        'optimopt', 'rectfunc', 'stringasm'}
IDLE = {'_stop_until_interrupt'}

def component(obj):
    o = obj[:-2] if obj.endswith('.o') else obj
    if o.startswith('gem') or o in ('gsx2', 'mforms'):
        return 'AES'
    if o.startswith('vdi_') or o == 'endvdi':
        return 'VDI'
    if o.startswith('cmd'):
        return 'EmuCON'
    if o in GEMDOS:
        return 'GEMDOS'
    if o in UTIL:
        return 'util (string, memcpy...)'
    return 'BIOS/XBIOS/Line-A'

def main():
    symfile, mapfile = sys.argv[1:3]
    pat = re.compile(r'^\$?([0-9a-fA-F]{6,8}) .*% \((\d+), (\d+),')
    data = []
    for prof in sys.argv[3:]:
        try:
            for line in open(prof, errors='ignore'):
                m = pat.match(line)
                if m:
                    data.append((int(m.group(1), 16), int(m.group(3))))
        except OSError:
            continue
        if data:
            print('profile data from', prof)
            break
    if not data:
        print('no profile data found in', ', '.join(sys.argv[3:]))
        return 1

    syms = sorted((int(p[0], 16), p[2]) for p in
                  (l.split() for l in open(symfile)) if len(p) == 3)
    saddr = [a for a, _ in syms]
    objs = []
    for line in open(mapfile, errors='ignore'):
        m = re.match(r'^\s*\.text\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S+\.o)', line)
        if m and int(m.group(2), 16):
            a = int(m.group(1), 16)
            objs.append((a, a + int(m.group(2), 16), m.group(3).split('/')[-1]))
    objs.sort()
    oaddr = [a for a, _, _ in objs]

    func = collections.Counter()
    comp = collections.Counter()
    idle = total = 0
    for addr, cycles in data:
        total += cycles
        if addr < 0xe00000:
            func['(program in RAM: AESBENCH.PRG + MiNTLib)'] += cycles
            comp['program (RAM)'] += cycles
            continue
        i = bisect.bisect_right(saddr, addr) - 1
        name = syms[i][1] if i >= 0 else '?'
        if name in IDLE:
            idle += cycles
            continue
        j = bisect.bisect_right(oaddr, addr) - 1
        obj = objs[j][2] if j >= 0 and addr < objs[j][1] else '?'
        func['%s  [%s]' % (name, obj)] += cycles
        comp[component(obj)] += cycles

    busy = total - idle
    print('cycles: %.1fM in total, %.1fM idle (%.0f%%), %.1fM busy'
          % (total / 1e6, idle / 1e6, 100.0 * idle / total, busy / 1e6))
    print('\nbusy time by component:')
    for k, v in comp.most_common():
        print('  %5.1f%%  %s' % (100.0 * v / busy, k))
    print('\nbusy time by function (exclusive, top 40):')
    for k, v in func.most_common(40):
        print('  %5.1f%%  %s' % (100.0 * v / busy, k))
    return 0

if __name__ == '__main__':
    sys.exit(main())
