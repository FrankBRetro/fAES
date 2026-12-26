#!/usr/bin/env python3
"""mkcicons.py - colours for the desktop's icons: reads desk/icons.c, writes desk/deskcicn.c

Copyright (C) 2026 Francis C Bullen
This file is distributed under the GPL, version 2 or at your option any later
version.  See doc/license.txt for details.

usage: mkcicons.py icons.c output.c [preview.png]        (Pillow for the preview only)

The icons keep their shape dot for dot, and their black lines.  What is white
inside gets a colour, and dots that are there for shading a darker one.  The
white border around them stays quite white, so that one does not see it in a window; the white inside is
a little less so: a window that is see-through is so where it is white.
"""
import re
import sys

INK = (0, 0, 0)
EDGE = (255, 255, 255)
PAPER = (250, 250, 248)
GREEN = (38, 190, 84)


def steps(top, bottom, n, y, y1, y2):
    """one of n colours from top to bottom"""
    k = min(n - 1, max(0, (y - y1) * n // (y2 - y1 + 1)))
    return tuple(top[i] + (bottom[i] - top[i]) * k // (n - 1) for i in range(3))


def hard(x, y, dot):
    if dot:
        return GREEN if x < 8 and y < 25 else (72, 84, 112)
    return steps((222, 230, 242), (158, 172, 198), 5, y, 13, 28)


def removable(x, y, dot):
    if dot:
        return GREEN if x < 8 and y < 25 else (124, 78, 36)
    return steps((248, 222, 176), (222, 168, 100), 5, y, 13, 28)


def floppy(x, y, dot):
    if 11 <= x <= 22 and 8 <= y <= 13:              # the shutter
        return (52, 70, 124) if dot else (206, 212, 224)
    if 9 <= x <= 25 and y >= 19:                     # the label
        return (226, 74, 66) if y <= 20 else PAPER
    return (42, 74, 162) if dot else (98, 146, 232)


def folder(x, y, dot):
    if y < 10:                                      # behind
        return (204, 146, 44) if dot else (244, 200, 98)
    return (226, 172, 66) if dot else steps((255, 232, 146), (250, 206, 98), 4, y, 11, 28)


def trash(x, y, dot):
    if y < 9:
        return (232, 238, 246) if x < 16 else (204, 214, 228)
    return ((226, 234, 244), (200, 212, 228), (172, 186, 208), (142, 158, 184))[min(3, max(0, (x - 7) // 5))]


def printer(x, y, dot):
    if y <= 9:
        return PAPER
    if dot and x >= 23 and y <= 18:
        return {14: GREEN, 16: (246, 186, 58), 18: (226, 74, 66)}.get(y, INK)
    if dot and x <= 8 and y <= 15:
        return (58, 98, 196)
    if dot:
        return (120, 108, 86)
    if 10 <= x <= 21 and y >= 22 or y >= 27:         # what has been printed
        return PAPER
    return steps((248, 240, 222), (206, 194, 168), 4, y, 11, 25)


def program(x, y, dot):
    if y <= 4:
        if x <= 4 or x >= 26:
            return (240, 112, 92) if x <= 4 else (250, 206, 92)
        return (40, 78, 176) if dot else (106, 158, 240)
    return steps((246, 249, 254), (206, 220, 244), 5, y, 6, 28)


def document(x, y, dot):
    """warm paper, so that it isn't taken for a program"""
    if x >= 20 and y <= 9 and x - 20 <= y - 5 + 1:
        return (232, 160, 108)
    return steps((255, 252, 240), (246, 232, 204), 5, y, 5, 28)


def help_picture():
    """a speech bubble with a question mark: not one of the icons of icons.c"""
    q = ['0011111100', '0110000110', '1100000011', '1100000011', '0000000011', '0000000110', '0000011100', '0000110000',
         '0000110000', '0000000000', '0000110000', '0000110000']
    inside = [[0] * 32 for _ in range(32)]
    for y in range(32):
        for x in range(32):
            dx, dy = max(0, abs(x - 15.5) - 7.5), max(0, abs(y - 12) - 5)
            if dx * dx + dy * dy < 42:
                inside[y][x] = 1
            if y > 21 and y < 30 and 19 + (y - 22) * .4 <= x <= 25 - (y - 22) * .25:    # it points down
                inside[y][x] = 1
    data = [[int(inside[y][x] and not all(0 <= v < 32 and 0 <= u < 32 and inside[v][u]
                 for u, v in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)))) for x in range(32)] for y in range(32)]
    for y, row in enumerate(q):
        for x, c in enumerate(row):
            if c == '1':
                data[6 + y][11 + x] = 1
    return inside, data


def help_colour(x, y, dot):
    return (40, 78, 176) if dot else steps((255, 250, 206), (250, 222, 110), 5, y, 2, 24)


# in the order of IG_HARD ... IG_DOCU: a name, the mask (a shared one), the colours
ICONS = [('hard disk', 0, hard), ('floppy disk', 1, floppy), ('folder', 2, folder), ('trash', 3, trash),
         ('printer', 4, printer), ('removable disk', 0, removable), ('program', 6, program), ('document', 7, document),
         ('help', None, help_colour)]


def words(text, name):
    m = re.search(r'rs_%s\[\] = \{(.*?)\};' % name, text, re.S)
    w = [int(v, 16) for v in re.findall(r'0x[0-9A-Fa-f]+', m.group(1))]
    return [[(w[2 * y] << 16 | w[2 * y + 1]) >> (31 - x) & 1 for x in range(32)] for y in range(32)]


def run(d, x, y, dx, dy):
    """how long is the line that this dot is part of?"""
    n = 1
    for s in (1, -1):
        u, v = x + s * dx, y + s * dy
        while 0 <= u < 32 and 0 <= v < 32 and d[v][u]:
            n += 1
            u += s * dx
            v += s * dy
    return n


def outside(mask, data):
    """the white border: white that one can reach from where there is nothing"""
    todo = [(x, y) for y in range(32) for x in range(32)
            if mask[y][x] and not data[y][x] and (x in (0, 31) or y in (0, 31)
            or not all(mask[v][u] for u, v in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1))))]
    found = set()
    while todo:
        x, y = todo.pop()
        if (x, y) in found or not (0 <= x < 32 and 0 <= y < 32) or not mask[y][x] or data[y][x]:
            continue
        found.add((x, y))
        todo += [(x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)]
    return found


def paint(text, n, m, colour):
    if m is None:
        mask, data = help_picture()
    else:
        mask, data = words(text, 'iconmask%d' % m), words(text, 'icondata%d' % n)
    edge = outside(mask, data)
    pal, out = [], []
    for y in range(32):
        for x in range(32):
            if data[y][x]:
                line = run(data, x, y, 1, 0) >= 4 or run(data, x, y, 0, 1) >= 3
                c = INK if line and (m is not None or y < 6 or y > 17 or x < 9 or x > 22) else colour(x, y, True)
            elif not mask[y][x]:
                out.append(0)
                continue
            else:
                c = EDGE if (x, y) in edge else colour(x, y, False)
            if c not in pal:
                pal.append(c)
            out.append(pal.index(c) + 1)
    assert len(pal) <= 15, (n, len(pal))
    return pal + [INK] * (15 - len(pal)), out


def main():
    text = open(sys.argv[1]).read()
    f = open(sys.argv[2], 'w')
    f.write('/*\n * deskcicn.c - the colour icons of the desktop\n *\n * Made from icons.c by tools/mkcicons.py: change it there\n *\n'
            ' * Copyright (C) 2026 The EmuTOS development team, Francis C Bullen\n *\n'
            ' * This file is distributed under the GPL, version 2 or at your\n'
            ' * option any later version.  See doc/license.txt for details.\n */\n\n#include "emutos.h"\n\n'
            '#if CONF_DESK_STANDALONE\n\n#include "obdefs.h"\n#include "deskcicn.h"\n\n'
            '/* 15 colours for each, red, green, blue, and two dots a byte; 0: nothing there */\n'
            'const CICNDATA cicn_data[NUM_CICN] =\n{\n')
    shown = []
    for n, (name, m, colour) in enumerate(ICONS):
        pal, dots = paint(text, n, m, colour)
        shown.append((pal, dots))
        f.write('    {   /* %s */\n        {\n' % name)
        for k in range(0, 15, 5):
            f.write('            ' + ', '.join('{ %d, %d, %d }' % c for c in pal[k:k + 5]) + (',\n' if k < 10 else '\n'))
        f.write('        },\n        {\n')
        for y in range(32):
            row = dots[y * 32:y * 32 + 32]
            f.write('            ' + ', '.join('0x%x%x' % (row[x], row[x + 1]) for x in range(0, 32, 2)) + ',\n')
        f.write('        }\n    },\n')
    f.write('};\n\n')
    for name, bits in zip(('mask', 'data'), help_picture()):
        f.write('static const UWORD help_%s[] =\n{\n' % name)
        for y in range(0, 32, 4):
            f.write('    ' + ', '.join('0x%04x' % int(''.join(map(str, bits[v][x:x + 16])), 2)
                                       for v in range(y, y + 4) for x in (0, 16)) + ',\n')
        f.write('};\n\n')
    f.write('const ICONBLK help_icon =\n{\n    (WORD *)help_mask, (WORD *)help_data, "", 0x1000, 0, 0, 20, 0, 32, 32, 0, 32, 72, 8\n};')
    f.write('\n\n#endif /* CONF_DESK_STANDALONE */\n')
    f.close()
    if len(sys.argv) > 3:
        from PIL import Image
        sheet = Image.new('RGB', (len(shown) * 40, 40), (120, 160, 210))
        for n, (pal, dots) in enumerate(shown):
            for k, v in enumerate(dots):
                if v:
                    sheet.putpixel((n * 40 + 4 + k % 32, 4 + k // 32), pal[v - 1])
        sheet.resize((sheet.size[0] * 5, sheet.size[1] * 5), Image.NEAREST).save(sys.argv[3])


main()
