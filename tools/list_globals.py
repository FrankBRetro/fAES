#!/usr/bin/env python3
#
# list_globals.py - list the writable variables (bss/data) of a directory
#
# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your option
# any later version.  See doc/license.txt for details.
#
# Usage (from the top of the EmuTOS tree, on a host with gcc -m32):
#   tools/list_globals.py [DIR] [extra -D options...]      (default DIR: aes)
#
# Prints one line per variable: object, nm kind (B/b global/static bss,
# D/d data), size in bytes, name; then the .bss labels of the assembler
# files.  Used for doc/aes-globals.txt (phase 0 of doc/mint-aes-plan.txt).
#
# How: each C file is preprocessed with the normal include paths, its m68k
# inline assembler is removed (it would not compile on the host), and the
# result is compiled with "gcc -m32" so that pointers are 4 bytes; nm then
# lists the variables.  WORD is short and LONG is long, so sizes match the
# m68k build except for int (4 here, 2 with -mshort) and padding.

import glob
import os
import re
import subprocess
import sys
import tempfile

ASM = re.compile(r'\b(__asm__|__asm|asm)\b(\s*(volatile|__volatile__|goto)\b)*\s*\(')


def strip_asm(s):
    out, i = [], 0
    while True:
        m = ASM.search(s, i)
        if not m:
            out.append(s[i:])
            return ''.join(out)
        out.append(s[i:m.start()])
        j, depth = m.end(), 1
        while depth:
            c = s[j]
            if c == '"':
                j += 1
                while s[j] != '"':
                    j += 2 if s[j] == '\\' else 1
            elif c == '(':
                depth += 1
            elif c == ')':
                depth -= 1
            j += 1
        out.append(' ')
        i = j


def main(argv):
    srcdir = argv[1] if len(argv) > 1 and not argv[1].startswith('-') else 'aes'
    defs = [a for a in argv[1:] if a.startswith('-D')] or \
        ['-DWITH_AES=1', '-DWITH_CLI=1', '-DWITH_DESK=0']
    inc = ['-Iinclude', '-I' + srcdir, '-Ibios', '-Iobj', '-Idesk']
    tmp = tempfile.mkdtemp()
    failed = []
    for src in sorted(glob.glob(os.path.join(srcdir, '*.c'))):
        if src.endswith('.tr.c'):
            continue
        base = os.path.splitext(os.path.basename(src))[0]
        pre = os.path.join(tmp, base + '.i')
        cln = os.path.join(tmp, base + '.c')
        obj = os.path.join(tmp, base + '.o')
        if subprocess.run(['gcc', '-m32', '-E', '-w'] + inc + defs + [src, '-o', pre]).returncode:
            failed.append(base)
            continue
        with open(pre) as f:
            text = strip_asm(f.read())
        with open(cln, 'w') as f:
            f.write(text)
        if subprocess.run(['gcc', '-m32', '-c', '-w', cln, '-o', obj],
                          stderr=subprocess.DEVNULL).returncode:
            failed.append(base)
            continue
        nm = subprocess.run(['nm', '-S', '--defined-only', obj],
                            capture_output=True, text=True).stdout
        for line in nm.splitlines():
            p = line.split()
            if len(p) == 4 and p[2] in 'bBdDC':
                print('%-10s %s %6d %s' % (base, p[2], int(p[1], 16), p[3]))
    for src in sorted(glob.glob(os.path.join(srcdir, '*.S'))):
        base = os.path.splitext(os.path.basename(src))[0]
        inbss = False
        for line in open(src):
            s = line.strip()
            if re.match(r'^\.?(bss|\.bss)\b', s):
                inbss = True
            elif re.match(r'^\.?(text|data|\.text|\.data)\b', s):
                inbss = False
            elif inbss:
                m = re.match(r'^([A-Za-z_]\w*):', s)
                if m:
                    print('%-10s %s %6s %s' % (base, 'asm', '-', m.group(1)))
    for base in failed:
        print('%-10s ? %6s (did not compile on the host: check by hand)' % (base, '-'))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
