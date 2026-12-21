#!/usr/bin/env python3
#
# compare.py - compare two AESBENCH.CSV files (e.g. EmuTOS vs MultiTOS)
#
# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.
#
# usage: compare.py <candidate.csv> <reference.csv> [threshold]
#   prints us/call for both, and the ratio candidate/reference; tests
#   where the candidate is more than 'threshold' (default 1.10) times
#   slower are marked SLOWER: start profiling with those.

import sys

def load(path):
    rows, header = {}, ''
    for line in open(path):
        line = line.strip()
        if line.startswith('#'):
            header += line[1:].strip() + ' '
            continue
        if not line or line.startswith('test,'):
            continue
        name, calls, ticks, us = line.split(',')
        rows[name] = float(us)
    return rows, header.strip()

def main():
    cand, ch = load(sys.argv[1])
    ref, rh = load(sys.argv[2])
    limit = float(sys.argv[3]) if len(sys.argv) > 3 else 1.10
    print('candidate: %s (%s)' % (sys.argv[1], ch))
    print('reference: %s (%s)' % (sys.argv[2], rh))
    if 'blitter' not in ch or 'blitter' not in rh:
        print('NOTE: blitter state not recorded in one file (older AESBENCH);'
              ' drawing tests may not be comparable')
    elif ch[ch.index('blitter'):].split(' done')[0] != rh[rh.index('blitter'):].split(' done')[0]:
        print('WARNING: the blitter setting differs between the two runs;'
              ' drawing tests are not comparable')
    print('%-22s %12s %12s %8s' % ('test', 'cand us', 'ref us', 'ratio'))
    slower = 0
    for name in ref:
        if name not in cand:
            print('%-22s %12s %12.2f %8s' % (name, '-', ref[name], 'missing'))
            continue
        ratio = cand[name] / ref[name] if ref[name] else float('inf')
        mark = ''
        if ratio > limit:
            mark = '  SLOWER'
            slower += 1
        elif ratio < 1 / limit:
            mark = '  faster'
        print('%-22s %12.2f %12.2f %8.2f%s' % (name, cand[name], ref[name], ratio, mark))
    print('%d test(s) more than %.0f%% slower than the reference' % (slower, (limit - 1) * 100))
    return 0

if __name__ == '__main__':
    sys.exit(main())
