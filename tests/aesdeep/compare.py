#!/usr/bin/env python3
"""compare.py AESDEEP.TXT [reference]

Compares what AESDEEP has written with the reference, atari4.txt: what
Atari's AES 4.1 answers on a 4 MB STE, TOS 2.06, 640x200.  Differences
we want, or do not mind, are listed below; anything else is an error.
"""
import os
import sys

KNOWN = [
    ('getinfo  3:',         'language: 0, English; Atari\'s says 3'),
    ('delete  the root:',   'the root cannot be deleted: 0, as TOS'),
    ('wind    desktop          get  5:', 'the desktop has no border'),
    ('wind    desktop          get  6:', 'the desktop has no border'),
    ('wind    desktop          get 20:', 'no window above the desktop'),
    ('wind    slide ',      'a slider set to -1 is at 0'),
    ('msgs    sizer, tiny', 'how small a window can get'),
    ('menu    sub-menu, two', 'Atari\'s sends this one late'),
    ('menu    its own item',  'Atari\'s: the late message of the line above'),
    ('menu    back to first', 'as above'),
    ('windnew top',         'Atari\'s: 0 or 1, an old number'),
    ('record  ',            'depends on the timing'),
]


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    new = open(sys.argv[1], errors='replace').read().splitlines()
    ref = open(sys.argv[2] if len(sys.argv) > 2 else os.path.join(here, 'atari4.txt')).read().splitlines()
    bad = known = 0
    if not new or new[-1] != 'DONE':
        print('it did not finish, last line: ' + (new[-1] if new else 'none'))
        bad += 1
    for n in range(max(len(new), len(ref))):
        a = ref[n] if n < len(ref) else '(nothing)'
        b = new[n] if n < len(new) else '(nothing)'
        if a == b:
            continue
        why = [w for k, w in KNOWN if a.startswith(k) and b.startswith(k)]
        if why:
            known += 1
            continue
        bad += 1
        print('Atari: %s\nours:  %s' % (a, b))
    print('%d lines, %d known differences, %d others' % (len(new), known, bad))
    return bad != 0


sys.exit(main())
