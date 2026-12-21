#!/usr/bin/env python3
#
# check_static.py - static AES conformance checks, runnable on the host
#
# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.
#
# Checks, without building or running anything:
#   1. every AES call made by the desktop's binding (desk/gembind.c) uses
#      the documented int_in / int_out / addr_in counts (aes40.spec);
#   2. which documented AES functions the EmuTOS AES dispatcher
#      (aes/gemsuper.c) implements, and under which CONF_ option.
#
# usage: check_static.py <emutos source dir> [--fail-on-missing=<ver>]
# exit status: 1 if the binding disagrees with the spec, or if any
# function up to <ver> (e.g. 4.0) is missing from the AES.

import re
import sys
import os

def load_spec(path):
    spec = {}
    for line in open(path):
        line = line.split('#', 1)[0].split()
        if not line:
            continue
        op, name, ni, no, nai, nao, since = line
        spec[int(op)] = dict(name=name, nintin=int(ni), nintout=int(no),
                             naddrin=int(nai), naddrout=int(nao), since=since)
    return spec

def load_opcodes(src):
    ops = {}
    for m in re.finditer(r'#define\s+([A-Z_]+)\s+(\d+)\b',
                         open(os.path.join(src, 'include/aesdefs.h')).read()):
        ops[m.group(1)] = int(m.group(2))
    return ops

def binding_counts(src, ops):
    """(opcode, nintin, nintout, naddrin, function) from AES_CTRL_CODE()"""
    text = open(os.path.join(src, 'desk/gembind.c')).read()
    text = re.sub(r'/\*.*?\*/', lambda m: '\n' * m.group(0).count('\n'), text, flags=re.S)
    out = []
    func = None
    for line in text.splitlines():
        m = re.match(r'^\w[\w\s\*]*?\b(\w+)\s*\(', line)
        if m and not line.startswith('#'):
            func = m.group(1)
        m = re.search(r'AES_CTRL_CODE\(\s*([A-Z_0-9]+)\s*,\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*\)', line)
        if m:
            name = m.group(1)
            op = ops.get(name, int(name) if name.isdigit() else None)
            out.append((name, op, int(m.group(2)), int(m.group(3)), int(m.group(4)), func))
    return out

def dispatcher_cases(src, ops):
    """opcode -> enclosing #if condition ('' if unconditional)"""
    text = open(os.path.join(src, 'aes/gemsuper.c')).read()
    start = text.index('crysbind(')
    stack = []
    cases = {}
    for line in text[start:].splitlines():
        s = line.strip()
        if s.startswith('#if'):
            stack.append(s)
        elif s.startswith('#else'):
            if stack:
                stack[-1] = 'NOT(' + stack[-1] + ')'
        elif s.startswith('#endif'):
            if stack:
                stack.pop()
        for m in re.finditer(r'case\s+([A-Z_0-9]+)\s*:', s):
            name = m.group(1)
            op = ops.get(name)
            if op is not None and op < 200:
                cases[op] = ' && '.join(stack)
    return cases

def version_key(v):
    v = v.rstrip('?')
    try:
        return tuple(int(x) for x in v.split('.'))
    except ValueError:
        return (99,)

def main():
    src = sys.argv[1]
    fail_ver = None
    for a in sys.argv[2:]:
        if a.startswith('--fail-on-missing='):
            fail_ver = a.split('=', 1)[1]
    here = os.path.dirname(os.path.abspath(__file__))
    spec = load_spec(os.path.join(here, 'aes40.spec'))
    ops = load_opcodes(src)
    status = 0

    print('== 1. desktop binding (desk/gembind.c) against the spec')
    bad = 0
    for name, op, ni, no, nai, func in binding_counts(src, ops):
        if op is None:
            print('  ?? %-14s opcode not defined in aesdefs.h (%s)' % (name, func))
            continue
        s = spec.get(op)
        if not s:
            print('  ?? %-14s opcode %d not in spec' % (name, op))
            continue
        diffs = []
        if ni != s['nintin']:
            diffs.append('int_in %d, spec %d' % (ni, s['nintin']))
        if nai != s['naddrin']:
            diffs.append('addr_in %d, spec %d' % (nai, s['naddrin']))
        if no != s['nintout']:
            diffs.append('int_out %d, spec %d' % (no, s['nintout']))
        # evnt_multi is special-cased in gembind.c (int_in set up separately)
        if op == 25 and ni == 0:
            diffs = [d for d in diffs if not d.startswith('int_in')]
        if diffs and s['since'].endswith('?'):
            print('  WARNING  %-14s (%s): %s (spec entry unverified)' % (s['name'], func, '; '.join(diffs)))
        elif diffs:
            bad += 1
            print('  MISMATCH %-14s (%s): %s' % (s['name'], func, '; '.join(diffs)))
    print('  %s' % ('all binding counts match' if not bad else '%d mismatch(es)' % bad))
    if bad:
        status = 1

    print('== 2. AES functions implemented by aes/gemsuper.c')
    cases = dispatcher_cases(src, ops)
    missing = []
    for op in sorted(spec):
        s = spec[op]
        if op in cases:
            cond = cases[op]
            print('  %-4d %-14s %-6s yes%s' % (op, s['name'], s['since'],
                                               (' (only if ' + cond + ')') if cond else ''))
        else:
            print('  %-4d %-14s %-6s MISSING' % (op, s['name'], s['since']))
            missing.append(s)
    print('  %d of %d documented functions dispatched' % (len(spec) - len(missing), len(spec)))
    if fail_ver:
        req = [m for m in missing if m['since'] != 'pcgem'
               and version_key(m['since']) <= version_key(fail_ver)]
        if req:
            print('  missing for AES %s: %s' % (fail_ver, ', '.join(m['name'] for m in req)))
            status = 1

    return status

if __name__ == '__main__':
    sys.exit(main())
