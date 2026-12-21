#!/usr/bin/env python3
#
# strip_asm.py - copy a source tree without m68k inline assembler, so that
# the host compiler can build it for symbol analysis only (never run).
#
# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.
#
# usage: strip_asm.py <srcdir> <dstdir>
import re, sys, os, shutil
src, dst = sys.argv[1], sys.argv[2]
def strip(s):
    s = re.sub(r'__asm__\s*\(\s*"[^"]*"\s*\)', '', s)          # register vars
    out=[]; i=0
    pat=re.compile(r'__asm__(\s+__volatile__|\s+volatile)?\s*\(')
    while True:
        m=pat.search(s,i)
        if not m: out.append(s[i:]); break
        out.append(s[i:m.start()]); j=m.end(); depth=1
        while depth and j<len(s):
            c=s[j]
            if c=='"':
                j+=1
                while s[j]!='"':
                    if s[j]=='\\': j+=1
                    j+=1
            elif c=='(': depth+=1
            elif c==')': depth-=1
            j+=1
        out.append('((void)0)'); i=j
    return ''.join(out)
for root,_,files in os.walk(src):
    for f in files:
        p=os.path.join(root,f); q=os.path.join(dst,os.path.relpath(p,src))
        os.makedirs(os.path.dirname(q),exist_ok=True)
        if f.endswith(('.c','.h')):
            open(q,'w').write(strip(open(p,errors='ignore').read()))
        else: shutil.copy(p,q)
